#!/usr/bin/env python3
# =====================================================================
# BOVIGUARD - GATEWAY RASPBERRY PI 4 - VERSAO 3.1
# Cerca virtual (geofencing em poligono) e alertas. Por Lucas Franca;
# Lara e Danielly.
#
# Escuta as posicoes das coleiras no broker local (boviguard/gado/<id>) e:
#   - confere se cada boi esta DENTRO ou FORA do poligono do pasto;
#   - so alerta depois de N leituras seguidas fora (evita alarme falso);
#   - avisa quando o boi VOLTA para dentro;
#   - avisa quando uma coleira para de se comunicar e quando volta;
#   - avisa quando uma coleira fica muito tempo sem sinal de GPS.
#
# Publica (e a ponte leva para o EMQX junto com o resto):
#   boviguard/alerta/<id>           cada alerta (JSON com texto e link do mapa)
#   boviguard/cerca/estado/<id>     dentro / fora de cada boi (retain)
#   boviguard/cerca/poligono        os cantos da cerca, para o dashboard (retain)
#   boviguard/cerca/status          online / offline
# E manda os alertas no Telegram, se estiver configurado.
#
# Configuracao: /etc/boviguard/cerca.conf (ver cerca_exemplo.conf)
# Testar um ponto:  python3 cerca_virtual.py --testar -9.17 -36.68
# Ver a cerca:      python3 cerca_virtual.py --mostrar
# =====================================================================

import configparser
import json
import logging
import os
import signal
import sys
import threading
import time
from datetime import datetime

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from geocerca import Cerca, CercaInvalida, ler_pontos  # noqa: E402

log = logging.getLogger("cerca")

TEXTOS = {
    "saiu_da_cerca": "🚨 {id} SAIU da cerca! Esta a {dist:.0f} m da borda.",
    "voltou_para_cerca": "✅ {id} voltou para dentro da cerca.",
    "sem_comunicacao": "📵 {id} sem comunicacao ha {min:.0f} min (bateria, coleira ou fora do alcance?).",
    "comunicacao_voltou": "📶 {id} voltou a se comunicar.",
    "gps_sem_sinal": "🛰️ {id} esta sem sinal de GPS ha {n} leituras seguidas.",
}


def agora_iso():
    return datetime.now().isoformat(timespec="seconds")


def link_mapa(lat, lng):
    return f"https://maps.google.com/?q={lat:.6f},{lng:.6f}"


class EstadoColeira:
    def __init__(self):
        self.cerca = "desconhecido"   # dentro / fora / desconhecido
        self.leituras_fora = 0
        self.leituras_sem_gps = 0
        self.alertou_gps = False
        self.ultimo_contato = time.time()
        self.comunicacao = "ok"       # ok / perdida
        self.lat = self.lng = None
        self.distancia_m = None


