# BoviGuard v3.0 — Gateway: LoRa direto no Raspberry Pi 4

Na v3.0 o rádio **SX1276 fica ligado direto no SPI do Raspberry Pi**, sem o ESP32 receptor.
O Raspberry Pi recebe as coleiras, publica no broker local (Mosquitto) e repassa tudo para o **EMQX Cloud** quando tem internet.

```
COLEIRA ──LoRa 915 MHz──▶ SX1276 ──SPI──▶ RASPBERRY PI 4
                                          ├─ receptor_lora_mqtt.py (Python)
                                          ├─ Mosquitto (broker local, funciona sem internet)
                                          └─ ponte Mosquitto ──TLS 8883──▶ EMQX Cloud (dashboard / avisos)
```

**A coleira não muda:** é o mesmo `coleira.ino` da v2.3 (915 MHz, SF7, BW125, CRC ligado, 14 dBm).

## Pinagem SX1276 → Raspberry Pi 4 (pinos físicos)
| SX1276 | Pino físico | GPIO |
|---|---|---|
| VCC (3,3 V) | 1 | 3V3 |
| GND | 6 | GND |
| MOSI | 19 | GPIO10 |
| MISO | 21 | GPIO9 |
| SCK | 23 | GPIO11 |
| NSS | 24 | GPIO8 (CE0) |
| RST | 22 | GPIO25 |
| DIO0 | 18 | GPIO24 |

⚠️ **Nunca** ligar o VCC do rádio nos pinos 2 ou 4 (5 V): queima o SX1276.
⚠️ Antena sempre conectada antes de ligar. O módulo tem que ser de **915 MHz**, igual ao da coleira.
O DIO0 fica ligado, mas o receptor lê o aviso de pacote pelo registrador do rádio: funciona mesmo se o DIO0 tiver mau contato.

## Arquivos (pasta `raspberry/`)
| Arquivo | Para que serve |
|---|---|
| `instalar.sh` | Instala e configura tudo (rode com `sudo bash instalar.sh`) |
| `receptor_lora_mqtt.py` | Programa principal: rádio → MQTT |
| `sx1276.py` | Comunicação com o rádio pelo SPI (mesma configuração da coleira) |
| `mensagem_coleira.py` | Leitura da mensagem da coleira (tradução fiel do `mensagem_coleira.h`) |
| `testar_lora.py` | Teste rápido do rádio |
| `receptor_exemplo.conf` | Modelo da configuração (sem senha) |
| `boviguard-mosquitto.conf` | Broker local: porta 1883, só com usuário e senha |
| `emqx_ponte_exemplo.conf` | Modelo da ponte para o EMQX (sem senha) |
| `boviguard-receptor.service` | Faz o receptor ligar sozinho com o Pi |

## Passo a passo no Raspberry Pi
1. **Raspberry Pi OS:** gravar com o Raspberry Pi Imager → *Raspberry Pi OS Lite (64-bit)*. Em "Editar configurações": hostname e usuário `boviguard`, Wi-Fi (país BR), SSH ligado.
2. **Wi-Fi:** já configurado no passo 1. Entrar pelo notebook: `ssh boviguard@boviguard.local`
3. **Copiar a pasta** (no notebook, dentro de `firmware/v3.0/gateway_raspberry`):
   `scp -r raspberry boviguard@boviguard.local:~`
4. **Instalar** (dentro do Pi):
   ```
   cd ~/raspberry
   sudo bash instalar.sh
   ```
   O instalador **liga o SPI sozinho**, pede a **senha do broker local** (crie uma: letras e números, mínimo 6) e pergunta se liga a **ponte para o EMQX** (responda `s` e digite a senha do EMQX que está no `segredos.h`).
   Se ele pedir, reinicie: `sudo reboot`. O receptor liga sozinho depois.
5. **Testar o rádio** (dentro do Pi):
   ```
   sudo systemctl stop boviguard-receptor
   sudo python3 /opt/boviguard/testar_lora.py ouvir
   ```
   Tem que aparecer `LoRa OK!`. Aperte EN na coleira: o pacote aparece na tela. Depois: `sudo systemctl start boviguard-receptor`
6. **Ver no broker:**
   `mosquitto_sub -h localhost -u gateway01 -P 'SENHA' -t 'boviguard/#' -v`

## Tópicos MQTT
| Tópico | Conteúdo |
|---|---|
| `boviguard/gado/<id>` | Posição da coleira (fica guardada: retain) |
| `boviguard/gateway/GW01/status` | `online` / `sem_radio` / `offline` |
| `boviguard/gateway/GW01/nuvem` | `1` = ponte com o EMQX conectada, `0` = sem nuvem |
| `boviguard/gateway/GW01/descartados` | Mensagens recusadas (com o motivo) |
| `boviguard/gateway/GW01/estatisticas` | Contadores a cada 60 s |

Exemplo de `boviguard/gado/BOVI-001`:
```json
{"id": "BOVI-001", "status": "ok", "lat": -9.17, "lng": -36.68, "sat": 7, "hdop": 1.2,
 "rssi": -57, "snr": 9.0, "gateway": "GW01", "uptime_s": 2, "hora": "2026-12-04T11:45:54"}
```
A `hora` vem do relógio do Pi. O Pi 4 não tem relógio com bateria: sem internet, a hora pode ficar errada depois de desligar.

## Se der problema
| O que aparece | O que fazer |
|---|---|
| `testar_lora.py` diz `/dev/spidev0.0 não existe` | `sudo raspi-config nonint do_spi 0` e `sudo reboot` |
| `versão lida 0x00` | Sem energia ou MISO solto: conferir pino 1, pino 6 e pino 21 |
| `versão lida 0xFF` | Conferir MISO (21), NSS (24) e SCK (23) |
| Status `sem_radio` | O rádio parou de responder; o receptor tenta de novo a cada 5 s |
| `nuvem` = `0` | Sem internet ou senha do EMQX errada: `journalctl -u mosquitto -n 30` |
| Ver o que o receptor está fazendo | `journalctl -u boviguard-receptor -f` |

## Senhas
`/etc/boviguard/receptor.conf` e `/etc/mosquitto/conf.d/boviguard-emqx.conf` têm senhas reais e **ficam só no Raspberry Pi**. Nunca vão para o GitHub.

## O que foi testado (sem o Raspberry Pi, por simulação)
- Leitura da mensagem: resultado idêntico ao `mensagem_coleira.h` em 42 casos escolhidos e 20.000 mensagens aleatórias.
- Rádio simulado: configuração igual à da coleira (915 MHz, SF7, BW125, 4/5, sincronismo 0x12, CRC), pacote normal, erro de CRC, pacote que passa do fim da memória do rádio, queda e volta do rádio.
- Ponta a ponta: rádio simulado → receptor → Mosquitto local → ponte TLS → broker no papel do EMQX, com retain, envio guardado enquanto a "nuvem" estava fora e SNI (exigido pelo EMQX).
- Instalador: senha errada, senhas diferentes, senha com espaço, configuração gerada e permissões dos arquivos.
O teste com o SX1276 de verdade é feito no Raspberry Pi (passo 5).
