// =====================================================================
// BOVIGUARD - Firmware da coleira (ESP32 + GPS + LoRa + Deep Sleep)
// Base: codigo-fonte fornecido pelo professor.
// Revisao da celula de programacao: ver lista de alteracoes no final.
//
// Ciclo: acorda -> inicia LoRa -> busca GPS -> transmite -> dorme.
// =====================================================================

#include <SPI.h>
#include <LoRa.h>
#include <TinyGPS++.h>
#include <HardwareSerial.h>

// ---------------------------------------------------------------------
// Pinos do radio LoRa (MESMOS VALORES do codigo-base).
// [ALTERADO] So os nomes mudaram (prefixo LORA_): SCK, MISO, MOSI e SS
// ja existem dentro do nucleo do ESP32 e redefini-los e fragil.
// ---------------------------------------------------------------------
#define LORA_SCK   5
#define LORA_MISO  19
#define LORA_MOSI  27
#define LORA_SS    18
#define LORA_RST   14
#define LORA_DIO0  26

// Frequencia do radio (MESMO VALOR do codigo-base: 915 MHz).
// Observacao: este codigo usa LoRa ponto a ponto (biblioteca LoRa.h),
// nao LoRaWAN. O receptor precisa usar a mesma frequencia.
#define LORA_BAND  915E6

// Pinos do GPS (MESMOS VALORES do codigo-base)
#define RXD2  16
#define TXD2  17

// ---------------------------------------------------------------------
// Identificacao da coleira
// [NOVO] Antes o texto "Bovino1" ficava fixo dentro da mensagem.
// Cada coleira gravada deve ter um ID diferente aqui.
// ---------------------------------------------------------------------
const char* ID_BOVINO = "Bovino1";

// ---------------------------------------------------------------------
// Configuracao do tempo de sono (MESMOS VALORES do codigo-base)
// ---------------------------------------------------------------------
#define uS_TO_S_FACTOR 1000000ULL  // microsegundos -> segundos
#define TIME_TO_SLEEP  900         // 900 s = 15 minutos dormindo

// Tempo maximo acordado procurando satelite (2 minutos).
// Impede que a bateria zere se a vaca entrar num galpao sem sinal GPS.
const unsigned long tempoMaximoBusca = 120000;

// ---------------------------------------------------------------------
// [NOVO] Qualidade minima da localizacao
// A primeira localizacao valida costuma ser a menos precisa. Depois do
// primeiro fix, esperamos ate "tempoMaximoRefino" por uma leitura melhor.
// Se nao melhorar nesse prazo, enviamos a que tivermos.
// Valores iniciais: ajustar nos testes de campo.
// ---------------------------------------------------------------------
const uint32_t MIN_SATELITES          = 5;      // minimo de satelites
const uint32_t HDOP_MAXIMO_X100       = 250;    // HDOP maximo 2,50 (x100)
const unsigned long tempoMaximoRefino = 20000;  // 20 s apos o 1o fix

TinyGPSPlus gps;
HardwareSerial SerialGPS(2);

// [NOVO] Guarda se o radio iniciou, para so mandar dormir um radio que existe.
bool loraIniciado = false;

// [NOVO] Declaracoes das funcoes (a Arduino IDE cria sozinha, mas assim o
// arquivo tambem compila como .cpp no VS Code).
void dormir();
bool localizacaoConfiavel();
bool enviarLoRa(const String& mensagem);

