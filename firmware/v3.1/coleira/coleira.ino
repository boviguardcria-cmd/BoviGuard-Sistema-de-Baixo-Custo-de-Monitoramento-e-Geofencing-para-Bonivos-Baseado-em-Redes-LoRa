// =====================================================================
// BOVIGUARD - Firmware da COLEIRA - VERSAO 3.1 (com TDMA)
// (ESP32-WROOM-32D + GPS NEO-6M + LoRa SX1276 + Deep Sleep)
//
// Base oficial: "codigo_coleira_definitivo" enviado pelo professor
// (pinagem nova). Revisao da celula de programacao: Lucas Franca,
// Lara e Danielly. Mudancas marcadas com [V2], [V2.1], [V2.2] e [V3.1]
// e listadas no final do arquivo. Versoes anteriores: firmware/v1.0 a v3.0.
//
// Ciclo: acorda -> inicia GPS e LoRa -> busca GPS -> espera a SUA janela
//        de transmissao (TDMA) -> transmite -> dorme ate a proxima janela.
// Ao ligar ou apertar EN, transmite logo (para testar sem esperar).
//
// Arquivos deste sketch: coleira.ino e tdma.h (aparece como outra aba).
// Bibliotecas (Arduino IDE -> Gerenciar Bibliotecas):
//   - LoRa        (Sandeep Mistry)
//   - TinyGPSPlus (Mikal Hart)
// Placa: ESP32 Dev Module | Monitor Serial: 115200
// =====================================================================

#include <SPI.h>
#include <LoRa.h>
#include <TinyGPS++.h>  // [V2.2] nome que existe em TODAS as versoes da TinyGPSPlus
#include <HardwareSerial.h>
#include <esp_sleep.h>
#include "tdma.h"       // [V3.1] contas do TDMA (janela de cada coleira)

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

// ==========================================
// [V3.1] NUMERO DA COLEIRA: o UNICO valor que muda de uma coleira para outra
// ==========================================
// Coleira 1 -> ID "BOVI-001" e janela 1; coleira 2 -> "BOVI-002" e janela 2...
// Cada coleira gravada PRECISA ter um numero diferente (1 a 90).
#define NUMERO_COLEIRA 1

#if NUMERO_COLEIRA < 1 || NUMERO_COLEIRA > TDMA_MAX_COLEIRAS
#error "NUMERO_COLEIRA precisa ser de 1 a 90"
#endif

// ==========================================
// 2. CONFIGURACOES DE TEMPO E ENERGIA
// ==========================================
#define uS_TO_S_FACTOR   1000000ULL  // microssegundos -> segundos
#define TEMPO_DEEP_SLEEP 900         // 900 s = 15 minutos (usado se o GPS nao der a hora)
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

char idColeira[12];          // [V3.1] montado a partir do NUMERO_COLEIRA
bool loraIniciado = false;   // [V2] so manda dormir um radio que existe

// [V3.1] Hora do GPS: msDoDia no instante refMillis
bool temHora = false;
uint32_t horaRefMsDoDia = 0;
uint32_t horaRefMillis = 0;

// [V3.1] Guardados na memoria RTC: sobrevivem ao deep sleep (zeram ao ligar/EN).
// Servem para medir o erro do relogio interno e corrigir o proximo sono.
RTC_DATA_ATTR float    fatorRelogio = 1.0f;
RTC_DATA_ATTR uint32_t sonoProgramadoS = 0;
RTC_DATA_ATTR uint32_t msDoDiaAoDormir = 0;
RTC_DATA_ATTR bool     dormiuComHora = false;
RTC_DATA_ATTR bool     relogioCalibrado = false;

// [V2] Declaracoes das funcoes antes do uso
void irParaDeepSleep(uint32_t segundos);
bool localizacaoConfiavel();
bool transmitirLoRa(const String& payload);
void lerGps();
bool atualizarHoraGps();
uint32_t msDoDiaAgora();
void esperarJanela(uint32_t esperaMs);
void imprimirHora(uint32_t msDoDia);

