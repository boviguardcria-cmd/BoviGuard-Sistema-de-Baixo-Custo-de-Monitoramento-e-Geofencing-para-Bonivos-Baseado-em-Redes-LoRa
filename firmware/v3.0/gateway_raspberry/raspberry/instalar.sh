#!/bin/bash
# =====================================================================
# BOVIGUARD V3.0 - Instalacao do gateway no Raspberry Pi 4
# (radio LoRa SX1276 ligado direto no SPI do Raspberry Pi)
#
# Rode DENTRO da pasta "raspberry", no proprio Raspberry Pi:
#     sudo bash instalar.sh
#
# Faz tudo:
#   1. Instala o broker Mosquitto e as bibliotecas Python
#   2. Liga o SPI (onde o radio esta ligado)
#   3. Cria a senha do broker local (usuario gateway01)
#   4. (Opcional) Liga a ponte Mosquitto -> EMQX Cloud
#   5. Instala o receptor LoRa e deixa tudo ligando sozinho com o Pi
# Pode rodar de novo quando quiser (por exemplo, para trocar a senha).
# =====================================================================
set -e

if [ "$(id -u)" -ne 0 ]; then
  echo "Rode com sudo:  sudo bash instalar.sh"
  exit 1
fi

PASTA="$(cd "$(dirname "$0")" && pwd)"
ID_GATEWAY="GW01"
EMQX_PADRAO="e290f271.ala.us-east-1.emqxsl.com"
PRECISA_REINICIAR=0

pedir_senha() {
  # $1 = texto | $2 = regra (regex) | $3 = explicacao da regra
  local s1 s2
  while true; do
    read -r -s -p "$1: " s1; echo >&2
    read -r -s -p "Repita: " s2; echo >&2
    if [ "$s1" != "$s2" ]; then
      echo "As duas senhas sao diferentes. Tente de novo." >&2
    elif ! [[ "$s1" =~ $2 ]]; then
      echo "$3 Tente de novo." >&2
    else
      printf '%s' "$s1"
      return
    fi
  done
}

echo "== 1/6 Instalando Mosquitto e bibliotecas Python =="
apt-get update
apt-get install -y mosquitto mosquitto-clients ca-certificates \
                   python3-spidev python3-paho-mqtt python3-gpiozero
# lgpio: o gpiozero usa para mexer no pino de reset (ja vem no Raspberry Pi OS)
apt-get install -y python3-lgpio 2>/dev/null || true

echo "== 2/6 Ligando o SPI (radio LoRa) =="
if [ -e /dev/spidev0.0 ]; then
  echo "SPI ja esta ligado (/dev/spidev0.0)."
elif command -v raspi-config >/dev/null 2>&1; then
  raspi-config nonint do_spi 0
  if [ -e /dev/spidev0.0 ]; then
    echo "SPI ligado."
  else
    echo "SPI ligado: vai funcionar depois de reiniciar o Raspberry Pi."
    PRECISA_REINICIAR=1
  fi
else
  echo "ATENCAO: nao achei o raspi-config. Ligue o SPI na mao (dtparam=spi=on) e reinicie."
  PRECISA_REINICIAR=1
fi

echo "== 3/6 Broker local (Mosquitto) =="
install -m 644 "$PASTA/boviguard-mosquitto.conf" /etc/mosquitto/conf.d/boviguard.conf
echo
echo "Crie a senha do broker LOCAL (usuario 'gateway01')."
echo "Use so LETRAS e NUMEROS, com pelo menos 6 caracteres. ANOTEM a senha no papel."
echo "Enquanto voce digita, nada aparece na tela: e normal."
SENHA=$(pedir_senha "Senha do broker local" '^[A-Za-z0-9]{6,}$' \
        "Use so letras e numeros, com pelo menos 6 caracteres.")
# A MESMA senha vai para o broker e para o receptor
if [ -f /etc/mosquitto/passwd ]; then
  mosquitto_passwd -b /etc/mosquitto/passwd gateway01 "$SENHA"
else
  mosquitto_passwd -c -b /etc/mosquitto/passwd gateway01 "$SENHA"
fi
chown mosquitto:mosquitto /etc/mosquitto/passwd 2>/dev/null || true
chmod 600 /etc/mosquitto/passwd

echo "== 4/6 Ponte para o EMQX Cloud (nuvem) =="
echo "Com a ponte, tudo que chega no Pi tambem vai para o EMQX quando tiver internet."
read -r -p "Ligar a ponte para o EMQX agora? (s/n) " RESP
if [[ "$RESP" =~ ^[sS] ]]; then
  read -r -p "Endereco do EMQX [$EMQX_PADRAO]: " EMQX_HOST
  EMQX_HOST=${EMQX_HOST:-$EMQX_PADRAO}
  read -r -p "Usuario do EMQX [gateway01]: " EMQX_USUARIO
  EMQX_USUARIO=${EMQX_USUARIO:-gateway01}
  echo "Senha do usuario '$EMQX_USUARIO' no EMQX (a do arquivo segredos.h)."
  EMQX_SENHA=$(pedir_senha "Senha do EMQX" '^[^[:space:]]{6,}$' \
               "A senha nao pode ter espacos e precisa de pelo menos 6 caracteres.")
  python3 - "$PASTA/emqx_ponte_exemplo.conf" "$EMQX_HOST" "$EMQX_USUARIO" "$EMQX_SENHA" "$ID_GATEWAY" <<'PY'
