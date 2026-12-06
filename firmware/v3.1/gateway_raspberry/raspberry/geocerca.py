# =====================================================================
# BOVIGUARD - VERSAO 3.1 - Geometria da cerca virtual (poligono)
# Por Lucas Franca; Lara e Danielly.
#
# A cerca e um poligono: os cantos do pasto, na ordem, dando a volta.
# Para as contas, os pontos sao convertidos para metros num plano centrado
# no pasto (erro desprezivel para areas de alguns quilometros).
#
# Um ponto e considerado FORA so se estiver fora do poligono E mais longe
# da borda do que a margem (o GPS erra alguns metros). Perto da borda,
# mesmo do lado de fora, conta como DENTRO (evita alarme falso).
# =====================================================================

import math

METROS_POR_GRAU_LAT = 110_574.0
METROS_POR_GRAU_LNG_EQUADOR = 111_320.0


class CercaInvalida(Exception):
    """Os pontos da cerca nao formam um poligono valido."""


def ler_pontos(texto):
    """Le os cantos escritos assim (um por linha), como o Google Maps copia:
        -9.1234567, -36.1234567
    Aceita tambem ponto-e-virgula entre os pontos e linhas em branco."""
    pontos = []
    for linha_num, linha in enumerate(texto.replace(";", "\n").splitlines(), 1):
        linha = linha.split("#", 1)[0].strip().strip("()[]")
        if not linha:
            continue
        partes = [p.strip() for p in linha.split(",")]
        if len(partes) != 2:
            raise CercaInvalida(f"ponto {linha_num} mal escrito: '{linha}' (use: latitude, longitude)")
        try:
            lat, lng = float(partes[0]), float(partes[1])
        except ValueError:
            raise CercaInvalida(f"ponto {linha_num} nao e numero: '{linha}'") from None
        pontos.append((lat, lng))
    return pontos


def _segmentos_cruzam(p1, p2, p3, p4):
    """True se o segmento p1-p2 cruza o segmento p3-p4 (no plano)."""
    def orient(a, b, c):
        v = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])
        return 0 if abs(v) < 1e-9 else (1 if v > 0 else -1)

    def no_segmento(a, b, c):
        return (min(a[0], b[0]) - 1e-9 <= c[0] <= max(a[0], b[0]) + 1e-9 and
                min(a[1], b[1]) - 1e-9 <= c[1] <= max(a[1], b[1]) + 1e-9)

    o1, o2 = orient(p1, p2, p3), orient(p1, p2, p4)
    o3, o4 = orient(p3, p4, p1), orient(p3, p4, p2)
    if o1 != o2 and o3 != o4:
        return True
    return ((o1 == 0 and no_segmento(p1, p2, p3)) or (o2 == 0 and no_segmento(p1, p2, p4)) or
            (o3 == 0 and no_segmento(p3, p4, p1)) or (o4 == 0 and no_segmento(p3, p4, p2)))


def _dist_ponto_segmento(p, a, b):
    ax, ay = a
    bx, by = b
    px, py = p
    dx, dy = bx - ax, by - ay
    comp2 = dx * dx + dy * dy
    if comp2 == 0:
        return math.hypot(px - ax, py - ay)
    t = max(0.0, min(1.0, ((px - ax) * dx + (py - ay) * dy) / comp2))
    return math.hypot(px - (ax + t * dx), py - (ay + t * dy))


class Cerca:
    def __init__(self, pontos, margem_m=10.0):
        pontos = [(float(a), float(b)) for a, b in pontos]
        if len(pontos) >= 2 and pontos[0] == pontos[-1]:
            pontos = pontos[:-1]  # o ultimo repetia o primeiro: tira
        if len(pontos) < 3:
            raise CercaInvalida("a cerca precisa de pelo menos 3 cantos")
        for i, (lat, lng) in enumerate(pontos, 1):
            if not (-90 <= lat <= 90 and -180 <= lng <= 180):
                raise CercaInvalida(f"canto {i} fora do mundo: {lat}, {lng} "
                                    "(conferir se nao trocou latitude e longitude)")
        if len(set(pontos)) != len(pontos):
            raise CercaInvalida("tem canto repetido na cerca")
        if margem_m < 0:
            raise CercaInvalida("a margem nao pode ser negativa")

        self.pontos = pontos
        self.margem_m = float(margem_m)
        self.lat0 = sum(p[0] for p in pontos) / len(pontos)
        self.lng0 = sum(p[1] for p in pontos) / len(pontos)
        self._cos0 = math.cos(math.radians(self.lat0))
        self._xy = [self.para_metros(lat, lng) for lat, lng in pontos]

        largura = max(abs(x) for x, _ in self._xy) + max(abs(y) for _, y in self._xy)
        if largura > 50_000:
            raise CercaInvalida("a cerca tem mais de 50 km: conferir os pontos")

        n = len(self._xy)
        for i in range(n):
            for j in range(i + 1, n):
                if j == i + 1 or (i == 0 and j == n - 1):
                    continue  # lados vizinhos se tocam no canto: normal
                if _segmentos_cruzam(self._xy[i], self._xy[(i + 1) % n],
                                     self._xy[j], self._xy[(j + 1) % n]):
                    raise CercaInvalida(
                        f"os lados da cerca se cruzam (lado {i + 1} com lado {j + 1}): "
                        "os cantos precisam estar na ordem, dando a volta no pasto")
        if self.area_m2() < 1.0:
            raise CercaInvalida("a cerca nao tem area (cantos alinhados)")

    def para_metros(self, lat, lng):
        x = (lng - self.lng0) * METROS_POR_GRAU_LNG_EQUADOR * self._cos0
        y = (lat - self.lat0) * METROS_POR_GRAU_LAT
        return (x, y)

    def area_m2(self):
        s = 0.0
        n = len(self._xy)
        for i in range(n):
            x1, y1 = self._xy[i]
            x2, y2 = self._xy[(i + 1) % n]
            s += x1 * y2 - x2 * y1
        return abs(s) / 2.0

    def dentro_do_poligono(self, lat, lng):
        """Teste do raio (par/impar): True se o ponto esta dentro."""
        x, y = self.para_metros(lat, lng)
        dentro = False
        n = len(self._xy)
        for i in range(n):
            x1, y1 = self._xy[i]
            x2, y2 = self._xy[(i + 1) % n]
            if (y1 > y) != (y2 > y):
                x_cruza = x1 + (y - y1) * (x2 - x1) / (y2 - y1)
                if x < x_cruza:
                    dentro = not dentro
        return dentro

    def distancia_borda_m(self, lat, lng):
        p = self.para_metros(lat, lng)
        n = len(self._xy)
        return min(_dist_ponto_segmento(p, self._xy[i], self._xy[(i + 1) % n]) for i in range(n))

    def classificar(self, lat, lng):
        """Devolve ("dentro" ou "fora", distancia da borda em metros).
        A distancia e positiva para fora e negativa para dentro."""
        d = self.distancia_borda_m(lat, lng)
        if self.dentro_do_poligono(lat, lng):
            return "dentro", -d
        if d <= self.margem_m:
            return "dentro", d  # fora, mas dentro da margem do erro do GPS
        return "fora", d
