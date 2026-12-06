#!/usr/bin/env python3
# =====================================================================
# BOVIGUARD V3.0 - Teste rapido do radio LoRa no Raspberry Pi
#   python3 testar_lora.py          -> confere se o SX1276 responde
#   python3 testar_lora.py ouvir    -> mostra na tela os pacotes da coleira
# Pare o servico antes, para os dois nao usarem o radio ao mesmo tempo:
#   sudo systemctl stop boviguard-receptor
# (Depois: sudo systemctl start boviguard-receptor)
# =====================================================================

import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sx1276 import SX1276, RadioNaoResponde  # noqa: E402


def main():
    if not os.path.exists("/dev/spidev0.0"):
        print("ERRO: /dev/spidev0.0 nao existe: o SPI esta desligado.")
        print("Rode:  sudo raspi-config nonint do_spi 0  e depois  sudo reboot")
        return 1

    radio = SX1276()
    try:
        aviso = radio.iniciar()
    except RadioNaoResponde as erro:
        print(f"ERRO: o radio nao respondeu ({erro}).")
        print("  0x00 -> sem energia ou MISO solto: confira VCC (pino 1), GND (pino 6) e MISO (pino 21)")
        print("  0xFF -> confira MISO (21), NSS (24) e SCK (23)")
        print("  outro valor -> mau contato ou fio trocado (MOSI 19 / MISO 21)")
        return 1
    except PermissionError:
        print("ERRO: sem permissao no SPI. Rode com sudo:  sudo python3 testar_lora.py")
        return 1

    print("LoRa OK! O SX1276 respondeu 0x12 e esta ouvindo em 915 MHz.")
    if aviso:
        print(f"Aviso: {aviso}. Funciona, mas confira o RST (pino 22).")

    if len(sys.argv) > 1 and sys.argv[1] == "ouvir":
        print("Esperando pacotes da coleira (aperte EN na coleira). Ctrl+C para sair.")
        try:
            while True:
                r = radio.receber()
                if r:
                    estado, dados, rssi, snr = r
                    texto = "(erro de CRC)" if dados is None else dados.decode("ascii", "replace")
                    print(f"[{time.strftime('%H:%M:%S')}] RSSI {rssi} dBm, SNR {snr:.1f} dB: {texto}")
                time.sleep(0.02)
        except KeyboardInterrupt:
            print()
    radio.fechar()
    return 0


if __name__ == "__main__":
    sys.exit(main())
