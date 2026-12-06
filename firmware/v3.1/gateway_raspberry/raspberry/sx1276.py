# =====================================================================
# BOVIGUARD - GATEWAY RASPBERRY PI 4 - VERSAO 3.0
# Driver simples do radio LoRa SX1276 ligado direto no SPI do Raspberry Pi.
# Por Lucas Franca; Lara e Danielly.
#
# Pinagem (pinos FISICOS do conector de 40 pinos do Raspberry Pi 4):
#   VCC  -> pino 1  (3,3 V)    NUNCA nos pinos 2 ou 4 (5 V): queima o radio
#   GND  -> pino 6  (GND)
#   MOSI -> pino 19 (GPIO10)
#   MISO -> pino 21 (GPIO9)
#   SCK  -> pino 23 (GPIO11)
#   NSS  -> pino 24 (GPIO8 / CE0)  -> controlado pelo proprio SPI (spidev0.0)
#   RST  -> pino 22 (GPIO25)
#   DIO0 -> pino 18 (GPIO24)       -> ligado, mas este driver le o aviso de
#                                     "pacote chegou" pelo registrador, entao
#                                     funciona mesmo se o DIO0 tiver mau contato
#
# A configuracao do radio e IGUAL a da coleira (biblioteca LoRa de Sandeep
# Mistry, usada no coleira.ino): 915 MHz, SF7, largura 125 kHz, codigo 4/5,
# cabecalho explicito, preambulo 8, palavra de sincronismo 0x12, CRC ligado.
# Se mudar algo aqui, mude igual na coleira, senao um nao ouve o outro.
# =====================================================================

import time

# Registradores do SX1276 (mesmos nomes da biblioteca LoRa do Arduino)
REG_FIFO = 0x00
REG_OP_MODE = 0x01
REG_FRF_MSB = 0x06
REG_FRF_MID = 0x07
REG_FRF_LSB = 0x08
REG_LNA = 0x0C
REG_FIFO_ADDR_PTR = 0x0D
REG_FIFO_TX_BASE_ADDR = 0x0E
REG_FIFO_RX_BASE_ADDR = 0x0F
REG_FIFO_RX_CURRENT_ADDR = 0x10
REG_IRQ_FLAGS = 0x12
REG_RX_NB_BYTES = 0x13
REG_PKT_SNR_VALUE = 0x19
REG_PKT_RSSI_VALUE = 0x1A
REG_MODEM_CONFIG_1 = 0x1D
REG_MODEM_CONFIG_2 = 0x1E
REG_PREAMBLE_MSB = 0x20
REG_PREAMBLE_LSB = 0x21
REG_MODEM_CONFIG_3 = 0x26
REG_DETECTION_OPTIMIZE = 0x31
REG_INVERTIQ = 0x33
REG_DETECTION_THRESHOLD = 0x37
REG_SYNC_WORD = 0x39
REG_INVERTIQ2 = 0x3B
REG_DIO_MAPPING_1 = 0x40
REG_VERSION = 0x42

MODO_LORA = 0x80
MODO_SLEEP = 0x00
MODO_STANDBY = 0x01
MODO_RX_CONTINUO = 0x05

IRQ_ERRO_CRC = 0x20
IRQ_RX_PRONTO = 0x40

VERSAO_SX1276 = 0x12  # o chip responde 0x12 quando esta ligado e conversando

# Valores da configuracao da coleira (padrao da biblioteca LoRa + enableCrc)
CONFIG_1 = 0x72      # largura 125 kHz (0x70) + codigo 4/5 (0x02) + cabecalho explicito
CONFIG_2 = 0x74      # SF7 (0x70) + CRC ligado (0x04)
CONFIG_3 = 0x04      # AGC automatico (igual a biblioteca)
SINCRONISMO = 0x12   # palavra de sincronismo padrao da biblioteca LoRa
PREAMBULO = 8


class RadioNaoResponde(Exception):
    """O SX1276 nao respondeu 0x12: sem energia, fio solto ou fio trocado."""


