# Gateway com Raspberry Pi 4 — BoviGuard V2.0

```
coleira --LoRa 915 MHz--> ESP32 + SX1276 --cabo USB--> Raspberry Pi 4 --> Mosquitto (broker MQTT)
                          (esp32_receptor)            (ponte_lora_mqtt.py)
```

O ESP32 só escuta o rádio, confere a mensagem e manda uma linha pelo cabo USB.
O Raspberry Pi roda o **broker MQTT (Mosquitto)** e a **ponte**, que publica cada
leitura no broker. O cabo USB também alimenta o ESP32.

## 1. Gravar o ESP32
1. Abra `esp32_receptor/esp32_receptor.ino` no Arduino IDE (o `mensagem_coleira.h` fica na mesma pasta).
2. Placa **ESP32 Dev Module**, porta **/dev/ttyUSB0** (ou COMx no Windows) → **Carregar**.
3. No Monitor Serial (115200) aparece `# LoRa iniciado. Escutando as coleiras em 915 MHz.`
   Feche o Monitor Serial antes de ligar no Raspberry Pi.

Ligação do LoRa: a mesma da coleira (SS 5, SCK 18, MISO 19, MOSI 23, RST 14, DIO0 4).

## 2. Preparar o Raspberry Pi 4
1. Instale o **Raspberry Pi OS** no cartão (Raspberry Pi Imager) e ligue o Pi na rede.
2. Copie a pasta `raspberry` para o Pi (pendrive ou `git clone` do repositório).
3. Ligue o ESP32 numa porta USB do Pi e confira: `ls /dev/ttyUSB*` (deve aparecer `/dev/ttyUSB0`).
4. Dentro da pasta `raspberry`, rode:
   ```
   sudo bash instalar.sh
   ```
   Ele instala o Mosquitto, pede **uma senha** para o broker (só letras e números, com 6 ou
   mais caracteres; digite duas vezes) e deixa a ponte ligando sozinha quando o Pi liga.
   A ponte acha o ESP32 sozinha (`/dev/ttyUSB*` ou `/dev/ttyACM*`).

## 3. Conferir
- Ponte: `journalctl -u boviguard-ponte -f` → deve mostrar `ESP32 conectado` e `Conectado ao broker`.
- Broker: `mosquitto_sub -h localhost -u gateway01 -P 'SENHA' -t 'boviguard/#' -v`

## Tópicos MQTT
| Tópico | Conteúdo |
|---|---|
| `boviguard/gado/<id>` | Última leitura da coleira (JSON, retida no broker) |
| `boviguard/gateway/GW01/status` | `online`, `sem_esp32` ou `offline` |
| `boviguard/gateway/GW01/esp32` | Sinal de vida do ESP32 (a cada 1 min) |
| `boviguard/gateway/GW01/descartados` | Pacotes que não eram de coleira |

Exemplo de leitura:
```json
{"id":"BOVI-001","status":"ok","lat":-9.170000,"lng":-36.680000,"sat":7,"hdop":1.20,"rssi":-80,"snr":9.5,"gateway":"GW01","uptime_s":12}
```

## Segurança
- O broker só aceita quem tem usuário e senha (`allow_anonymous false`).
- A senha fica em `/etc/boviguard/ponte.conf` no Pi. **Não envie o `ponte.conf` com a senha ao GitHub.**
- A porta 1883 fica aberta só na rede local. Não abra essa porta para a internet no roteador.

## Próximo passo
Painel (Node-RED) no mesmo Raspberry Pi, assinando `boviguard/gado/#`.
