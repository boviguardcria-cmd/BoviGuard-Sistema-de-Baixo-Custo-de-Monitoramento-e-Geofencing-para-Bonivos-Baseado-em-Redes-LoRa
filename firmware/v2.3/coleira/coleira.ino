// =====================================================================
// BOVIGUARD - Firmware da COLEIRA - VERSAO 2.2
// (ESP32-WROOM-32D + GPS NEO-6M + LoRa SX1276 + Deep Sleep)
//
// Base oficial: "codigo_coleira_definitivo" enviado pelo professor
// (pinagem nova). Revisao da celula de programacao: Lucas Franca,
// Lara e Danielly. As mudancas estao marcadas com [V2] e listadas no
// final do arquivo. A versao anterior esta guardada em firmware/v1.0.
//
// Ciclo: acorda -> inicia GPS e LoRa -> busca GPS -> transmite -> dorme.
//
// Bibliotecas (Arduino IDE -> Gerenciar Bibliotecas):
//   - LoRa        (Sandeep Mistry)
//   - TinyGPSPlus (Mikal Hart)
// Placa: ESP32 Dev Module | Monitor Serial: 115200
// =====================================================================

#include <SPI.h>
#include <LoRa.h>
#include <TinyGPS++.h>  // [V2.2] nome que existe em TODAS as versoes da TinyGPSPlus
#include <HardwareSerial.h>

// ==========================================
// 1. MAPEAMENTO DE PINOS (pinagem definitiva)
// ==========================================
// Radio LoRa SX1276 (SPI)
#define LORA_SCK   18  // [V2] escrito no codigo (antes ficava implicito)
#define LORA_MISO  19  // [V2] escrito no codigo
#define LORA_MOSI  23  // [V2] escrito no codigo
#define LORA_SS    5   // NSS / CS
#define LORA_RST   14
#define LORA_DIO0  4   // Era 2, agora e 4 (seguro para o boot)

// GPS NEO-6M (HardwareSerial 2)
#define GPS_RX   16    // liga no TX do GPS
#define GPS_TX   17    // liga no RX do GPS
#define GPS_BAUD 9600  // velocidade padrao do NEO-6M

// Frequencia do radio: 915 MHz. O gateway precisa usar a MESMA.
#define LORA_BAND 915E6

// Identificacao da coleira: cada coleira gravada deve ter um ID diferente.
// Use so letras, numeros, '-' ou '_' (o gateway recusa outros caracteres).
const String ID_COLEIRA = "BOVI-001";

// ==========================================
// 2. CONFIGURACOES DE TEMPO E ENERGIA
// ==========================================
#define uS_TO_S_FACTOR   1000000ULL  // microssegundos -> segundos
#define TEMPO_DEEP_SLEEP 900         // 900 s = 15 minutos dormindo
#define GPS_TIMEOUT_MS   120000      // 2 minutos de limite para achar satelite

// [V2] Qualidade minima da localizacao (mesma regra da V1.0)
// A primeira posicao que o GPS entrega costuma ser a menos precisa.
// Depois do primeiro fix, a coleira espera ate GPS_REFINO_MS por uma
// leitura melhor. Se nao melhorar, envia a que tiver.
#define GPS_MIN_SATELITES  5
#define GPS_HDOP_MAX_X100  250       // HDOP maximo 2,50 (x100)
#define GPS_REFINO_MS      20000     // ate 20 s apos o primeiro fix

TinyGPSPlus gps;
HardwareSerial gpsSerial(2);

// [V2] Guarda se o radio iniciou, para so mandar dormir um radio que existe.
bool loraIniciado = false;

// [V2] Declaracoes das funcoes antes do uso (o codigo chamava
// irParaDeepSleep() antes de ela existir; a Arduino IDE costuma resolver
// sozinha, mas no VS Code e em outros compiladores da erro).
void irParaDeepSleep();
bool localizacaoConfiavel();
bool transmitirLoRa(const String& payload);

