# =====================================================================
# BOVIGUARD - VERSAO 3.0 - Leitura da mensagem da coleira (em Python)
# Traducao fiel do comum/mensagem_coleira.h (usado no ESP32 receptor da
# v2.x): aceita e recusa exatamente as mesmas mensagens.
#
# Formatos aceitos:
#   coleira atual:        "BOVI-001,LAT:-9.170000,LNG:-36.680000,SAT:7,HDOP:1.20"
#   coleira sem GPS:      "BOVI-001,ERRO:SEM_SINAL_GPS"
#   codigo do professor:  "BOVI-001,LAT:-9.170000,LNG:-36.680000"
#   coleira V1.0 antiga:  "Bovino1, Lat: -9.17, Lng: -36.68, Sat: 7, HDOP: 1.20"
#   coleira V1.0 sem GPS: "Bovino1, SEM GPS"
#   formato curto antigo: "001,-8.8921,-36.4952"
# Os rotulos (LAT, Lat, lat...) podem vir em maiusculas ou minusculas.
#
# Recusa: ID com caracteres proibidos, coordenadas fora do mundo,
# numero mal escrito e posicao 0,0 (tipica de GPS sem sinal).
# =====================================================================

import math
import re

_NUMERO = re.compile(r"[+-]?(\d+(\.\d*)?|\.\d+)([eE][+-]?\d+)?")
_ID = re.compile(r"[A-Za-z0-9_-]{1,20}")


class Leitura:
    def __init__(self):
        self.id = ""
        self.sem_gps = False
        self.lat = self.lng = self.hdop = None
        self.sat = None


def _aparar(texto):
    return texto.lstrip(" \t").rstrip(" \t\r\n")


def _numero(texto):
    """Le um numero decimal (ex.: -9.17, 1e3). Devolve None se mal escrito."""
    s = _aparar(texto).rstrip(" ")
    if not _NUMERO.fullmatch(s):
        return None
    valor = float(s)
    return valor if math.isfinite(valor) else None


def _comeca(texto, prefixo):
    return texto[:len(prefixo)].upper() == prefixo.upper()


def _inteiro(valor):
    """Converte para inteiro so se o numero nao tiver parte fracionaria."""
    return int(valor) if valor == int(valor) else None


def interpretar_mensagem(texto):
    """Devolve (Leitura, None) se a mensagem e valida,
    ou (None, motivo) se foi recusada."""
    L = Leitura()
    partes = [_aparar(p) for p in texto[:255].split(",")][:10]

    if not _ID.fullmatch(partes[0]):
        return None, "id_invalido"
    L.id = partes[0]

    if len(partes) < 2:
        return None, "sem_dados"

    posicional = 0  # campos sem rotulo: lat, lng, sat, hdop (nessa ordem)
    for t in partes[1:]:
        if t == "":
            return None, "campo_vazio"

        if _comeca(t, "ERRO:") or t.upper() == "SEM GPS":
            L.sem_gps = True
            continue
        if _comeca(t, "LAT:"):
            v = _numero(t[4:])
            if v is None:
                return None, "lat_invalida"
            L.lat = v
            continue
        if _comeca(t, "LNG:") or _comeca(t, "LON:"):
            v = _numero(t[4:])
            if v is None:
                return None, "lng_invalida"
            L.lng = v
            continue
        if _comeca(t, "SAT:"):
            v = _numero(t[4:])
            if v is None or _inteiro(v) is None:
                return None, "sat_invalido"
            L.sat = _inteiro(v)
            continue
        if _comeca(t, "HDOP:"):
            v = _numero(t[5:])
            if v is None:
                return None, "hdop_invalido"
            L.hdop = v
            continue
        if ":" in t:
            continue  # rotulo desconhecido: ignora (versoes futuras)

        v = _numero(t)
        if v is None:
            return None, "numero_invalido"
        if posicional == 0:
            L.lat = v
        elif posicional == 1:
            L.lng = v
        elif posicional == 2:
            if _inteiro(v) is None:
                return None, "sat_invalido"
            L.sat = _inteiro(v)
        elif posicional == 3:
            L.hdop = v
        posicional += 1

    if L.sem_gps:
        return L, None  # valido mesmo sem posicao
    if L.lat is None or L.lng is None:
        return None, "sem_posicao"
    if not -90.0 <= L.lat <= 90.0:
        return None, "lat_fora_da_faixa"
    if not -180.0 <= L.lng <= 180.0:
        return None, "lng_fora_da_faixa"
    if L.lat == 0.0 and L.lng == 0.0:
        return None, "posicao_zero"
    if L.sat is not None and not 0 <= L.sat <= 99:
        return None, "sat_fora_da_faixa"
    if L.hdop is not None and not 0.0 <= L.hdop <= 99.99:
        return None, "hdop_fora_da_faixa"
    return L, None