class Monitor:
    """Logica da cerca e dos alertas (sem MQTT: facil de testar)."""

    def __init__(self, cerca, leituras_para_alerta=2, hdop_max=5.0,
                 minutos_sem_comunicacao=45.0, leituras_sem_gps_para_alerta=4,
                 relogio=time.time):
        self.cerca = cerca
        self.leituras_para_alerta = max(1, int(leituras_para_alerta))
        self.hdop_max = float(hdop_max)
        self.limite_silencio_s = float(minutos_sem_comunicacao) * 60.0
        self.leituras_sem_gps_para_alerta = max(1, int(leituras_sem_gps_para_alerta))
        self.relogio = relogio
        self.coleiras = {}
        self.trava = threading.Lock()

    def _coleira(self, id_coleira):
        if id_coleira not in self.coleiras:
            c = EstadoColeira()
            c.ultimo_contato = self.relogio()
            self.coleiras[id_coleira] = c
        return self.coleiras[id_coleira]

    def _alerta(self, tipo, id_coleira, c, **extra):
        dados = {"id": id_coleira, "tipo": tipo}
        if c.lat is not None:
            dados.update({"lat": round(c.lat, 6), "lng": round(c.lng, 6),
                          "mapa": link_mapa(c.lat, c.lng)})
        if c.distancia_m is not None and tipo in ("saiu_da_cerca", "voltou_para_cerca"):
            dados["distancia_m"] = round(c.distancia_m, 1)
        dados.update(extra)
        texto = TEXTOS[tipo].format(id=id_coleira, dist=c.distancia_m or 0,
                                    min=extra.get("minutos", 0), n=extra.get("leituras", 0))
        if "mapa" in dados:
            texto += f"\nMapa: {dados['mapa']}"
        dados["mensagem"] = texto
        dados["hora"] = agora_iso()
        return dados

    def estado_publico(self, id_coleira):
        c = self.coleiras[id_coleira]
        dados = {"id": id_coleira, "cerca": c.cerca, "comunicacao": c.comunicacao,
                 "hora": agora_iso()}
        if c.lat is not None:
            dados.update({"lat": round(c.lat, 6), "lng": round(c.lng, 6)})
        if c.distancia_m is not None:
            dados["distancia_borda_m"] = round(c.distancia_m, 1)
        return dados

    def restaurar(self, id_coleira, estado):
        """Recupera o estado guardado no broker (depois de reiniciar o Pi),
        para nao repetir alertas que ja foram dados."""
        with self.trava:
            c = self._coleira(id_coleira)
            if estado.get("cerca") in ("dentro", "fora"):
                c.cerca = estado["cerca"]
                if c.cerca == "fora":
                    c.leituras_fora = self.leituras_para_alerta
            if estado.get("comunicacao") in ("ok", "perdida"):
                c.comunicacao = estado["comunicacao"]

    def conhecer(self, id_coleira):
        """Coleira que ja existia (mensagem guardada no broker): comeca a
        contar o tempo sem comunicacao a partir de agora."""
        with self.trava:
            self._coleira(id_coleira)

    def nova_leitura(self, dados):
        """Recebe a mensagem de uma coleira. Devolve (alertas, mudou_estado)."""
        id_coleira = dados.get("id")
        if not id_coleira:
            return [], False
        alertas = []
        with self.trava:
            c = self._coleira(id_coleira)
            c.ultimo_contato = self.relogio()
            mudou = False
            if c.comunicacao == "perdida":
                c.comunicacao = "ok"
                mudou = True
                alertas.append(self._alerta("comunicacao_voltou", id_coleira, c))

            if dados.get("status") != "ok" or "lat" not in dados or "lng" not in dados:
                c.leituras_sem_gps += 1
                if (c.leituras_sem_gps >= self.leituras_sem_gps_para_alerta and not c.alertou_gps):
                    c.alertou_gps = True
                    alertas.append(self._alerta("gps_sem_sinal", id_coleira, c,
                                                leituras=c.leituras_sem_gps))
                return alertas, mudou
            c.leituras_sem_gps = 0
            c.alertou_gps = False

            try:
                lat, lng = float(dados["lat"]), float(dados["lng"])
            except (TypeError, ValueError):
                return alertas, mudou
            hdop = dados.get("hdop")
            if isinstance(hdop, (int, float)) and hdop > self.hdop_max:
                log.info("%s: posicao imprecisa (HDOP %.1f), nao usada na cerca.", id_coleira, hdop)
                return alertas, mudou

            situacao, dist = self.cerca.classificar(lat, lng)
            c.lat, c.lng, c.distancia_m = lat, lng, dist
            mudou = True
            if situacao == "fora":
                c.leituras_fora += 1
                if c.cerca != "fora" and c.leituras_fora >= self.leituras_para_alerta:
                    c.cerca = "fora"
                    alertas.append(self._alerta("saiu_da_cerca", id_coleira, c))
            else:
                c.leituras_fora = 0
                if c.cerca == "fora":
                    alertas.append(self._alerta("voltou_para_cerca", id_coleira, c))
                c.cerca = "dentro"
        return alertas, mudou

    def verificar_silencio(self):
        """Chamar de tempos em tempos. Devolve [(id, alerta)] das coleiras caladas."""
        resultado = []
        agora = self.relogio()
        with self.trava:
            for id_coleira, c in self.coleiras.items():
                silencio = agora - c.ultimo_contato
                if c.comunicacao == "ok" and silencio >= self.limite_silencio_s:
                    c.comunicacao = "perdida"
                    resultado.append((id_coleira, self._alerta(
                        "sem_comunicacao", id_coleira, c, minutos=silencio / 60.0)))
        return resultado


# =====================================================================
# Servico: liga o Monitor ao broker MQTT e ao Telegram
# =====================================================================
def carregar_cerca(cfg):
    pontos = ler_pontos(cfg.get("cerca", "pontos", fallback=""))
    return Cerca(pontos, cfg.getfloat("cerca", "margem_m", fallback=10.0))