class SX1276:
    def __init__(self, barramento=0, dispositivo=0, pino_reset=25,
                 frequencia_hz=915_000_000, velocidade_spi_hz=1_000_000,
                 modulo_spi=None):
        self.barramento = barramento
        self.dispositivo = dispositivo
        self.pino_reset = pino_reset
        self.frequencia_hz = frequencia_hz
        self.velocidade_spi_hz = velocidade_spi_hz
        self._modulo_spi = modulo_spi  # permite testar sem o Raspberry Pi
        self.spi = None
        self._reset = None

    # ----------------------------------------------------------- SPI
    def _abrir(self):
        if self.spi is not None:
            return
        if self._modulo_spi is None:
            import spidev  # pacote: python3-spidev
            self._modulo_spi = spidev
        spi = self._modulo_spi.SpiDev()
        spi.open(self.barramento, self.dispositivo)
        spi.max_speed_hz = self.velocidade_spi_hz
        spi.mode = 0
        self.spi = spi

    def ler(self, registrador):
        return self.spi.xfer2([registrador & 0x7F, 0x00])[1]

    def escrever(self, registrador, valor):
        self.spi.xfer2([registrador | 0x80, valor & 0xFF])

    def versao(self):
        return self.ler(REG_VERSION)

    # --------------------------------------------------------- reset
    def _pulso_reset(self):
        """Reinicia o radio pelo pino RST. Se o GPIO nao estiver
        disponivel, segue sem reset (o radio ja liga pronto)."""
        if self.pino_reset is None:
            return
        if self._reset is None:
            try:
                from gpiozero import DigitalOutputDevice  # pacote: python3-gpiozero
                self._reset = DigitalOutputDevice(self.pino_reset, initial_value=True)
            except Exception as erro:  # sem gpiozero ou sem permissao
                self.pino_reset = None
                raise RuntimeError(f"sem acesso ao pino de reset GPIO25 ({erro})") from erro
        self._reset.off()
        time.sleep(0.01)
        self._reset.on()
        time.sleep(0.01)

    # ------------------------------------------------------- iniciar
    def iniciar(self):
        """Liga e configura o radio para ouvir as coleiras.
        Levanta RadioNaoResponde se o chip nao responder."""
        self._abrir()
        aviso_reset = None
        try:
            self._pulso_reset()
        except RuntimeError as erro:
            aviso_reset = str(erro)

        v = self.versao()
        if v != VERSAO_SX1276:
            raise RadioNaoResponde(f"versao lida 0x{v:02X} (esperado 0x12)")

        self.escrever(REG_OP_MODE, MODO_LORA | MODO_SLEEP)  # LoRa so muda em sleep
        time.sleep(0.01)

        frf = (self.frequencia_hz << 19) // 32_000_000
        self.escrever(REG_FRF_MSB, (frf >> 16) & 0xFF)
        self.escrever(REG_FRF_MID, (frf >> 8) & 0xFF)
        self.escrever(REG_FRF_LSB, frf & 0xFF)

        self.escrever(REG_FIFO_TX_BASE_ADDR, 0)
        self.escrever(REG_FIFO_RX_BASE_ADDR, 0)
        self.escrever(REG_LNA, self.ler(REG_LNA) | 0x03)  # ganho maximo na recepcao
        self.escrever(REG_MODEM_CONFIG_1, CONFIG_1)
        self.escrever(REG_MODEM_CONFIG_2, CONFIG_2)
        self.escrever(REG_MODEM_CONFIG_3, CONFIG_3)
        self.escrever(REG_PREAMBLE_MSB, (PREAMBULO >> 8) & 0xFF)
        self.escrever(REG_PREAMBLE_LSB, PREAMBULO & 0xFF)
        self.escrever(REG_SYNC_WORD, SINCRONISMO)
        self.escrever(REG_DETECTION_OPTIMIZE, 0xC3)   # valor para SF7 a SF12
        self.escrever(REG_DETECTION_THRESHOLD, 0x0A)  # valor para SF7 a SF12
        self.escrever(REG_INVERTIQ, 0x27)             # IQ normal (igual a coleira)
        self.escrever(REG_INVERTIQ2, 0x1D)

        self.escrever(REG_OP_MODE, MODO_LORA | MODO_STANDBY)
        self.ouvir()
        return aviso_reset

    def ouvir(self):
        """Coloca o radio em recepcao continua."""
        self.escrever(REG_DIO_MAPPING_1, 0x00)  # DIO0 = pacote recebido
        self.escrever(REG_IRQ_FLAGS, 0xFF)      # limpa avisos antigos
        self.escrever(REG_FIFO_ADDR_PTR, 0)
        self.escrever(REG_OP_MODE, MODO_LORA | MODO_RX_CONTINUO)

    def esta_ouvindo(self):
        """True se o radio responde e continua em recepcao continua."""
        return (self.versao() == VERSAO_SX1276 and
                self.ler(REG_OP_MODE) == (MODO_LORA | MODO_RX_CONTINUO))

    # ------------------------------------------------------- receber
    def receber(self):
        """Verifica se chegou pacote.
        Devolve None (nada chegou), ("erro_crc", None, rssi, snr)
        ou ("ok", bytes, rssi, snr)."""
        avisos = self.ler(REG_IRQ_FLAGS)
        if not avisos & IRQ_RX_PRONTO:
            return None
        self.escrever(REG_IRQ_FLAGS, avisos)  # limpa os avisos lidos

        rssi = self.ler(REG_PKT_RSSI_VALUE) - (157 if self.frequencia_hz >= 525_000_000 else 164)
        snr_bruto = self.ler(REG_PKT_SNR_VALUE)
        snr = (snr_bruto - 256 if snr_bruto > 127 else snr_bruto) * 0.25

        if avisos & IRQ_ERRO_CRC:
            return ("erro_crc", None, rssi, snr)

        tamanho = self.ler(REG_RX_NB_BYTES)
        self.escrever(REG_FIFO_ADDR_PTR, self.ler(REG_FIFO_RX_CURRENT_ADDR))
        # Leitura em rajada: cada byte lido no registrador FIFO avanca o ponteiro
        dados = bytes(self.spi.xfer2([REG_FIFO] + [0x00] * tamanho)[1:]) if tamanho else b""
        return ("ok", dados, rssi, snr)

    def fechar(self):
        try:
            if self.spi is not None:
                self.escrever(REG_OP_MODE, MODO_LORA | MODO_SLEEP)
                self.spi.close()
        except Exception:
            pass
        self.spi = None
        if self._reset is not None:
            try:
                self._reset.close()
            except Exception:
                pass
            self._reset = None
