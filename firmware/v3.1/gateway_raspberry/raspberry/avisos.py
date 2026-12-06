#!/usr/bin/env python3
# =====================================================================
# BOVIGUARD - VERSAO 3.1 - Notificacoes remotas pelo Telegram
# Por Lucas Franca; Lara e Danielly.
#
# Manda os alertas da cerca para um chat do Telegram (celular).
# Se a internet cair, os avisos ficam numa fila e sao enviados quando ela
# voltar (ate 200 avisos; os mais antigos saem primeiro).
#
# Uso pelo terminal:
#   python3 avisos.py --descobrir-chat TOKEN   -> mostra o chat_id
#   python3 avisos.py --testar [arquivo.conf]  -> manda uma mensagem de teste
# =====================================================================

import collections
import configparser
import json
import logging
import os
import sys
import threading
import time
import urllib.error
import urllib.request

log = logging.getLogger("avisos")

# Endereco da API (a variavel BOVIGUARD_TELEGRAM_API serve so para os testes)
API_PADRAO = os.environ.get("BOVIGUARD_TELEGRAM_API", "https://api.telegram.org")


def _chamar(api, token, metodo, dados=None, tempo_limite=15):
    """Chama a API do Telegram. Devolve o JSON da resposta."""
    url = f"{api.rstrip('/')}/bot{token}/{metodo}"
    corpo = json.dumps(dados or {}).encode("utf-8")
    pedido = urllib.request.Request(url, data=corpo, headers={"Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(pedido, timeout=tempo_limite) as resp:
            return json.loads(resp.read().decode("utf-8"))
    except urllib.error.HTTPError as erro:
        try:
            return json.loads(erro.read().decode("utf-8"))
        except Exception:
            return {"ok": False, "error_code": erro.code, "description": str(erro)}


class Telegram:
    """Envia mensagens em segundo plano, com fila e novas tentativas."""

    MAX_FILA = 200

    def __init__(self, token, chat_id, api=API_PADRAO, espera_erro_s=30):
        self.token = token.strip()
        self.chat_id = str(chat_id).strip()
        self.api = api
        self.espera_erro_s = espera_erro_s
        self.fila = collections.deque(maxlen=self.MAX_FILA)
        self.cond = threading.Condition()
        self.enviados = 0
        self.falhas = 0
        self._parar = False
        self._thread = threading.Thread(target=self._trabalhar, name="telegram", daemon=True)
        self._thread.start()

    def avisar(self, texto):
        with self.cond:
            if len(self.fila) == self.MAX_FILA:
                log.warning("Fila do Telegram cheia: o aviso mais antigo foi descartado.")
            self.fila.append(texto)
            self.cond.notify()

    def pendentes(self):
        with self.cond:
            return len(self.fila)

    def parar(self, esperar_s=5):
        """Tenta enviar o que falta (ate esperar_s) e para."""
        limite = time.time() + esperar_s
        while self.pendentes() and time.time() < limite:
            time.sleep(0.1)
        with self.cond:
            self._parar = True
            self.cond.notify()
        self._thread.join(timeout=2)

    def _trabalhar(self):
        while True:
            with self.cond:
                while not self.fila and not self._parar:
                    self.cond.wait()
                if self._parar:
                    return
                texto = self.fila[0]
            espera = self._enviar(texto)
            with self.cond:
                if espera == 0:
                    if self.fila and self.fila[0] is texto:
                        self.fila.popleft()
                    continue
                self.cond.wait(timeout=espera)  # sem internet: tenta de novo depois
                if self._parar:
                    return

    def _enviar(self, texto):
        """Devolve 0 se enviou, ou quantos segundos esperar para tentar de novo."""
        try:
            resp = _chamar(self.api, self.token, "sendMessage",
                           {"chat_id": self.chat_id, "text": texto,
                            "disable_web_page_preview": True})
        except Exception as erro:  # sem internet, DNS, tempo esgotado...
            self.falhas += 1
            log.warning("Telegram fora do ar (%s). Nova tentativa em %d s (%d na fila).",
                        erro, self.espera_erro_s, self.pendentes())
            return self.espera_erro_s
        if resp.get("ok"):
            self.enviados += 1
            log.info("Aviso enviado no Telegram.")
            return 0
        codigo = resp.get("error_code")
        if codigo == 429:  # muitas mensagens: o Telegram diz quanto esperar
            return int(resp.get("parameters", {}).get("retry_after", self.espera_erro_s))
        self.falhas += 1
        if codigo in (400, 401, 403, 404):
            # token errado, chat errado ou bot bloqueado: tentar de novo nao resolve
            log.error("Telegram recusou o aviso (%s: %s). Confira o token e o chat_id. "
                      "Aviso descartado.", codigo, resp.get("description"))
            return 0
        log.warning("Telegram respondeu erro %s. Nova tentativa em %d s.", codigo, self.espera_erro_s)
        return self.espera_erro_s


def descobrir_chat(token, api=API_PADRAO):
    """Mostra os chats que mandaram mensagem para o bot (para achar o chat_id)."""
    resp = _chamar(api, token, "getUpdates")
    if not resp.get("ok"):
        print(f"ERRO: o Telegram recusou o token ({resp.get('description')}).")
        return []
    chats = {}
    for atualizacao in resp.get("result", []):
        for chave in ("message", "channel_post", "my_chat_member"):
            msg = atualizacao.get(chave)
            if msg and "chat" in msg:
                chat = msg["chat"]
                nome = chat.get("title") or " ".join(
                    x for x in (chat.get("first_name"), chat.get("last_name")) if x)
                chats[chat["id"]] = nome or chat.get("username") or "?"
    return list(chats.items())


def main():
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s")
    if len(sys.argv) >= 3 and sys.argv[1] == "--descobrir-chat":
        chats = descobrir_chat(sys.argv[2])
        if not chats:
            print("Nenhuma mensagem encontrada. Mande /start para o bot no Telegram "
                  "(ou adicione o bot no grupo e mande /start no grupo) e rode de novo.")
            return 1
        for chat_id, nome in chats:
            print(f"chat_id = {chat_id}   ({nome})")
        return 0
    if len(sys.argv) >= 2 and sys.argv[1] == "--testar":
        caminho = sys.argv[2] if len(sys.argv) > 2 else "/etc/boviguard/cerca.conf"
        cfg = configparser.ConfigParser(interpolation=None)
        if not cfg.read(caminho, encoding="utf-8"):
            print(f"Nao achei {caminho}")
            return 1
        token = cfg.get("telegram", "token", fallback="").strip()
        chat = cfg.get("telegram", "chat_id", fallback="").strip()
        if not token or not chat:
            print("Telegram nao configurado (token e chat_id vazios).")
            return 1
        resp = _chamar(cfg.get("telegram", "api", fallback=API_PADRAO), token, "sendMessage",
                       {"chat_id": chat, "text": "✅ BoviGuard: teste de aviso. O Telegram esta funcionando!"})
        print("Mensagem de teste enviada!" if resp.get("ok") else f"ERRO: {resp.get('description')}")
        return 0 if resp.get("ok") else 1
    print(__doc__ or "Uso: avisos.py --descobrir-chat TOKEN | --testar [arquivo.conf]")
    return 1


if __name__ == "__main__":
    sys.exit(main())