class Servico:
    INTERVALO_SILENCIO_S = 30

    def __init__(self, cfg, telegram=None):
        import paho.mqtt.client as mqtt  # pacote: python3-paho-mqtt
        self.mqtt = mqtt
        self.cfg = cfg
        self.cerca = carregar_cerca(cfg)
        self.exemplo = cfg.getboolean("cerca", "exemplo", fallback=False)
        self.monitor = Monitor(
            self.cerca,
            leituras_para_alerta=cfg.getint("cerca", "leituras_para_alerta", fallback=2),
            hdop_max=cfg.getfloat("cerca", "hdop_max", fallback=5.0),
            minutos_sem_comunicacao=cfg.getfloat("comunicacao", "minutos_sem_sinal", fallback=45),
            leituras_sem_gps_para_alerta=cfg.getint("comunicacao", "leituras_sem_gps", fallback=4),
        )
        self.telegram = telegram
        if self.telegram is None and cfg.getboolean("telegram", "ativo", fallback=False):
            token = cfg.get("telegram", "token", fallback="").strip()
            chat = cfg.get("telegram", "chat_id", fallback="").strip()
            if token and chat:
                from avisos import Telegram, API_PADRAO
                self.telegram = Telegram(token, chat, cfg.get("telegram", "api", fallback=API_PADRAO))
                log.info("Avisos no Telegram ligados.")
            else:
                log.warning("Telegram ativo, mas sem token ou chat_id: avisos so pelo MQTT.")
        self.alertas_enviados = 0
        self.intervalo_silencio_s = cfg.getfloat("comunicacao", "intervalo_verificacao_s",
                                                 fallback=self.INTERVALO_SILENCIO_S)

        nome = "boviguard-cerca"
        if hasattr(mqtt, "CallbackAPIVersion"):  # paho-mqtt 2.x
            self.cliente = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=nome)
        else:                                    # paho-mqtt 1.x
            self.cliente = mqtt.Client(client_id=nome)
        usuario = cfg.get("mqtt", "usuario", fallback="")
        if usuario:
            self.cliente.username_pw_set(usuario, cfg.get("mqtt", "senha", fallback=""))
        self.cliente.will_set("boviguard/cerca/status", "offline", qos=1, retain=True)
        self.cliente.on_connect = self._ao_conectar
        self.cliente.on_message = self._ao_receber

    def _ao_conectar(self, cliente, userdata, flags, rc, *extra):
        if rc != 0:
            log.error("Broker recusou a conexao (codigo %s). Confira usuario e senha.", rc)
            return
        log.info("Conectado ao broker MQTT.")
        cliente.subscribe([("boviguard/cerca/estado/+", 1), ("boviguard/gado/+", 1)])
        cliente.publish("boviguard/cerca/status", "online", qos=1, retain=True)
        cliente.publish("boviguard/cerca/poligono", json.dumps({
            "pontos": [[lat, lng] for lat, lng in self.cerca.pontos],
            "margem_m": self.cerca.margem_m,
            "area_m2": round(self.cerca.area_m2()),
            "exemplo": self.exemplo,
        }), qos=1, retain=True)

    def _ao_receber(self, cliente, userdata, msg):
        try:
            dados = json.loads(msg.payload.decode("utf-8"))
        except (ValueError, UnicodeDecodeError):
            return
        if not isinstance(dados, dict):
            return
        topico = msg.topic
        if topico.startswith("boviguard/cerca/estado/"):
            if msg.retain:  # so o estado guardado (depois de reiniciar)
                self.monitor.restaurar(topico.rsplit("/", 1)[1], dados)
            return
        id_coleira = topico.rsplit("/", 1)[1]
        if dados.get("id") != id_coleira:
            return
        if msg.retain:
            # Posicao antiga guardada no broker: nao conta como leitura nova
            self.monitor.conhecer(id_coleira)
            return
        alertas, mudou = self.monitor.nova_leitura(dados)
        if mudou:
            self._publicar_estado(id_coleira)
        for alerta in alertas:
            self._enviar_alerta(alerta)

    def _publicar_estado(self, id_coleira):
        self.cliente.publish(f"boviguard/cerca/estado/{id_coleira}",
                             json.dumps(self.monitor.estado_publico(id_coleira), ensure_ascii=False),
                             qos=1, retain=True)

    def _enviar_alerta(self, alerta):
        self.alertas_enviados += 1
        log.warning("ALERTA %s: %s", alerta["tipo"], alerta["mensagem"].replace("\n", " | "))
        self.cliente.publish(f"boviguard/alerta/{alerta['id']}",
                             json.dumps(alerta, ensure_ascii=False), qos=1, retain=False)
        if self.telegram is not None:
            self.telegram.avisar(alerta["mensagem"])

    def rodar(self, parar=lambda: False):
        if self.exemplo:
            log.warning("ATENCAO: a cerca ainda e o EXEMPLO. Troque os pontos em "
                        "/etc/boviguard/cerca.conf pelos cantos do pasto.")
        log.info("Cerca com %d cantos, %.0f m2, margem de %.0f m.",
                 len(self.cerca.pontos), self.cerca.area_m2(), self.cerca.margem_m)
        self.cliente.connect_async(self.cfg.get("mqtt", "host", fallback="localhost"),
                                   self.cfg.getint("mqtt", "porta", fallback=1883), keepalive=30)
        self.cliente.loop_start()
        proxima = time.time() + self.intervalo_silencio_s
        while not parar():
            if time.time() >= proxima:
                proxima = time.time() + self.intervalo_silencio_s
                for id_coleira, alerta in self.monitor.verificar_silencio():
                    self._publicar_estado(id_coleira)
                    self._enviar_alerta(alerta)
            time.sleep(0.2)
        log.info("Encerrando a cerca virtual.")
        if self.cliente.is_connected():
            self.cliente.publish("boviguard/cerca/status", "offline", qos=1, retain=True).wait_for_publish(2)
        self.cliente.loop_stop()
        self.cliente.disconnect()
        if self.telegram is not None:
            self.telegram.parar()


