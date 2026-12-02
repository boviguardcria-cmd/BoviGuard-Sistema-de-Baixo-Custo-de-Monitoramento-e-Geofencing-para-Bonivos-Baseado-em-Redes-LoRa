#!/usr/bin/env python3
# =====================================================================
# BOVIGUARD - GATEWAY COM RASPBERRY PI 4 - VERSAO 2.3
# Parte 2 de 2: ponte entre o ESP32 (cabo USB) e o broker MQTT do Pi.
# Por Lucas Franca; Lara e Danielly.
#
# O ESP32 (pasta esp32_receptor) manda linhas pelo cabo USB:
#   BG <topico> <json>   -> esta ponte publica no broker (Mosquitto)
#   # <texto>            -> so informacao: aparece no log
#
# A ponte tambem publica o estado do gateway em
#   boviguard/gateway/<ID>/status  ->  "online" / "offline" / "sem_esp32"
#
# Configuracao: arquivo /etc/boviguard/ponte.conf (ver ponte_exemplo.conf).
# =====================================================================

import configparser
import glob
import json
import logging
import signal
import sys
import time

import serial                   # pacote: python3-serial
import paho.mqtt.client as mqtt  # pacote: python3-paho-mqtt

ARQUIVO_CONFIG = sys.argv[1] if len(sys.argv) > 1 else "/etc/boviguard/ponte.conf"

logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s")
log = logging.getLogger("ponte")

cfg = configparser.ConfigParser(interpolation=None)  # senha pode ter %, sem erro
if not cfg.read(ARQUIVO_CONFIG, encoding="utf-8"):
    log.error("Nao achei o arquivo de configuracao %s", ARQUIVO_CONFIG)
    sys.exit(1)

# "auto" = procura sozinho o ESP32 em /dev/ttyUSB* ou /dev/ttyACM*
PORTA_CONFIG = cfg.get("esp32", "porta", fallback="auto").strip()
VELOCIDADE   = cfg.getint("esp32", "velocidade", fallback=115200)
MQTT_HOST    = cfg.get("mqtt", "host", fallback="localhost")
MQTT_PORTA   = cfg.getint("mqtt", "porta", fallback=1883)
MQTT_USUARIO = cfg.get("mqtt", "usuario", fallback="")
MQTT_SENHA   = cfg.get("mqtt", "senha", fallback="")
ID_GATEWAY   = cfg.get("gateway", "id", fallback="GW01")
# Se o ESP32 ficar este tempo sem mandar nada, o status vira "sem_esp32".
# O ESP32 manda um sinal de vida a cada 60 s.
LIMITE_SILENCIO_S = cfg.getint("gateway", "limite_silencio_s", fallback=180)

TOPICO_STATUS = f"boviguard/gateway/{ID_GATEWAY}/status"


def criar_cliente_mqtt():
    """Cria o cliente MQTT funcionando com paho 1.x e 2.x."""
    nome = f"boviguard-ponte-{ID_GATEWAY}"
    if hasattr(mqtt, "CallbackAPIVersion"):  # paho-mqtt 2.x
        cliente = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=nome)
    else:                                    # paho-mqtt 1.x
        cliente = mqtt.Client(client_id=nome)
    if MQTT_USUARIO:
        cliente.username_pw_set(MQTT_USUARIO, MQTT_SENHA)
    # Se a ponte cair, o broker avisa "offline" sozinho
    cliente.will_set(TOPICO_STATUS, "offline", qos=1, retain=True)
    cliente.on_connect = ao_conectar
    cliente.on_disconnect = ao_desconectar
    return cliente


estado_atual = None


def publicar_status(cliente, estado):
    global estado_atual
    if estado != estado_atual:
        cliente.publish(TOPICO_STATUS, estado, qos=1, retain=True)
        estado_atual = estado
        log.info("Status do gateway: %s", estado)


def ao_conectar(cliente, userdata, flags, rc, *extra):
    # paho 1.x: rc e um numero; paho 2.x: rc e um ReasonCode (0 = sucesso)
    global estado_atual
    if rc == 0:
        log.info("Conectado ao broker MQTT %s:%s", MQTT_HOST, MQTT_PORTA)
        estado_atual = None  # republica o status depois de reconectar
    else:
        log.error("Broker recusou a conexao (codigo %s). Confira usuario e senha.", rc)


def ao_desconectar(cliente, userdata, *args):
    # paho 1.x: (rc); paho 2.x: (flags, rc, properties)
    rc = args[0] if len(args) == 1 else args[1]
    if rc != 0:
        log.warning("Conexao com o broker caiu. Tentando de novo...")


