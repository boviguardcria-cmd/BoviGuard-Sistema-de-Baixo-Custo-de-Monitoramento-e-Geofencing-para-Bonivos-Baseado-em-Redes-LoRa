# BoviGuard v3.1 — Gateway Raspberry Pi 4: LoRa + cerca virtual + avisos

A v3.1 completa os passos 6 a 8 do plano:
- **6. TDMA:** cada coleira transmite no seu horário (está no código da coleira, ver `../coleira/`).
- **7. Geofencing:** cerca virtual em polígono, rodando no Raspberry Pi.
- **8. Notificações remotas:** alertas pelo MQTT/EMQX e no **Telegram** do celular.

```
COLEIRA ──LoRa──▶ SX1276 ──SPI──▶ RASPBERRY PI 4
 (TDMA: cada uma          ├─ receptor_lora_mqtt.py ─▶ Mosquitto (local)
  no seu horário)         ├─ cerca_virtual.py ◀──────┘   │
                          │     └─ alertas ─▶ MQTT + Telegram (celular)
                          └─ ponte Mosquitto ──TLS──▶ EMQX Cloud (dashboard)
```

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

⚠️ **Nunca** ligar o VCC do rádio nos pinos 2 ou 4 (5 V). Antena sempre conectada. Módulo de **915 MHz**, igual ao da coleira.

## Instalação (no Raspberry Pi)
1. Gravar o cartão com o Raspberry Pi Imager: *Raspberry Pi OS Lite (64-bit)*, hostname e usuário `boviguard`, Wi-Fi (país BR) e SSH.
2. No notebook, dentro de `firmware/v3.1/gateway_raspberry`:
   `scp -r raspberry boviguard@boviguard.local:~`
3. No Pi (`ssh boviguard@boviguard.local`):
   ```
   cd ~/raspberry
   sudo bash instalar.sh
   ```
   O instalador pergunta, nesta ordem:
   - **senha do broker local** (vocês criam: letras e números, mínimo 6, duas vezes);
   - **ponte para o EMQX?** `s` → Enter, Enter (endereço e usuário já preenchidos) → senha do EMQX (a do `segredos.h`);
   - **avisos no Telegram?** `s` → ver "Telegram" abaixo.
   Se ele pedir, `sudo reboot` (para ligar o SPI). Tudo liga sozinho depois.
4. **Trocar a cerca de exemplo pela real** (ver "Cerca virtual" abaixo).

## Cerca virtual (passo 7)
A cerca fica em `/etc/boviguard/cerca.conf`. Ela vem com um **quadrado de exemplo**; troquem pelos cantos do pasto:
```
sudo nano /etc/boviguard/cerca.conf
```
```
pontos =
    -9.1691000, -36.6809000
    -9.1691000, -36.6791000
    -9.1709000, -36.6791000
    -9.1709000, -36.6809000
exemplo = nao
```
- Cada canto numa linha, **começando com 4 espaços**, no formato `latitude, longitude`.
- Para pegar no **Google Maps**: botão direito no canto → clique nos números (copia).
- Os cantos têm que estar **na ordem, dando a volta** no pasto. Se os lados se cruzarem, o programa avisa o erro.
- Mínimo 3 cantos. Depois de salvar (Ctrl+O, Enter, Ctrl+X):
  ```
  sudo python3 /opt/boviguard/cerca_virtual.py --mostrar      # confere os cantos e a área
  sudo python3 /opt/boviguard/cerca_virtual.py --testar -9.17 -36.68   # testa um ponto
  sudo systemctl restart boviguard-cerca
  ```

Como os alertas funcionam (dá para mudar no `cerca.conf`):
| Ajuste | Padrão | O que faz |
|---|---|---|
| `margem_m` | 10 | Até 10 m **fora** da borda ainda conta como dentro (erro do GPS) |
| `leituras_para_alerta` | 2 | Só alerta depois de 2 leituras **seguidas** fora (~30 min) |
| `hdop_max` | 5 | Posição imprecisa (HDOP maior) não entra na conta |
| `minutos_sem_sinal` | 45 | Alerta se a coleira ficar 45 min sem mandar nada |
| `leituras_sem_gps` | 4 | Alerta se a coleira mandar "sem GPS" 4 vezes seguidas (1 h) |