void setup() {
  // Monitor Serial para depuracao via cabo USB
  Serial.begin(115200);
  Serial.println("\n--- BoviGuard: Coleira Acordou ---");

  // 1. Inicializa o GPS
  gpsSerial.begin(GPS_BAUD, SERIAL_8N1, GPS_RX, GPS_TX);
  Serial.println("Buscando sinal de satelite...");

  // 2. Inicializa o LoRa
  // [V2] SPI iniciado com os pinos da pinagem definitiva. Sao os pinos
  // padrao do ESP32 (VSPI), mas escrever deixa claro e evita surpresa.
  SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_SS);
  LoRa.setPins(LORA_SS, LORA_RST, LORA_DIO0);
  if (!LoRa.begin(LORA_BAND)) {
    Serial.println("ERRO: Modulo LoRa nao encontrado!");
    irParaDeepSleep();  // se falhar, dorme para nao drenar a bateria
  }
  loraIniciado = true;

  // [V2.1] Potencia de transmissao reduzida para 14 dBm (pedido do professor).
  // O regulador HT7333-A fornece no maximo 250 mA. Em 20 dBm o LoRa puxa
  // cerca de 120 mA e a coleira inteira chegava perto desse limite ao
  // transmitir. Em 14 dBm o LoRa puxa cerca de 60 mA (total ~185 mA).
  // Custo: alcance cai para cerca da metade do que seria em 20 dBm.
  // Com o regulador HT7833 (500 mA), da para voltar para 20.
  LoRa.setTxPower(14);

  // [V2] Verificacao de integridade (CRC): o gateway descarta pacote
  // que chegou corrompido. O gateway tambem liga o CRC.
  LoRa.enableCrc();

  // 3. Busca do GPS (maximo de 2 minutos)
  unsigned long tempoInicio = millis();
  bool primeiroFix = false;
  unsigned long tempoPrimeiroFix = 0;

  while (millis() - tempoInicio < GPS_TIMEOUT_MS) {
    // Alimenta a TinyGPSPlus com os dados que chegam do modulo
    while (gpsSerial.available() > 0) {
      gps.encode(gpsSerial.read());
    }

    if (gps.location.isValid()) {
      // [V2] Antes saia no primeiro fix. Agora:
      // 1) se a qualidade ja e boa, sai na hora;
      if (localizacaoConfiavel()) {
        break;
      }
      // 2) senao, espera no maximo GPS_REFINO_MS por uma melhor.
      if (!primeiroFix) {
        primeiroFix = true;
        tempoPrimeiroFix = millis();
        Serial.println("Primeiro fix recebido. Aguardando melhorar a precisao...");
      } else if (millis() - tempoPrimeiroFix >= GPS_REFINO_MS) {
        break;
      }
    }
  }

  // 4. Monta o pacote de dados (MESMO formato do codigo do professor;
  //    [V2] satelites e HDOP vao no final, o gateway le os dois)
  String payload;
  if (gps.location.isValid()) {
    payload = ID_COLEIRA
            + ",LAT:"  + String(gps.location.lat(), 6)
            + ",LNG:"  + String(gps.location.lng(), 6)
            + ",SAT:"  + String(gps.satellites.isValid() ? gps.satellites.value() : 0)
            + ",HDOP:" + String(gps.hdop.isValid() ? gps.hdop.value() / 100.0 : 99.99, 2);
    Serial.println(localizacaoConfiavel() ? "Sinal FIXADO! Pacote: " + payload
                                          : "Sinal fraco, enviando mesmo assim: " + payload);
  } else {
    // Dias muito nublados ou debaixo de arvores densas
    payload = ID_COLEIRA + ",ERRO:SEM_SINAL_GPS";
    Serial.println("Timeout: GPS nao fixou sinal. Enviando pacote de alerta.");
  }

  // 5. Transmite via LoRa
  Serial.println("Transmitindo pacote via LoRa...");
  if (transmitirLoRa(payload)) {
    Serial.println("Pacote transmitido.");
  } else {
    Serial.println("Falha ao transmitir o pacote LoRa.");
  }

  // Aguarda 1 segundo antes de dormir (mantido do codigo do professor)
  delay(1000);

  // 6. Vai dormir
  irParaDeepSleep();
}

