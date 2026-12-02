#!/bin/bash
# =====================================================================
# BOVIGUARD V2.3 - Instalacao do gateway no Raspberry Pi 4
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
echo "Crie a senha do broker (usuario 'gateway01')."
echo "Use so LETRAS e NUMEROS, com pelo menos 6 caracteres. ANOTEM a senha."
echo "Enquanto voce digita, nada aparece na tela: e normal."
while true; do
  read -r -s -p "Senha: " SENHA; echo
  read -r -s -p "Repita a senha: " SENHA2; echo
  if [ "$SENHA" != "$SENHA2" ]; then
    echo "As duas senhas sao diferentes. Tente de novo."
  elif ! [[ "$SENHA" =~ ^[A-Za-z0-9]{6,}$ ]]; then
    echo "Use so letras e numeros, com pelo menos 6 caracteres. Tente de novo."
  else
    break
  fi
done
# A MESMA senha vai para o broker e para a ponte (nao tem como ficarem diferentes)
if [ -f /etc/mosquitto/passwd ]; then
  mosquitto_passwd -b /etc/mosquitto/passwd gateway01 "$SENHA"
else
  mosquitto_passwd -c -b /etc/mosquitto/passwd gateway01 "$SENHA"
fi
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
cfg = configparser.ConfigParser(interpolation=None)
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
if ls /dev/ttyUSB* /dev/ttyACM* >/dev/null 2>&1; then
  echo "ESP32 encontrado em: $(ls /dev/ttyUSB* /dev/ttyACM* 2>/dev/null | tr '\n' ' ')"
else
  echo "ATENCAO: nenhum ESP32 encontrado no USB. Ligue o receptor (cabo que passa dados)."
  echo "A ponte fica tentando sozinha: quando ligar o ESP32, ela conecta."
fi
sleep 3
echo "Estado da ponte:"
systemctl --no-pager --lines=8 status boviguard-ponte || true
echo "IP deste Raspberry Pi (use no painel/MQTT Explorer):"
hostname -I
echo
echo "Ver o que a ponte esta fazendo:   journalctl -u boviguard-ponte -f"
echo "Ver as mensagens no broker:       mosquitto_sub -h localhost -u gateway01 -P '<senha>' -t 'boviguard/#' -v"
