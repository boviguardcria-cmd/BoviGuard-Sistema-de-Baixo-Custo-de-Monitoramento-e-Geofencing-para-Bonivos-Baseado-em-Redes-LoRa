// =====================================================================
// BOVIGUARD - Teste do GPS (NEO-6M) no ESP32
// Extraido do firmware da coleira (firmware/boviguard/boviguard.ino).
// Por Lucas França; Lara e Danielly.
//
// Para que serve: treinar e conferir a ligacao do GPS ao ESP32 ANTES de
// montar a coleira completa. Nao usa LoRa nem Deep Sleep: fica lendo o
// GPS sem parar e mostra no Monitor Serial o que esta acontecendo.
//
// Ligacao (a mesma do manual e da coleira):
//   GPS VCC -> 3V3 do ESP32
//   GPS GND -> GND do ESP32
//   GPS TX  -> GPIO 16 (RX2) do ESP32
//   GPS RX  -> GPIO 17 (TX2) do ESP32
//
// Biblioteca: TinyGPSPlus (Mikal Hart)
// Placa: ESP32 Dev Module | Monitor Serial: 115200
// =====================================================================

#include <TinyGPS++.h>
#include <HardwareSerial.h>

// Pinos e velocidade do GPS (MESMOS VALORES da coleira)
#define RXD2      16
#define TXD2      17
#define GPS_BAUD  9600

// Qualidade minima (MESMOS VALORES da coleira)
const uint32_t MIN_SATELITES    = 5;    // minimo de satelites
const int32_t  HDOP_MAXIMO_X100 = 250;  // HDOP maximo 2,50 (x100)

// De quanto em quanto tempo mostrar o resumo no Monitor Serial
const unsigned long INTERVALO_RELATORIO = 2000;  // 2 segundos

// true = tambem mostra as frases brutas que o GPS envia ($GPRMC, $GPGGA...)
// Util para ver se chega alguma coisa. Deixe false para uma tela mais limpa.
const bool MOSTRAR_NMEA = false;

TinyGPSPlus gps;
HardwareSerial SerialGPS(2);

unsigned long ultimoRelatorio = 0;
unsigned long inicio = 0;
bool primeiroFixAvisado = false;

void imprimirRelatorio();
bool localizacaoConfiavel();
void imprimirDiagnostico();

void setup() {
  Serial.begin(115200);
  delay(300);
  SerialGPS.begin(GPS_BAUD, SERIAL_8N1, RXD2, TXD2);
  inicio = millis();

  Serial.println();
  Serial.println("=== BOVIGUARD - TESTE DO GPS ===");
  Serial.println("Ligacao: GPS TX -> GPIO 16 | GPS RX -> GPIO 17 | VCC -> 3V3 | GND -> GND");
  Serial.println("Dica: o primeiro sinal pode levar de 1 a 15 minutos. Teste perto da janela ou ao ar livre.");
  Serial.println();
}

void loop() {
  // Le tudo que o GPS mandou e entrega para a biblioteca TinyGPS++
  while (SerialGPS.available() > 0) {
    char c = SerialGPS.read();
    if (MOSTRAR_NMEA) {
      Serial.write(c);
    }
    gps.encode(c);
  }

  if (gps.location.isValid() && !primeiroFixAvisado) {
    primeiroFixAvisado = true;
    Serial.print(">>> PRIMEIRO FIX depois de ");
    Serial.print((millis() - inicio) / 1000);
    Serial.println(" segundos!");
  }

  if (millis() - ultimoRelatorio >= INTERVALO_RELATORIO) {
    ultimoRelatorio = millis();
    imprimirRelatorio();
  }
}

// =====================================================================
// Mostra um resumo do estado do GPS
// =====================================================================
void imprimirRelatorio() {
  Serial.println("----------------------------------------");
  Serial.print("Tempo: ");
  Serial.print((millis() - inicio) / 1000);
  Serial.print(" s | Caracteres recebidos: ");
  Serial.print(gps.charsProcessed());
  Serial.print(" | Frases OK: ");
  Serial.print(gps.passedChecksum());
  Serial.print(" | Frases com erro: ");
  Serial.println(gps.failedChecksum());

  Serial.print("Satelites: ");
  if (gps.satellites.isValid()) Serial.print(gps.satellites.value());
  else                          Serial.print("--");
  Serial.print(" | HDOP: ");
  if (gps.hdop.isValid()) Serial.println(gps.hdop.value() / 100.0, 2);
  else                    Serial.println("--");

  if (gps.location.isValid()) {
    Serial.print("Posicao: Lat ");
    Serial.print(gps.location.lat(), 6);
    Serial.print(", Lng ");
    Serial.print(gps.location.lng(), 6);
    Serial.println(localizacaoConfiavel() ? "  [CONFIAVEL]" : "  [fraca: aguardando melhorar]");
    Serial.print("Mapa: https://maps.google.com/?q=");
    Serial.print(gps.location.lat(), 6);
    Serial.print(",");
    Serial.println(gps.location.lng(), 6);
  } else {
    Serial.println("Posicao: ainda sem fix");
  }

  if (gps.date.isValid() && gps.time.isValid()) {
    char dataHora[32];
    snprintf(dataHora, sizeof(dataHora), "%02d/%02d/%04d %02d:%02d:%02d (UTC)",
             gps.date.day(), gps.date.month(), gps.date.year(),
             gps.time.hour(), gps.time.minute(), gps.time.second());
    Serial.print("Data/hora do GPS: ");
    Serial.println(dataHora);
  }

  imprimirDiagnostico();
}

// =====================================================================
// Explica, em portugues, o que provavelmente esta acontecendo
// =====================================================================
void imprimirDiagnostico() {
  unsigned long segundos = (millis() - inicio) / 1000;

  if (gps.charsProcessed() < 10) {
    if (segundos >= 5) {
      Serial.println("DIAGNOSTICO: nada chega do GPS. Confira:");
      Serial.println("  - VCC no 3V3 e GND no GND (o LED do GPS acende?)");
      Serial.println("  - TX do GPS no GPIO 16 e RX do GPS no GPIO 17 (tente inverter os dois)");
      Serial.println("  - fios bem encaixados na protoboard");
    }
    return;
  }

  if (gps.failedChecksum() > gps.passedChecksum()) {
    Serial.println("DIAGNOSTICO: chegam dados, mas com erro. A velocidade pode estar errada");
    Serial.println("  (este teste usa 9600; alguns modulos usam outra) ou ha mau contato no fio TX.");
    return;
  }

  if (!gps.location.isValid()) {
    Serial.println("DIAGNOSTICO: a LIGACAO ESTA CERTA. O GPS ainda esta procurando satelites.");
    Serial.println("  Leve para perto da janela ou ao ar livre e espere. Dentro de casa pode nao pegar.");
    return;
  }

  if (!localizacaoConfiavel()) {
    Serial.println("DIAGNOSTICO: ja tem posicao, mas ainda imprecisa. Espere mais um pouco.");
    return;
  }

  Serial.println("DIAGNOSTICO: tudo funcionando! Posicao confiavel.");
}

// =====================================================================
// Mesma regra de qualidade usada na coleira
// =====================================================================
bool localizacaoConfiavel() {
  return gps.location.isValid()
      && gps.satellites.isValid() && gps.satellites.value() >= MIN_SATELITES
      && gps.hdop.isValid()       && gps.hdop.value() <= HDOP_MAXIMO_X100;
}
