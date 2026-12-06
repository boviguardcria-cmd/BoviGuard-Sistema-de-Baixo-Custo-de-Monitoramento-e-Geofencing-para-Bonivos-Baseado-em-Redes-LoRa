#!/usr/bin/env python3
# BOVIGUARD V3.1 - Troca um valor num arquivo .conf SEM apagar os comentarios.
# Uso (o instalar.sh usa assim):  python3 editar_conf.py ARQUIVO SECAO CHAVE  (valor pela entrada padrao)
import sys


def definir(caminho, secao, chave, valor):
    with open(caminho, encoding="utf-8") as f:
        linhas = f.read().splitlines()
    secao_atual = None
    fim_secao = None
    for i, linha in enumerate(linhas):
        s = linha.strip()
        if s.startswith("[") and s.endswith("]"):
            if secao_atual == secao and fim_secao is None:
                fim_secao = i
            secao_atual = s[1:-1].strip()
            continue
        if secao_atual == secao and not linha[:1].isspace() and "=" in s and not s.startswith(("#", ";")):
            nome = s.split("=", 1)[0].strip()
            if nome == chave:
                linhas[i] = f"{chave} = {valor}"
                break
    else:
        # chave nao existe: cria no fim da secao (ou cria a secao)
        if secao_atual == secao and fim_secao is None:
            fim_secao = len(linhas)
        if fim_secao is None:
            linhas += ["", f"[{secao}]", f"{chave} = {valor}"]
        else:
            linhas.insert(fim_secao, f"{chave} = {valor}")
    with open(caminho, "w", encoding="utf-8") as f:
        f.write("\n".join(linhas) + "\n")


if __name__ == "__main__":
    if len(sys.argv) != 4:
        print("Uso: editar_conf.py ARQUIVO SECAO CHAVE  (valor pela entrada padrao)")
        sys.exit(1)
    definir(sys.argv[1], sys.argv[2], sys.argv[3], sys.stdin.read().strip())
