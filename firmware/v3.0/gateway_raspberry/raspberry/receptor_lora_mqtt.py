#!/usr/bin/env python3
# =====================================================================
# BOVIGUARD - GATEWAY COM RASPBERRY PI 4 - VERSAO 3.0
# Receptor LoRa em Python: o radio SX1276 fica ligado direto no SPI do
# Raspberry Pi (sem ESP32 no meio). Por Lucas Franca; Lara e Danielly.
#
# O que faz:
#   1. Ouve as coleiras pelo radio (915 MHz, SF7, BW125, CRC: igual a coleira).
#   2. Le a mensagem e publica no broker MQTT do proprio Pi (Mosquitto):
#        boviguard/gado/<id>                    posicao (fica guardada: retain)
#        boviguard/gateway/<ID>/descartados     mensagens recusadas
#        boviguard/gateway/<ID>/status          online / sem_radio / offline
#        boviguard/gateway/<ID>/estatisticas    contadores a cada 60 s
#   3. O Mosquitto repassa tudo para o EMQX Cloud quando tem internet
#      (configurado pelo instalar.sh). Sem internet, tudo continua no Pi.
#
# Configuracao: /etc/boviguard/receptor.conf (ver receptor_exemplo.conf).
# =====================================================================

import configparser
import json
import logging
import os
import signal
import sys
import time
from datetime import datetime

import paho.mqtt.client as mqtt  # pacote: python3-paho-mqtt

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mensagem_coleira import interpretar_mensagem  # noqa: E402
from sx1276 import SX1276, RadioNaoResponde        # noqa: E402

logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s")
log = logging.getLogger("receptor")


def carregar_config(caminho):
    cfg = configparser.ConfigParser(interpolation=None)  # senha pode ter %, sem erro
    if not cfg.read(caminho, encoding="utf-8"):
        log.error("Nao achei o arquivo de configuracao %s", caminho)
        sys.exit(1)
    return cfg


