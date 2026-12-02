#!/bin/bash
# =====================================================================
# BOVIGUARD V2.0 - Instalacao do gateway no Raspberry Pi 4
# Rode DENTRO da pasta "raspberry", no proprio Raspberry Pi:
#     sudo bash instalar.sh
# Instala o broker Mosquitto, cria o usuario do gateway e liga a ponte
# ESP32 -> MQTT para iniciar sozinha quando o Raspberry Pi ligar.
# =====================================================================
set -e

if [ "$(id -u)" -ne 0 ]; then
  echo "Rode com sudo:  sudo bash instalar.sh"
  exit 1
fi

PASTA="$(cd "$(dirname "$0")" && pwd)"

echo "== 1/5 Instalando Mosquitto e bibliotecas Python =="
apt-get update
apt-get install -y mosquitto mosquitto-clients python3-serial python3-paho-mqtt
# O brltty (leitor de braille) pode "pegar" a porta USB do ESP32. Ninguem usa aqui.
if dpkg -s brltty >/dev/null 2>&1; then
  echo "Removendo o brltty (ele pode bloquear a porta /dev/ttyUSB0)..."
  apt-get remove -y brltty
fi

echo "== 2/5 Configurando o broker =="
install -m 644 "$PASTA/boviguard-mosquitto.conf" /etc/mosquitto/conf.d/boviguard.conf

echo
echo "Crie a senha do usuario 'gateway01' (usada pela ponte)."
echo "Enquanto voce digita, nada aparece na tela: e normal."
if [ -f /etc/mosquitto/passwd ]; then
  mosquitto_passwd /etc/mosquitto/passwd gateway01
else
  mosquitto_passwd -c /etc/mosquitto/passwd gateway01
fi
read -r -s -p "Digite a MESMA senha de novo para a ponte: " SENHA
echo
chown mosquitto:mosquitto /etc/mosquitto/passwd 2>/dev/null || true
chmod 600 /etc/mosquitto/passwd

echo "== 3/5 Instalando a ponte =="
id boviguard >/dev/null 2>&1 || useradd --system --no-create-home --shell /usr/sbin/nologin boviguard
usermod -a -G dialout boviguard
install -d /opt/boviguard /etc/boviguard
install -m 755 "$PASTA/ponte_lora_mqtt.py" /opt/boviguard/ponte_lora_mqtt.py
if [ ! -f /etc/boviguard/ponte.conf ]; then
  install -m 640 "$PASTA/ponte_exemplo.conf" /etc/boviguard/ponte.conf
fi
# Grava a senha no arquivo de configuracao (sem mostrar na tela)
python3 - "$SENHA" <<'PY'
import configparser, sys
caminho = "/etc/boviguard/ponte.conf"
cfg = configparser.ConfigParser()
cfg.read(caminho, encoding="utf-8")
cfg["mqtt"]["senha"] = sys.argv[1]
with open(caminho, "w", encoding="utf-8") as f:
    cfg.write(f)
PY
chown root:boviguard /etc/boviguard/ponte.conf
chmod 640 /etc/boviguard/ponte.conf

echo "== 4/5 Ligando os servicos =="
install -m 644 "$PASTA/boviguard-ponte.service" /etc/systemd/system/boviguard-ponte.service
systemctl daemon-reload
systemctl enable mosquitto boviguard-ponte
systemctl restart mosquitto
systemctl restart boviguard-ponte

echo "== 5/5 Pronto =="
echo
if ls /dev/ttyUSB* >/dev/null 2>&1; then
  echo "ESP32 encontrado em: $(ls /dev/ttyUSB* | tr '\n' ' ')"
else
  echo "ATENCAO: nenhum /dev/ttyUSB encontrado. Ligue o ESP32 receptor no USB (cabo que passa dados)."
fi
sleep 3
echo "Estado da ponte:"
systemctl --no-pager --lines=8 status boviguard-ponte || true
echo "IP deste Raspberry Pi (use no painel/MQTT Explorer):"
hostname -I
echo
echo "Ver o que a ponte esta fazendo:   journalctl -u boviguard-ponte -f"
echo "Ver as mensagens no broker:       mosquitto_sub -h localhost -u gateway01 -P '<senha>' -t 'boviguard/#' -v"