void setup() {
  Serial.begin(115200);
  SerialGPS.begin(9600, SERIAL_8N1, RXD2, TXD2);

  Serial.println("\n--- BOVIGUARD ACORDOU ---");

  // Inicia a comunicacao SPI e o LoRa
  SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_SS);
  LoRa.setPins(LORA_SS, LORA_RST, LORA_DIO0);
  if (!LoRa.begin(LORA_BAND)) {
    Serial.println("Erro no LoRa! Voltando a dormir para nao gastar energia a toa.");
    dormir();  // nao retorna: o ESP32 reinicia ao acordar
  }
  loraIniciado = true;

  // [NOVO] Verificacao de integridade: o receptor descarta pacote corrompido.
  LoRa.enableCrc();

  // Tenta encontrar o sinal do GPS
  Serial.println("Buscando satelites...");
  bool primeiroFixRecebido = false;
  unsigned long tempoPrimeiroFix = 0;
  unsigned long tempoInicioBusca = millis();

  // Fica no "while" ate ter uma boa localizacao OU o tempo maximo acabar
  while (millis() - tempoInicioBusca < tempoMaximoBusca) {

    // Alimenta o GPS com os dados que chegam
    while (SerialGPS.available() > 0) {
      gps.encode(SerialGPS.read());
    }

    if (gps.location.isValid()) {
      // [ALTERADO] Antes saia no primeiro fix. Agora:
      // 1) se a qualidade ja e boa, sai na hora;
      if (localizacaoConfiavel()) {
        break;
      }
      // 2) senao, espera no maximo "tempoMaximoRefino" por uma melhor.
      if (!primeiroFixRecebido) {
        primeiroFixRecebido = true;
        tempoPrimeiroFix = millis();
        Serial.println("Primeiro fix recebido. Aguardando melhorar a precisao...");
      } else if (millis() - tempoPrimeiroFix >= tempoMaximoRefino) {
        break;
      }
    }
  }

  // O que fazer depois de sair da busca?
  String mensagem;
  if (gps.location.isValid()) {
    // Mesmo inicio de mensagem do codigo-base; satelites e HDOP vao no final.
    mensagem = String(ID_BOVINO)
             + ", Lat: " + String(gps.location.lat(), 6)
             + ", Lng: " + String(gps.location.lng(), 6)
             + ", Sat: " + String(gps.satellites.isValid() ? gps.satellites.value() : 0)
             + ", HDOP: " + String(gps.hdop.isValid() ? gps.hdop.value() / 100.0 : 99.99, 2);
    Serial.println("Sinal OK! Transmitindo: " + mensagem);
  } else {
    // [NOVO] Antes nada era enviado. Agora a coleira avisa que esta viva,
    // para o receptor diferenciar "sem GPS" de "coleira sumiu".
    mensagem = String(ID_BOVINO) + ", SEM GPS";
    Serial.println("Tempo esgotado! Sem sinal de GPS neste local. Transmitindo: " + mensagem);
  }

  // [ALTERADO] O envio agora confere se o radio aceitou e concluiu o pacote.
  if (!enviarLoRa(mensagem)) {
    Serial.println("Falha ao transmitir o pacote LoRa.");
  }

  // Depois de enviar (ou desistir), manda o ESP32 dormir
  dormir();
}

// O loop fica vazio: toda a logica roda no setup() a cada despertar.
void loop() {
}

// =====================================================================
// [NOVO] Diz se a localizacao atual tem qualidade suficiente
// =====================================================================
bool localizacaoConfiavel() {
  return gps.location.isValid()
      && gps.satellites.isValid() && gps.satellites.value() >= MIN_SATELITES
      && gps.hdop.isValid()       && gps.hdop.value() <= HDOP_MAXIMO_X100;
}

// =====================================================================
// [NOVO] Envia um pacote LoRa e informa se a transmissao foi concluida
// Atencao: "true" significa que o radio terminou de transmitir. LoRa
// ponto a ponto nao confirma se o receptor recebeu.
// =====================================================================
bool enviarLoRa(const String& mensagem) {
  if (!LoRa.beginPacket()) {
    return false;  // radio ocupado
  }
  LoRa.print(mensagem);
  // endPacket() so retorna depois que a transmissao termina,
  // por isso o delay(100) do codigo-base nao e mais necessario.
  return LoRa.endPacket() == 1;
}

// =====================================================================
// FUNCAO PARA ENTRAR EM DEEP SLEEP
// =====================================================================
void dormir() {
  // [NOVO] Coloca o radio LoRa em modo sleep. Sem isso ele ficava em
  // standby (ligado) durante os 15 minutos de sono do ESP32.
  if (loraIniciado) {
    LoRa.sleep();
  }

  Serial.print("Indo dormir por ");
  Serial.print(TIME_TO_SLEEP);
  Serial.println(" segundos. Zzz...");

  // Configura o despertador interno do ESP32
  esp_sleep_enable_timer_wakeup(TIME_TO_SLEEP * uS_TO_S_FACTOR);

  // Garante que as mensagens do monitor serial terminaram de imprimir
  Serial.flush();
  esp_deep_sleep_start();
}

// =====================================================================
// ALTERACOES EM RELACAO AO CODIGO-BASE DO PROFESSOR
// 1. LoRa.sleep() antes do Deep Sleep (economia de energia).
// 2. Pacote "SEM GPS" quando a busca termina sem localizacao.
// 3. Espera curta por localizacao de melhor qualidade (satelites/HDOP).
// 4. Mensagem inclui satelites e HDOP no final.
// 5. Conferencia do resultado de beginPacket()/endPacket(); delay(100) removido.
// 6. CRC habilitado no pacote LoRa.
// 7. ID da coleira em constante (ID_BOVINO).
// 8. Pinos do LoRa renomeados com prefixo LORA_ (valores iguais).
// 9. Declaracao das funcoes antes do uso.
//
// NAO ALTERADO (depende do hardware ou de decisao do professor):
// pinos, frequencia de 915 MHz, tempo de sono, tempo maximo de busca,
// parametros do radio (SF, potencia) e alimentacao do GPS, que continua
// ligado durante o sono do ESP32.
// =====================================================================