class Receptor:
    INTERVALO_LEITURA_S = 0.02     # olha o radio 50 vezes por segundo
    INTERVALO_CHECAGEM_S = 10      # confere se o radio continua ouvindo
    INTERVALO_ESTATISTICA_S = 60

    def __init__(self, cfg, radio=None, cliente=None):
        self.mqtt_host = cfg.get("mqtt", "host", fallback="localhost")
        self.mqtt_porta = cfg.getint("mqtt", "porta", fallback=1883)
        self.mqtt_usuario = cfg.get("mqtt", "usuario", fallback="")
        self.mqtt_senha = cfg.get("mqtt", "senha", fallback="")
        self.id_gateway = cfg.get("gateway", "id", fallback="GW01")
        self.topico_status = f"boviguard/gateway/{self.id_gateway}/status"

        self.radio = radio or SX1276(
            barramento=cfg.getint("radio", "spi_barramento", fallback=0),
            dispositivo=cfg.getint("radio", "spi_dispositivo", fallback=0),
            pino_reset=cfg.getint("radio", "gpio_reset", fallback=25),
            frequencia_hz=int(cfg.getfloat("radio", "frequencia_mhz", fallback=915.0) * 1_000_000),
        )
        self.cliente = cliente or self._criar_cliente_mqtt()
        self.radio_ok = False
        self.estado_atual = None
        self.inicio = time.time()
        self.contadores = {"recebidos": 0, "publicados": 0, "descartados": 0, "erros_crc": 0}

    # ------------------------------------------------------------ MQTT
    def _criar_cliente_mqtt(self):
        """Cria o cliente MQTT funcionando com paho 1.x e 2.x."""
        nome = f"boviguard-receptor-{self.id_gateway}"
        if hasattr(mqtt, "CallbackAPIVersion"):  # paho-mqtt 2.x
            cliente = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=nome)
        else:                                    # paho-mqtt 1.x
            cliente = mqtt.Client(client_id=nome)
        if self.mqtt_usuario:
            cliente.username_pw_set(self.mqtt_usuario, self.mqtt_senha)
        # Se o receptor cair, o broker avisa "offline" sozinho
        cliente.will_set(self.topico_status, "offline", qos=1, retain=True)
        cliente.on_connect = self._ao_conectar
        cliente.on_disconnect = self._ao_desconectar
        return cliente

    def _ao_conectar(self, cliente, userdata, flags, rc, *extra):
        # paho 1.x: rc e um numero; paho 2.x: rc e um ReasonCode (0 = sucesso)
        if rc == 0:
            log.info("Conectado ao broker MQTT %s:%s", self.mqtt_host, self.mqtt_porta)
            self.estado_atual = None  # republica o status depois de reconectar
        else:
            log.error("Broker recusou a conexao (codigo %s). Confira usuario e senha.", rc)

    def _ao_desconectar(self, cliente, userdata, *args):
        # paho 1.x: (rc); paho 2.x: (flags, rc, properties)
        rc = args[0] if len(args) == 1 else args[1]
        if rc != 0:
            log.warning("Conexao com o broker caiu. Tentando de novo...")

    def publicar(self, topico, dados, reter=False):
        texto = dados if isinstance(dados, str) else json.dumps(dados, ensure_ascii=False)
        resultado = self.cliente.publish(topico, texto, qos=1, retain=reter)
        if resultado.rc != mqtt.MQTT_ERR_SUCCESS:
            log.warning("Nao publicou em %s (broker fora?). Codigo %s", topico, resultado.rc)
            return False
        log.info("Publicado em %s: %s", topico, texto)
        return True

    def atualizar_status(self):
        if not self.cliente.is_connected():
            return
        estado = "online" if self.radio_ok else "sem_radio"
        if estado != self.estado_atual:
            if self.publicar(self.topico_status, estado, reter=True):
                self.estado_atual = estado

    # ----------------------------------------------------------- radio
    def iniciar_radio(self):
        try:
            aviso = self.radio.iniciar()
            if aviso:
                log.warning("Radio iniciado SEM reset (%s). Funciona, mas confira o RST no pino 22.", aviso)
            self.radio_ok = True
            log.info("Radio LoRa iniciado. Ouvindo as coleiras em %.1f MHz.",
                     self.radio.frequencia_hz / 1e6)
        except RadioNaoResponde as erro:
            self.radio_ok = False
            log.error("Radio LoRa nao respondeu: %s. Confira VCC (pino 1), GND (pino 6), "
                      "MOSI 19, MISO 21, SCK 23 e NSS 24.", erro)
        except (OSError, IOError) as erro:
            self.radio_ok = False
            log.error("Nao consegui abrir o SPI (%s). O SPI esta habilitado? "
                      "Rode: sudo raspi-config nonint do_spi 0 && sudo reboot", erro)
        return self.radio_ok

    def tratar_pacote(self, resultado):
        estado, dados, rssi, snr = resultado
        self.contadores["recebidos"] += 1
        uptime = int(time.time() - self.inicio)
        base_gateway = {"rssi": rssi, "snr": round(snr, 1), "gateway": self.id_gateway,
                        "uptime_s": uptime, "hora": datetime.now().isoformat(timespec="seconds")}

        if estado == "erro_crc":
            self.contadores["erros_crc"] += 1
            self.contadores["descartados"] += 1
            log.warning("Pacote com erro de CRC (RSSI %d dBm, SNR %.1f dB): descartado.", rssi, snr)
            self.publicar(f"boviguard/gateway/{self.id_gateway}/descartados",
                          {"motivo": "erro_crc", "bruto": "", **base_gateway})
            return

        # Caractere estranho vira '?', igual ao receptor ESP32 da v2.x
        bruto = "".join(chr(b) if 32 <= b <= 126 else "?" for b in dados)
        log.info("Pacote LoRa (RSSI %d dBm, SNR %.1f dB): %s", rssi, snr, bruto)

        leitura, motivo = interpretar_mensagem(bruto)
        if leitura is None:
            self.contadores["descartados"] += 1
            self.publicar(f"boviguard/gateway/{self.id_gateway}/descartados",
                          {"motivo": motivo, "bruto": bruto[:240], **base_gateway})
            return

        mensagem = {"id": leitura.id, "status": "sem_gps" if leitura.sem_gps else "ok"}
        if not leitura.sem_gps:
            mensagem["lat"] = round(leitura.lat, 6)
            mensagem["lng"] = round(leitura.lng, 6)
        if leitura.sat is not None:
            mensagem["sat"] = leitura.sat
        if leitura.hdop is not None:
            mensagem["hdop"] = round(leitura.hdop, 2)
        mensagem.update(base_gateway)

        # A ultima posicao de cada coleira fica guardada no broker (retain)
        if self.publicar(f"boviguard/gado/{leitura.id}", mensagem, reter=True):
            self.contadores["publicados"] += 1

    def publicar_estatisticas(self):
        if self.cliente.is_connected():
            self.publicar(f"boviguard/gateway/{self.id_gateway}/estatisticas",
                          {**self.contadores, "radio_ok": self.radio_ok,
                           "uptime_s": int(time.time() - self.inicio)})

    # ------------------------------------------------------------ laco
    def rodar(self, parar=lambda: False):
        self.cliente.connect_async(self.mqtt_host, self.mqtt_porta, keepalive=30)
        self.cliente.loop_start()  # reconecta sozinho se o broker cair

        self.iniciar_radio()
        proxima_checagem = time.time() + self.INTERVALO_CHECAGEM_S
        proxima_estatistica = time.time() + self.INTERVALO_ESTATISTICA_S

        while not parar():
            agora = time.time()
            if self.radio_ok:
                try:
                    resultado = self.radio.receber()
                    if resultado is not None:
                        self.tratar_pacote(resultado)
                    if agora >= proxima_checagem:
                        proxima_checagem = agora + self.INTERVALO_CHECAGEM_S
                        if not self.radio.esta_ouvindo():
                            log.warning("Radio parou de ouvir (mau contato ou queda de energia?). Reiniciando o radio.")
                            self.radio_ok = False
                except (OSError, IOError) as erro:
                    log.warning("Erro no SPI (%s). Reiniciando o radio.", erro)
                    self.radio_ok = False
            elif agora >= proxima_checagem:
                proxima_checagem = agora + 5  # sem radio: tenta de novo a cada 5 s
                self.iniciar_radio()

            self.atualizar_status()
            if agora >= proxima_estatistica:
                proxima_estatistica = agora + self.INTERVALO_ESTATISTICA_S
                self.publicar_estatisticas()
            time.sleep(self.INTERVALO_LEITURA_S)

        log.info("Encerrando o receptor.")
        if self.cliente.is_connected():
            self.cliente.publish(self.topico_status, "offline", qos=1, retain=True).wait_for_publish(2)
        self.cliente.loop_stop()
        self.cliente.disconnect()
        self.radio.fechar()


def main():
    caminho = sys.argv[1] if len(sys.argv) > 1 else "/etc/boviguard/receptor.conf"
    receptor = Receptor(carregar_config(caminho))

    rodando = {"sim": True}

    def sinal_parar(*_):
        rodando["sim"] = False

    signal.signal(signal.SIGTERM, sinal_parar)
    signal.signal(signal.SIGINT, sinal_parar)
    receptor.rodar(parar=lambda: not rodando["sim"])


if __name__ == "__main__":
    main()