void loop() {
  // Fica vazia: o ESP32 nunca chega aqui por causa do Deep Sleep.
}

// =====================================================================
// [V2] Diz se a localizacao atual tem qualidade suficiente
// =====================================================================
bool localizacaoConfiavel() {
  return gps.location.isValid()
      && gps.satellites.isValid() && gps.satellites.value() >= GPS_MIN_SATELITES
      && gps.hdop.isValid()       && gps.hdop.value() <= GPS_HDOP_MAX_X100;
}

// =====================================================================
// [V2] Envia o pacote e informa se a transmissao foi concluida.
// "true" quer dizer que o radio terminou de transmitir. LoRa ponto a
// ponto nao confirma se o gateway recebeu.
// =====================================================================
bool transmitirLoRa(const String& payload) {
  if (!LoRa.beginPacket()) {
    return false;  // radio ocupado
  }
  LoRa.print(payload);
  return LoRa.endPacket() == 1;  // espera a transmissao terminar
}

// =====================================================================
// Desliga o radio e coloca o ESP32 em Deep Sleep
// =====================================================================
void irParaDeepSleep() {
  // [V2] So manda dormir um radio que iniciou de verdade.
  if (loraIniciado) {
    Serial.println("Colocando LoRa em modo Sleep...");
    LoRa.sleep();  // desliga o radio para poupar bateria
  }

  Serial.print("Entrando em Deep Sleep por ");
  Serial.print(TEMPO_DEEP_SLEEP / 60);
  Serial.println(" minutos. Zzz...");
  Serial.flush();  // garante que a ultima mensagem saia no monitor

  esp_sleep_enable_timer_wakeup(TEMPO_DEEP_SLEEP * uS_TO_S_FACTOR);
  esp_deep_sleep_start();
}

// =====================================================================
// MUDANCAS [V2] EM RELACAO AO CODIGO DO PROFESSOR
//  1. Pinos SCK (18), MISO (19) e MOSI (23) escritos no codigo e SPI
//     iniciado com eles (SPI.begin). Valores iguais a pinagem definitiva.
//  2. Filtro de qualidade do GPS (5 satelites, HDOP ate 2,5, ate 20 s
//     de refino). Antes enviava a primeira posicao, a menos precisa.
//  3. Satelites e HDOP no fim do pacote: ",SAT:n,HDOP:x.xx".
//  4. CRC ligado no radio (o gateway tambem liga).
//  5. Confere se o pacote foi transmitido (beginPacket/endPacket).
//  6. LoRa.sleep() so se o radio iniciou.
//  7. Declaracao das funcoes antes do uso.
//
// MANTIDO DO PROFESSOR: pinagem, ID "BOVI-001", 915 MHz, 15 min de sono,
// 2 min de busca, formato do pacote
// ("ID,LAT:..,LNG:.." e "ID,ERRO:SEM_SINAL_GPS") e o delay de 1 s.
//
// MUDANCA [V2.1]: potencia do radio de 20 para 14 dBm (pedido do
// professor, por causa do limite de 250 mA do regulador HT7333-A).
//
// MUDANCA [V2.2]: #include <TinyGPS++.h> no lugar de <TinyGPSPlus.h>.
// O <TinyGPSPlus.h> so existe a partir da versao 1.0.3 da biblioteca;
// o <TinyGPS++.h> existe em todas (e o mesmo usado no teste do GPS).
//
// DEPENDE DO HARDWARE (nao alterado): o GPS continua ligado durante o
// sono do ESP32. Ver o relatorio de revisao (consumo de bateria).
// =====================================================================