def nova_config():
    cfg = configparser.ConfigParser(interpolation=None)
    # aceita sim/nao (alem de yes/no, true/false, 1/0)
    cfg.BOOLEAN_STATES = dict(cfg.BOOLEAN_STATES, sim=True, s=True, nao=False, n=False,
                              **{"não": False})
    return cfg


def ler_config(caminho):
    cfg = nova_config()
    if not cfg.read(caminho, encoding="utf-8"):
        print(f"Nao achei o arquivo de configuracao {caminho}")
        sys.exit(1)
    return cfg


def main():
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s")
    args = sys.argv[1:]
    caminho = "/etc/boviguard/cerca.conf"
    if args and args[-1].endswith(".conf"):
        caminho = args.pop()

    if args and args[0] in ("--testar", "--mostrar"):
        cfg = ler_config(caminho)
        try:
            cerca = carregar_cerca(cfg)
        except CercaInvalida as erro:
            print(f"ERRO na cerca: {erro}")
            return 1
        if args[0] == "--mostrar":
            print(f"Cerca com {len(cerca.pontos)} cantos, area {cerca.area_m2():.0f} m2 "
                  f"({cerca.area_m2() / 10000:.2f} hectares), margem {cerca.margem_m:.0f} m")
            for i, (lat, lng) in enumerate(cerca.pontos, 1):
                print(f"  canto {i}: {lat:.7f}, {lng:.7f}   {link_mapa(lat, lng)}")
            return 0
        if len(args) != 3:
            print("Uso: cerca_virtual.py --testar LATITUDE LONGITUDE")
            return 1
        lat, lng = float(args[1]), float(args[2])
        situacao, dist = cerca.classificar(lat, lng)
        texto = f"{abs(dist):.1f} m {'da borda, do lado de dentro' if dist < 0 else 'da borda, do lado de fora'}"
        print(f"{lat}, {lng} -> {situacao.upper()} ({texto})")
        return 0

    cfg = ler_config(caminho)
    try:
        servico = Servico(cfg)
    except CercaInvalida as erro:
        log.error("A cerca em %s esta errada: %s", caminho, erro)
        return 1
    rodando = {"sim": True}

    def sinal_parar(*_):
        rodando["sim"] = False

    signal.signal(signal.SIGTERM, sinal_parar)
    signal.signal(signal.SIGINT, sinal_parar)
    servico.rodar(parar=lambda: not rodando["sim"])
    return 0


if __name__ == "__main__":
    sys.exit(main())
