# BoviGuard — Firmware (célula de programação)

Lucas França, Lara e Danielly.

## Versões
| Pasta | O que é |
|---|---|
| `v1.0/` | Códigos antigos (pinagem antiga). **Não alterar.** Ficam guardados para consulta. |
| `v2.0/` | **Versão final em desenvolvimento**, com a pinagem definitiva. |

Cada mudança nova vira uma versão nova (`v2.1`, `v3.0`…), sem misturar com as anteriores.
No Git, marque também com tag: `git tag v1.0` (no último commit antigo) e `git tag v2.0`.

## Conteúdo da v2.0
| Pasta | Para que serve |
|---|---|
| `coleira/` | Firmware da coleira (base: código definitivo do professor + revisão) |
| `gateway_raspberry/` | **Gateway oficial:** ESP32 + LoRa ligado por USB ao Raspberry Pi 4, que roda o broker MQTT |
| `teste_gps/` | Teste só do GPS (pinos 16/17 não mudaram) |
| `comum/` | `mensagem_coleira.h`: leitura da mensagem da coleira (cópia usada no gateway) |

O gateway para o TagoIO foi descartado por decisão do professor (23/11): o projeto usa só o Raspberry Pi 4.

## Pinagem definitiva (coleira e gateway)
| Módulo | Pino do módulo | ESP32 |
|---|---|---|
| LoRa SX1276 | NSS (CS) | GPIO 5 |
| | MOSI | GPIO 23 |
| | MISO | GPIO 19 |
| | SCK | GPIO 18 |
| | RST | GPIO 14 |
| | DIO0 | GPIO 4 |
| GPS NEO-6M | TX | GPIO 16 (RX2) |
| | RX | GPIO 17 (TX2) |
| Todos | VCC / GND | trilha de 3,3 V do regulador / GND |

## Pacote LoRa da coleira v2.0
```
BOVI-001,LAT:-9.170000,LNG:-36.680000,SAT:7,HDOP:1.20
BOVI-001,ERRO:SEM_SINAL_GPS
```
O gateway v2.0 também aceita os formatos antigos da v1.0.

## Senhas
O `ponte.conf` (Raspberry Pi) tem a senha do broker e **nunca vai para o GitHub** (está no `.gitignore`). Antes de cada `git push`, rode `git status` e confira.

## Compilação conferida
ESP32 Dev Module, núcleo esp32 3.3.12, LoRa 0.8.0, TinyGPSPlus 1.0.3:
- coleira v2.0: 22% da memória
- ESP32 do gateway Raspberry: 22%
