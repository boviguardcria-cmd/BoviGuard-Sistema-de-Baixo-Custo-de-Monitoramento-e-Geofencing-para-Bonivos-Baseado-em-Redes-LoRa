// =====================================================================
// BOVIGUARD - GATEWAY COM RASPBERRY PI 4 - VERSAO 2.0
// Parte 1 de 2: ESP32 + LoRa SX1276 (este arquivo)
// Parte 2 de 2: Raspberry Pi 4 (pasta "raspberry": ponte + broker)
// Por Lucas Franca; Lara e Danielly.
//
// Como funciona:
//   coleira --LoRa--> ESP32 --cabo USB--> Raspberry Pi 4 --> broker MQTT
//                                         (ponte_lora_mqtt.py) (Mosquitto)
//
// O ESP32 so recebe pelo radio, confere a mensagem e manda uma linha
// pelo cabo USB. Nao usa Wi-Fi nem senha: quem fala com o broker e o
// Raspberry Pi. O cabo USB tambem alimenta o ESP32.
//
// Formato das linhas enviadas ao Raspberry Pi (115200 baud):
//   BG <topico> <json>      -> dado para publicar no broker
//   # <texto>               -> so informacao (a ponte ignora)
//
// Bibliotecas: LoRa (Sandeep Mistry). Placa: ESP32 Dev Module.
// =====================================================================

#include <SPI.h>
#include <LoRa.h>
#include "mensagem_coleira.h"

// ---------------------------------------------------------------------
// Pinos do LoRa SX1276: MESMA ligacao da coleira (pinagem definitiva).
// Se o gateway for montado de outro jeito, mude SO estes numeros.
// ---------------------------------------------------------------------
#define LORA_SCK   18
#define LORA_MISO  19
#define LORA_MOSI  23
#define LORA_SS    5
#define LORA_RST   14
#define LORA_DIO0  4

// Frequencia: a MESMA da coleira (915 MHz, LoRa ponto a ponto).
#define LORA_BAND  915E6

// Identificacao deste gateway (aparece nos topicos e no JSON)
const char* ID_GATEWAY = "GW01";

const unsigned long INTERVALO_LORA_MS     = 5000;   // nova tentativa de iniciar o LoRa
const int           MAX_TENTATIVAS_LORA   = 12;     // ~1 minuto; depois reinicia
const unsigned long INTERVALO_SINAL_VIDA  = 60000;  // "estou vivo" a cada 1 minuto

bool loraOk = false;
int tentativasLoRa = 0;
unsigned long ultimaTentativaLoRa = 0;
unsigned long ultimoSinalVida = 0;

bool iniciarLoRa();
void tentarIniciarLoRa();
void verificarPacoteLoRa();
void enviarAoRaspberry(const char* topico, const char* json);

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("# --- BOVIGUARD GATEWAY (ESP32 do Raspberry Pi) INICIANDO ---");
  ultimaTentativaLoRa = millis() - INTERVALO_LORA_MS;
  tentarIniciarLoRa();
}

void loop() {
  if (loraOk) {
    verificarPacoteLoRa();
  } else {
    tentarIniciarLoRa();
  }

  // Sinal de vida: a ponte usa para saber que o ESP32 esta ligado.
  if (millis() - ultimoSinalVida >= INTERVALO_SINAL_VIDA) {
    ultimoSinalVida = millis();
    char topico[64];
    char json[96];
    snprintf(topico, sizeof(topico), "boviguard/gateway/%s/esp32", ID_GATEWAY);
    snprintf(json, sizeof(json), "{\"lora\":%s,\"uptime_s\":%lu}",
             loraOk ? "true" : "false", millis() / 1000);
    enviarAoRaspberry(topico, json);
  }
}

// =====================================================================
// LoRa
// =====================================================================
bool iniciarLoRa() {
  SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_SS);
  LoRa.setPins(LORA_SS, LORA_RST, LORA_DIO0);
  if (!LoRa.begin(LORA_BAND)) {
    return false;
  }
  LoRa.enableCrc();  // igual a coleira: pacote corrompido e descartado
  return true;
}