def escolher_porta():
    """Devolve a porta configurada ou, com "auto", a primeira que existir."""
    if PORTA_CONFIG.lower() != "auto":
        return PORTA_CONFIG
    candidatas = sorted(glob.glob("/dev/ttyUSB*")) + sorted(glob.glob("/dev/ttyACM*"))
    if not candidatas:
        raise serial.SerialException("nenhuma porta /dev/ttyUSB* ou /dev/ttyACM* encontrada")
    return candidatas[0]


def abrir_porta():
    """Abre a porta do ESP32 sem acionar DTR/RTS.

    Nas placas ESP32 esses dois sinais ligam no EN (reset) e no GPIO0
    (modo de gravacao). Deixando os dois desligados, abrir a porta nao
    reinicia o ESP32 nem o deixa preso no modo de gravacao.
    """
    porta = serial.Serial()
    porta.port = escolher_porta()
    porta.baudrate = VELOCIDADE
    porta.timeout = 1
    porta.dtr = False
    porta.rts = False
    porta.open()
    return porta


def tratar_linha(cliente, linha):
    """Publica as linhas "BG <topico> <json>". Devolve True se publicou."""
    if linha.startswith("#"):
        log.info("ESP32: %s", linha[1:].strip())
        return False
    if not linha.startswith("BG "):
        if linha:
            log.debug("Linha ignorada: %s", linha)
        return False

    partes = linha.split(" ", 2)
    if len(partes) != 3:
        log.warning("Linha incompleta: %s", linha)
        return False
    _, topico, dados = partes

    # So aceita topicos do BoviGuard e JSON valido
    if not topico.startswith("boviguard/") or "#" in topico or "+" in topico:
        log.warning("Topico recusado: %s", topico)
        return False
    try:
        json.loads(dados)
    except ValueError:
        log.warning("JSON invalido vindo do ESP32: %s", dados)
        return False

    # A ultima posicao de cada coleira fica guardada no broker (retain)
    reter = topico.startswith("boviguard/gado/")
    resultado = cliente.publish(topico, dados, qos=1, retain=reter)
    if resultado.rc != mqtt.MQTT_ERR_SUCCESS:
        log.warning("Nao publicou (broker fora?). Codigo %s", resultado.rc)
    else:
        log.info("Publicado em %s: %s", topico, dados)
    return True


def main():
    cliente = criar_cliente_mqtt()
    cliente.connect_async(MQTT_HOST, MQTT_PORTA, keepalive=30)
    cliente.loop_start()  # reconecta sozinho se o broker cair

    rodando = True

    def parar(*_):
        nonlocal rodando
        rodando = False

    signal.signal(signal.SIGTERM, parar)
    signal.signal(signal.SIGINT, parar)

    porta = None
    ultimo_contato = 0.0
    buffer = b""
    while rodando:
        if porta is None:
            try:
                porta = abrir_porta()
                log.info("ESP32 conectado em %s", porta.port)
                ultimo_contato = time.time()
                buffer = b""
            except serial.SerialException as erro:
                log.warning("ESP32 nao encontrado (%s). Nova tentativa em 5 s.", erro)
                if cliente.is_connected():
                    publicar_status(cliente, "sem_esp32")
                time.sleep(5)
                continue

        try:
            # Le o que chegou (espera no maximo 1 s). As linhas sao montadas
            # no buffer: uma linha que chega em dois pedacos nao se perde.
            pedaco = porta.read(porta.in_waiting or 1)
        except (serial.SerialException, OSError) as erro:
            log.warning("Cabo do ESP32 desconectado? (%s)", erro)
            try:
                porta.close()
            except Exception:
                pass
            porta = None
            continue

        if pedaco:
            ultimo_contato = time.time()
            buffer += pedaco
            while b"\n" in buffer:
                bruto, buffer = buffer.split(b"\n", 1)
                linha = bruto.decode("utf-8", errors="replace").strip()
                tratar_linha(cliente, linha)
            if len(buffer) > 4096:  # lixo sem fim de linha: descarta
                buffer = b""

        if cliente.is_connected():
            silencio = time.time() - ultimo_contato
            publicar_status(cliente, "online" if silencio < LIMITE_SILENCIO_S else "sem_esp32")

    log.info("Encerrando a ponte.")
    if cliente.is_connected():
        cliente.publish(TOPICO_STATUS, "offline", qos=1, retain=True).wait_for_publish(2)
    cliente.loop_stop()
    cliente.disconnect()
    if porta is not None:
        porta.close()


if __name__ == "__main__":
    main()