import os, sys
modelo, host, usuario, senha, gw = sys.argv[1:6]
texto = open(modelo, encoding="utf-8").read()
for marca, valor in (("ENDERECO_EMQX", host), ("USUARIO_EMQX", usuario),
                     ("SENHA_EMQX", senha), ("ID_GATEWAY", gw)):
    texto = texto.replace(marca, valor)
destino = "/etc/mosquitto/conf.d/boviguard-emqx.conf"
fd = os.open(destino, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o640)
with os.fdopen(fd, "w", encoding="utf-8") as f:
    f.write(texto)
PY
  chown root:mosquitto /etc/mosquitto/conf.d/boviguard-emqx.conf 2>/dev/null || true
  chmod 640 /etc/mosquitto/conf.d/boviguard-emqx.conf
  echo "Ponte para o EMQX configurada."
elif [ -f /etc/mosquitto/conf.d/boviguard-emqx.conf ]; then
  echo "Mantida a ponte para o EMQX que ja estava configurada."
else
  echo "Sem ponte para a nuvem (da para ligar depois rodando o instalar.sh de novo)."
fi

echo "== 5/6 Instalando o receptor LoRa =="
for grupo in spi gpio; do
  getent group "$grupo" >/dev/null || groupadd --system "$grupo"
done
id boviguard >/dev/null 2>&1 || useradd --system --no-create-home --shell /usr/sbin/nologin boviguard
usermod -a -G spi,gpio boviguard
install -d /opt/boviguard /etc/boviguard
install -m 755 "$PASTA/receptor_lora_mqtt.py" /opt/boviguard/receptor_lora_mqtt.py
install -m 644 "$PASTA/sx1276.py" /opt/boviguard/sx1276.py
install -m 644 "$PASTA/mensagem_coleira.py" /opt/boviguard/mensagem_coleira.py
install -m 755 "$PASTA/testar_lora.py" /opt/boviguard/testar_lora.py
if [ ! -f /etc/boviguard/receptor.conf ]; then
  install -m 640 "$PASTA/receptor_exemplo.conf" /etc/boviguard/receptor.conf
fi
# Grava a senha no arquivo de configuracao (sem mostrar na tela)
python3 - "$SENHA" <<'PY'
import configparser, sys
caminho = "/etc/boviguard/receptor.conf"
cfg = configparser.ConfigParser(interpolation=None)
cfg.read(caminho, encoding="utf-8")
cfg["mqtt"]["senha"] = sys.argv[1]
with open(caminho, "w", encoding="utf-8") as f:
    cfg.write(f)
PY
chown root:boviguard /etc/boviguard/receptor.conf
chmod 640 /etc/boviguard/receptor.conf

# A ponte da v2.x (ESP32 pelo USB) nao e mais usada: desliga para nao atrapalhar
if systemctl list-unit-files boviguard-ponte.service >/dev/null 2>&1 && \
   [ -f /etc/systemd/system/boviguard-ponte.service ]; then
  echo "Desligando a ponte antiga da v2.x (ESP32 pelo USB)..."
  systemctl disable --now boviguard-ponte || true
fi

echo "== 6/6 Ligando os servicos =="
install -m 644 "$PASTA/boviguard-receptor.service" /etc/systemd/system/boviguard-receptor.service
systemctl daemon-reload
systemctl enable mosquitto boviguard-receptor
systemctl restart mosquitto
systemctl restart boviguard-receptor

echo
echo "================ PRONTO ================"
if [ "$PRECISA_REINICIAR" -eq 1 ]; then
  echo ">>> FALTA 1 PASSO: reinicie o Raspberry Pi para o SPI funcionar:"
  echo ">>>     sudo reboot"
  echo ">>> Depois de reiniciar, o receptor liga sozinho."
fi
sleep 3
echo "Estado do receptor:"
systemctl --no-pager --lines=8 status boviguard-receptor || true
echo
echo "IP deste Raspberry Pi:"
hostname -I
echo
echo "Ver o receptor funcionando:   journalctl -u boviguard-receptor -f"
echo "Ver as mensagens no broker:   mosquitto_sub -h localhost -u gateway01 -P '<senha>' -t 'boviguard/#' -v"
echo "Testar so o radio:            sudo systemctl stop boviguard-receptor; sudo python3 /opt/boviguard/testar_lora.py ouvir"