void tentarIniciarLoRa() {
  if (millis() - ultimaTentativaLoRa < INTERVALO_LORA_MS) {
    return;
  }
  ultimaTentativaLoRa = millis();

  if (iniciarLoRa()) {
    loraOk = true;
    tentativasLoRa = 0;
    Serial.println("# LoRa iniciado. Escutando as coleiras em 915 MHz.");
    return;
  }

  tentativasLoRa++;
  Serial.print("# Falha ao iniciar o LoRa (tentativa ");
  Serial.print(tentativasLoRa);
  Serial.print(" de ");
  Serial.print(MAX_TENTATIVAS_LORA);
  Serial.println("). Confira fios, 3,3 V e pinos.");
  if (tentativasLoRa >= MAX_TENTATIVAS_LORA) {
    Serial.println("# LoRa nao respondeu. Reiniciando o ESP32...");
    Serial.flush();
    ESP.restart();
  }
}

void verificarPacoteLoRa() {
  int tamanho = LoRa.parsePacket();
  if (tamanho <= 0) {
    return;
  }

  // Le o pacote com limite de tamanho; caractere estranho vira '?'
  char bruto[256];
  int n = 0;
  while (LoRa.available()) {
    int c = LoRa.read();
    if (c < 0) break;
    if (n < (int)sizeof(bruto) - 1) {
      bruto[n++] = (c >= 32 && c <= 126) ? (char)c : '?';
    }
  }
  bruto[n] = '\0';

  int   rssi = LoRa.packetRssi();
  float snr  = LoRa.packetSnr();

  Serial.print("# Pacote LoRa (RSSI ");
  Serial.print(rssi);
  Serial.print(" dBm, SNR ");
  Serial.print(snr, 1);
  Serial.print(" dB): ");
  Serial.println(bruto);

  Leitura L;
  const char* motivo = "";
  char topico[72];
  char json[400];
  unsigned long uptime = millis() / 1000;

  if (!interpretarMensagem(bruto, L, motivo)) {
    char escapado[240];  // limitado para caber no JSON
    escaparJson(bruto, escapado, sizeof(escapado));
    snprintf(json, sizeof(json),
             "{\"motivo\":\"%s\",\"bruto\":\"%s\",\"rssi\":%d,\"snr\":%.1f,\"gateway\":\"%s\",\"uptime_s\":%lu}",
             motivo, escapado, rssi, snr, ID_GATEWAY, uptime);
    snprintf(topico, sizeof(topico), "boviguard/gateway/%s/descartados", ID_GATEWAY);
    enviarAoRaspberry(topico, json);
    return;
  }

  int p = snprintf(json, sizeof(json), "{\"id\":\"%s\",\"status\":\"%s\"",
                   L.id, L.semGps ? "sem_gps" : "ok");
  if (!L.semGps) {
    p += snprintf(json + p, sizeof(json) - p, ",\"lat\":%.6f,\"lng\":%.6f", L.lat, L.lng);
  }
  if (L.temSat) {
    p += snprintf(json + p, sizeof(json) - p, ",\"sat\":%ld", L.sat);
  }
  if (L.temHdop) {
    p += snprintf(json + p, sizeof(json) - p, ",\"hdop\":%.2f", L.hdop);
  }
  snprintf(json + p, sizeof(json) - p,
           ",\"rssi\":%d,\"snr\":%.1f,\"gateway\":\"%s\",\"uptime_s\":%lu}",
           rssi, snr, ID_GATEWAY, uptime);

  snprintf(topico, sizeof(topico), "boviguard/gado/%s", L.id);
  enviarAoRaspberry(topico, json);
}

// Uma linha por mensagem: "BG <topico> <json>"
void enviarAoRaspberry(const char* topico, const char* json) {
  Serial.print("BG ");
  Serial.print(topico);
  Serial.print(' ');
  Serial.println(json);
}