Alertas que existem: **saiu da cerca**, **voltou para a cerca**, **sem comunicação**, **comunicação voltou**, **GPS sem sinal**. Cada alerta sai uma vez só (não repete a cada leitura), e o estado é guardado no broker: reiniciar o Pi não repete alerta.

## Telegram (passo 8)
1. No celular, no Telegram, abram o **@BotFather**, mandem `/newbot`, escolham um nome (ex.: `BoviGuard Alertas`) e um usuário terminado em `bot` (ex.: `boviguard_eteXX_bot`).
2. O BotFather responde um **TOKEN** (parece `123456789:ABCdef...`). **Não mandem o token em grupo nem em foto.**
3. Para receber num **grupo da equipe**: criem o grupo, adicionem o bot e mandem `/start` no grupo (o bot só enxerga comandos no grupo). Para receber só no seu celular: abram o bot e mandem `/start`.
4. No instalador, respondam `s` para o Telegram, colem o token e apertem Enter: ele acha o chat sozinho e manda uma **mensagem de teste**.

Para testar de novo depois: `sudo python3 /opt/boviguard/avisos.py --testar`
Sem internet, os avisos ficam numa fila e são enviados quando a internet voltar.

## Tópicos MQTT
| Tópico | Conteúdo |
|---|---|
| `boviguard/gado/<id>` | Posição da coleira (retain) |
| `boviguard/alerta/<id>` | Cada alerta: `tipo`, `mensagem`, `lat`, `lng`, `mapa` (link), `hora` |
| `boviguard/cerca/estado/<id>` | `dentro`/`fora` e comunicação de cada boi (retain) |
| `boviguard/cerca/poligono` | Cantos da cerca, margem e área — para o dashboard (retain) |
| `boviguard/cerca/status` | `online` / `offline` |
| `boviguard/gateway/GW01/status` | `online` / `sem_radio` / `offline` |
| `boviguard/gateway/GW01/nuvem` | `1` = EMQX conectado, `0` = sem nuvem |
| `boviguard/gateway/GW01/descartados` | Mensagens recusadas |
| `boviguard/gateway/GW01/estatisticas` | Contadores a cada 60 s |

Tudo isso também chega no **EMQX** pela ponte, pronto para o dashboard.

## Comandos úteis
| Para quê | Comando |
|---|---|
| Ver o receptor | `journalctl -u boviguard-receptor -f` |
| Ver a cerca e os alertas | `journalctl -u boviguard-cerca -f` |
| Ver tudo no broker | `mosquitto_sub -h localhost -u gateway01 -P 'SENHA' -t 'boviguard/#' -v` |
| Só os alertas | `mosquitto_sub -h localhost -u gateway01 -P 'SENHA' -t 'boviguard/alerta/#' -v` |
| Testar o rádio | `sudo systemctl stop boviguard-receptor; sudo python3 /opt/boviguard/testar_lora.py ouvir` |
| Trocar senha / ligar EMQX ou Telegram | rodar de novo `sudo bash instalar.sh` |

## Se der problema
| O que aparece | O que fazer |
|---|---|
| `/dev/spidev0.0 não existe` | `sudo raspi-config nonint do_spi 0` e `sudo reboot` |
| `versão lida 0x00` | Sem energia ou MISO solto: pinos 1, 6 e 21 |
| `versão lida 0xFF` | Conferir MISO (21), NSS (24) e SCK (23) |
| `A cerca ... está errada` no log da cerca | O log diz o motivo (lados cruzados, ponto mal escrito...). Corrigir o `cerca.conf` |
| Telegram não chega | `sudo python3 /opt/boviguard/avisos.py --testar` mostra o erro (token, chat ou internet) |
| `nuvem` = `0` | Sem internet ou senha do EMQX errada: `journalctl -u mosquitto -n 30` |

## Senhas
`/etc/boviguard/receptor.conf`, `/etc/boviguard/cerca.conf` (token do Telegram) e `/etc/mosquitto/conf.d/boviguard-emqx.conf` ficam **só no Raspberry Pi** e nunca vão para o GitHub.