void setup() {
  // [V3.1] Acordou do sono (timer) ou foi ligada / apertaram EN?
  bool primeiroBoot = (esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_TIMER);

  Serial.begin(115200);
  snprintf(idColeira, sizeof(idColeira), "BOVI-%03d", NUMERO_COLEIRA);
  Serial.println("\n--- BoviGuard: Coleira Acordou ---");
  Serial.print("Coleira ");
  Serial.print(idColeira);
  Serial.print(" | janela TDMA: ");
  Serial.print(tdmaAlvoNoCicloMs(NUMERO_COLEIRA) / 1000);
  Serial.println(" s depois de :00, :15, :30 e :45 (hora do GPS)");
  if (primeiroBoot) {
    Serial.println("Ligada agora (ou EN): vai transmitir assim que tiver o GPS.");
  }

  // 1. Inicializa o GPS
  gpsSerial.begin(GPS_BAUD, SERIAL_8N1, GPS_RX, GPS_TX);
  Serial.println("Buscando sinal de satelite...");

  // 2. Inicializa o LoRa
  SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_SS);
  LoRa.setPins(LORA_SS, LORA_RST, LORA_DIO0);
  if (!LoRa.begin(LORA_BAND)) {
    Serial.println("ERRO: Modulo LoRa nao encontrado!");
    irParaDeepSleep(TEMPO_DEEP_SLEEP);  // se falhar, dorme para nao drenar a bateria
  }
  loraIniciado = true;

  // [V2.1] Potencia de transmissao 14 dBm (limite de 250 mA do HT7333-A).
  LoRa.setTxPower(14);
  // [V2] CRC: o gateway descarta pacote que chegou corrompido.
  LoRa.enableCrc();
  LoRa.sleep();  // [V3.1] radio dormindo enquanto busca o GPS (liga ao transmitir)

  // 3. Busca do GPS (maximo de 2 minutos)
  unsigned long tempoInicio = millis();
  bool primeiroFix = false;
  unsigned long tempoPrimeiroFix = 0;

  while (millis() - tempoInicio < GPS_TIMEOUT_MS) {
    lerGps();
    if (gps.location.isValid()) {
      // [V2] 1) se a qualidade ja e boa, sai na hora;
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

  // 4. [V3.1] TDMA: pega a hora do GPS e espera a janela desta coleira
  temHora = atualizarHoraGps();
  if (primeiroBoot) {
    fatorRelogio = 1.0f;     // ligou agora: comeca sem correcao
    dormiuComHora = false;
    relogioCalibrado = false;
  }
  if (temHora) {
    Serial.print("Hora do GPS (UTC): ");
    imprimirHora(msDoDiaAgora());
    if (dormiuComHora) {
      // Hora do GPS no momento em que acordou = hora agora - tempo acordado
      uint32_t msAcordou = (horaRefMsDoDia + TDMA_DIA_MS - (horaRefMillis % TDMA_DIA_MS)) % TDMA_DIA_MS;
      fatorRelogio = tdmaAtualizarFator(fatorRelogio, sonoProgramadoS, msDoDiaAoDormir,
                                        msAcordou, relogioCalibrado);
      if (tdmaMedidaValida(sonoProgramadoS, msDoDiaAoDormir, msAcordou)) {
        relogioCalibrado = true;
      }
      Serial.print("Correcao do relogio interno: ");
      Serial.println(fatorRelogio, 4);
    }
  } else {
    Serial.println("GPS sem hora: transmite agora e mantem o ritmo de 15 min.");
  }
  uint32_t esperaMs = tdmaEsperaAntesDeTransmitirMs(primeiroBoot, temHora,
                                                    msDoDiaAgora(), NUMERO_COLEIRA);
  if (esperaMs > 0) {
    Serial.print("TDMA: esperando a janela desta coleira (");
    Serial.print(esperaMs / 1000);
    Serial.println(" s)...");
    esperarJanela(esperaMs);
  }

  // 5. Monta o pacote de dados (MESMO formato do codigo do professor;
  //    [V2] satelites e HDOP vao no final, o gateway le os dois)
  String payload;
  if (gps.location.isValid()) {
    payload = String(idColeira)
            + ",LAT:"  + String(gps.location.lat(), 6)
            + ",LNG:"  + String(gps.location.lng(), 6)
            + ",SAT:"  + String(gps.satellites.isValid() ? gps.satellites.value() : 0)
            + ",HDOP:" + String(gps.hdop.isValid() ? gps.hdop.value() / 100.0 : 99.99, 2);
    Serial.println(localizacaoConfiavel() ? "Sinal FIXADO! Pacote: " + payload
                                          : "Sinal fraco, enviando mesmo assim: " + payload);
  } else {
    // Dias muito nublados ou debaixo de arvores densas
    payload = String(idColeira) + ",ERRO:SEM_SINAL_GPS";
    Serial.println("Timeout: GPS nao fixou sinal. Enviando pacote de alerta.");
  }

  // 6. Transmite via LoRa
  Serial.println("Transmitindo pacote via LoRa...");
  if (transmitirLoRa(payload)) {
    Serial.println("Pacote transmitido.");
  } else {
    Serial.println("Falha ao transmitir o pacote LoRa.");
  }

  // Aguarda 1 segundo antes de dormir (mantido do codigo do professor)
  delay(1000);

  // 7. [V3.1] Dorme ate pouco antes da proxima janela desta coleira,
  //    corrigindo o erro medido do relogio interno
  uint32_t desejadoS = tdmaDormirS(temHora, msDoDiaAgora(), NUMERO_COLEIRA, millis(),
                                   relogioCalibrado);
  uint32_t programadoS = temHora ? tdmaProgramarSonoS(desejadoS, fatorRelogio) : desejadoS;
  sonoProgramadoS = programadoS;
  msDoDiaAoDormir = msDoDiaAgora();
  dormiuComHora = temHora;
  irParaDeepSleep(programadoS);
}

void loop() {
  // Fica vazia: o ESP32 nunca chega aqui por causa do Deep Sleep.
}

// =====================================================================
// Alimenta a TinyGPSPlus com os dados que chegam do modulo
// =====================================================================
void lerGps() {
  while (gpsSerial.available() > 0) {
    gps.encode(gpsSerial.read());
  }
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
// [V3.1] Le a hora UTC do GPS. So confia na hora quando o GPS tem posicao
// (antes disso o modulo pode mandar uma hora errada do relogio interno).
// =====================================================================
bool atualizarHoraGps() {
  lerGps();
  if (!gps.location.isValid() || !gps.time.isValid() || !gps.date.isValid()) return false;
  if (gps.date.year() < 2025 || gps.time.age() > 1500) return false;
  horaRefMsDoDia = ((uint32_t)gps.time.hour() * 3600UL
                  + (uint32_t)gps.time.minute() * 60UL
                  + (uint32_t)gps.time.second()) * 1000UL
                  + (uint32_t)gps.time.centisecond() * 10UL;
  horaRefMillis = millis() - gps.time.age();  // hora valia "age" ms atras
  return true;
}

// Hora do GPS agora (ms desde 00:00 UTC), contando o tempo desde a leitura
uint32_t msDoDiaAgora() {
  if (!temHora) return 0;
  return (horaRefMsDoDia + (millis() - horaRefMillis)) % TDMA_DIA_MS;
}

void imprimirHora(uint32_t msDoDia) {
  char texto[16];
  uint32_t s = msDoDia / 1000UL;
  snprintf(texto, sizeof(texto), "%02lu:%02lu:%02lu",
           (unsigned long)(s / 3600UL), (unsigned long)((s / 60UL) % 60UL),
           (unsigned long)(s % 60UL));
  Serial.println(texto);
}

// =====================================================================
// [V3.1] Espera a janela desta coleira gastando pouco:
//  1. light sleep (menos de 1 mA) em 90% da espera, menos 3 s;
//  2. acorda, acerta a hora de novo pelo GPS (o relogio interno erra
//     alguns % dormindo) e espera o resto acordado, lendo o GPS.
// =====================================================================
void esperarJanela(uint32_t esperaMs) {
  uint32_t dormirMs = tdmaLightSleepMs(esperaMs);
  if (dormirMs > 0) {
    Serial.flush();
    esp_sleep_enable_timer_wakeup((uint64_t)dormirMs * 1000ULL);
    esp_light_sleep_start();
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);

    // Joga fora o que ficou na porta serial de ANTES do light sleep: senao a
    // hora antiga seria lida agora como se fosse nova.
    while (gpsSerial.available() > 0) {
      gpsSerial.read();
    }
    gps.time.value();  // zera o aviso de "hora nova" da leitura anterior

    // Espera uma hora NOVA do GPS (o modulo manda uma por segundo)
    unsigned long inicio = millis();
    while (millis() - inicio < 2500) {
      lerGps();
      if (gps.time.isUpdated() && atualizarHoraGps()) {
        break;
      }
      delay(5);
    }
  }
  // Espera acordado ate o momento exato (relogio do cristal, preciso)
  uint32_t falta = tdmaFaltaMs(msDoDiaAgora(), NUMERO_COLEIRA);
  if (falta > (uint32_t)TDMA_ESPERA_MAX_S * 1000UL) {
    return;  // ja passou do momento: transmite agora
  }
  unsigned long inicio = millis();
  while (millis() - inicio < falta) {
    lerGps();  // mantem a posicao atualizada ate transmitir
    delay(2);
  }
}

// =====================================================================
// [V2] Envia o pacote e informa se a transmissao foi concluida.
// "true" quer dizer que o radio terminou de transmitir. LoRa ponto a
// ponto nao confirma se o gateway recebeu.
// =====================================================================
bool transmitirLoRa(const String& payload) {
  if (!LoRa.beginPacket()) {  // beginPacket acorda o radio (modo standby)
    return false;  // radio ocupado
  }
  LoRa.print(payload);
  return LoRa.endPacket() == 1;  // espera a transmissao terminar
}

// =====================================================================
// Desliga o radio e coloca o ESP32 em Deep Sleep
// =====================================================================
void irParaDeepSleep(uint32_t segundos) {
  // [V2] So manda dormir um radio que iniciou de verdade.
  if (loraIniciado) {
    Serial.println("Colocando LoRa em modo Sleep...");
    LoRa.sleep();  // desliga o radio para poupar bateria
  }

  Serial.print("Entrando em Deep Sleep por ");
  Serial.print(segundos);
  Serial.print(" s (");
  Serial.print(segundos / 60);
  Serial.println(" min). Zzz...");
  Serial.flush();  // garante que a ultima mensagem saia no monitor

  esp_sleep_enable_timer_wakeup((uint64_t)segundos * uS_TO_S_FACTOR);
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
// MANTIDO DO PROFESSOR: pinagem, ID "BOVI-001" (coleira 1), 915 MHz,
// 2 min de busca, formato do pacote ("ID,LAT:..,LNG:.." e
// "ID,ERRO:SEM_SINAL_GPS") e o delay de 1 s.
//
// MUDANCA [V2.1]: potencia do radio de 20 para 14 dBm (pedido do
// professor, por causa do limite de 250 mA do regulador HT7333-A).
//
// MUDANCA [V2.2]: #include <TinyGPS++.h> no lugar de <TinyGPSPlus.h>.
//
// MUDANCAS [V3.1] (TDMA - passo 6 do plano):
//  1. NUMERO_COLEIRA define o ID (BOVI-001, BOVI-002...) e a janela.
//  2. Cada coleira transmite na sua janela de 10 s do ciclo de 15 min,
//     usando a hora do GPS (tdma.h). Duas coleiras nao transmitem juntas.
//  3. O sono passa a ser calculado para acordar 90 s antes da janela
//     (antes era sempre 900 s). Sem hora do GPS, continua 15 min.
//     A coleira mede o erro do proprio relogio pela hora do GPS e corrige
//     o proximo sono (memoria RTC). Enquanto o erro ainda nao foi medido
//     (primeiro ciclo), acorda 1/10 do sono mais cedo, por seguranca.
//  4. Ao ligar/EN transmite logo (teste); depois entra no horario.
//  5. Radio LoRa dorme enquanto busca o GPS e enquanto espera a janela;
//     a espera e em light sleep, com a hora acertada de novo pelo GPS
//     antes de transmitir.
//
// DEPENDE DO HARDWARE (nao alterado): o GPS continua ligado durante o
// sono do ESP32. Ver o relatorio de revisao (consumo de bateria).
// =====================================================================
