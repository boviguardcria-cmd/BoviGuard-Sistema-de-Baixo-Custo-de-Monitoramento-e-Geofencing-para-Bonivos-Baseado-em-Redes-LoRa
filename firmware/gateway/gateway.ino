// =====================================================================
// BOVIGUARD - Firmware do GATEWAY (ESP32 + LoRa RFM95W + Wi-Fi + MQTT)
// Base: codigo do gateway recebido pela equipe.
// Revisao da celula de programacao: ver lista de alteracoes no final.
// Por Lucas França; Lara e Danielly.
//
// Funcao: escutar os pacotes LoRa das coleiras, conferir a mensagem e
// publicar no broker MQTT em formato JSON.
//
// Fluxo: coleira --LoRa--> gateway --Wi-Fi/MQTT--> broker --> dashboard
//
// Bibliotecas (Arduino IDE -> Ferramentas -> Gerenciar Bibliotecas):
//   - LoRa         (Sandeep Mistry)
//   - PubSubClient (Nick O'Leary)
// Placa: ESP32 Dev Module.
// =====================================================================

#include <SPI.h>
#include <LoRa.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <math.h>

// ---------------------------------------------------------------------
// [NOVO] Senha do Wi-Fi e dados do broker ficam em "segredos.h",
// fora do codigo, para nao irem parar no GitHub.
// Como usar: copie "segredos_exemplo.h" para "segredos.h" na mesma pasta
// e preencha com os dados reais. O arquivo .gitignore desta pasta impede
// que "segredos.h" seja enviado.
// ---------------------------------------------------------------------
#if __has_include("segredos.h")
  #include "segredos.h"
#else
  #error "Falta o arquivo segredos.h. Copie segredos_exemplo.h para segredos.h (mesma pasta) e preencha."
#endif

#ifndef MQTT_USAR_TLS
  #define MQTT_USAR_TLS 0
#endif

// ---------------------------------------------------------------------
// Pinos do modulo LoRa RFM95W (EXTERNO, ligado por fios ao ESP32).
// [ALTERADO] O codigo recebido nao dizia os pinos do SPI. Sem isso o
// ESP32 usa o GPIO 18 como relogio do SPI, o mesmo pino do NSS, e o
// radio nao responde. Agora o gateway usa a MESMA ligacao da coleira.
//
//   RFM95W   ->  ESP32
//   SCK      ->  GPIO 5
//   MISO     ->  GPIO 19
//   MOSI     ->  GPIO 27
//   NSS (CS) ->  GPIO 18
//   RESET    ->  GPIO 14
//   DIO0     ->  GPIO 26
//   3.3V     ->  3V3   (NUNCA no 5V: queima o modulo)
//   GND      ->  GND
//
// Ligue a antena ANTES de energizar: transmitir sem antena danifica o radio.
// Se a montagem real for diferente, mude SO estes numeros.
// ---------------------------------------------------------------------
#define LORA_SCK   5
#define LORA_MISO  19
#define LORA_MOSI  27
#define LORA_SS    18
#define LORA_RST   14
#define LORA_DIO0  26

// Frequencia: a MESMA da coleira (915 MHz, LoRa ponto a ponto, nao LoRaWAN).
// Os demais parametros do radio ficam no padrao da biblioteca, iguais aos
// da coleira. Se mudar algum na coleira, mude igual aqui.
#define LORA_BAND  915E6

// ---------------------------------------------------------------------
// Identificacao e topicos MQTT
//   boviguard/gado/<id da coleira>          -> leituras das coleiras
//   boviguard/gateway/<ID_GATEWAY>/status   -> "online" / "offline"
//   boviguard/gateway/<ID_GATEWAY>/descartados -> pacotes que nao entendeu
// ---------------------------------------------------------------------
const char* ID_GATEWAY = "GW01";

// ---------------------------------------------------------------------
// Tempos (milissegundos)
// ---------------------------------------------------------------------
const unsigned long INTERVALO_WIFI_MS = 15000;  // nova tentativa de Wi-Fi
const unsigned long INTERVALO_MQTT_MS = 5000;   // nova tentativa de MQTT
const unsigned long INTERVALO_LORA_MS = 5000;   // nova tentativa de iniciar o LoRa
const int MAX_TENTATIVAS_LORA         = 12;     // ~1 minuto; depois reinicia o ESP32

// ---------------------------------------------------------------------
// [NOVO] Fila para quando o broker estiver fora do ar
// As leituras ficam guardadas e sao enviadas quando a conexao voltar.
// Se a fila encher, a leitura mais antiga e descartada.
// ---------------------------------------------------------------------
const int TAMANHO_FILA    = 20;
const int TAM_TOPICO      = 72;
const int TAM_PAYLOAD     = 400;
const int MAX_ENVIOS_LOOP = 5;  // envia aos poucos para nao deixar o LoRa surdo

struct ItemFila {
  char topico[TAM_TOPICO];
  char payload[TAM_PAYLOAD];
  bool reter;
};

// Resultado da leitura de um pacote da coleira
struct Leitura {
  char   id[21];
  bool   semGps;
  bool   temLat, temLng, temSat, temHdop;
  double lat, lng, hdop;
  long   sat;
};

#if MQTT_USAR_TLS
WiFiClientSecure clienteRede;
#else
WiFiClient clienteRede;
#endif
PubSubClient mqtt(clienteRede);

ItemFila fila[TAMANHO_FILA];
int fila_inicio = 0;
int fila_qtd = 0;
unsigned long fila_descartados = 0;

bool loraOk = false;
int tentativasLoRa = 0;
unsigned long ultimaTentativaLoRa = 0;

bool usarWiFi = false;
bool usarMqtt = false;
bool wifiAvisado = false;
unsigned long ultimaTentativaWiFi = 0;
unsigned long ultimaTentativaMqtt = 0;

char idCliente[48];
char topicoStatus[TAM_TOPICO];
char topicoDescartados[TAM_TOPICO];

// Declaracoes das funcoes (permite compilar tambem como .cpp no VS Code)
bool iniciarLoRa();
void tentarIniciarLoRa();
void verificarPacoteLoRa();
bool interpretarMensagem(const char* texto, Leitura& L, const char*& motivo);
void publicarOuGuardar(const char* topico, const char* payload, bool reter);
void guardarNaFila(const char* topico, const char* payload, bool reter);
void esvaziarFila();
void manterWiFi();
void manterMqtt();
bool ehTextoDeExemplo(const char* valor, const char* exemplo);

// =====================================================================
void setup() {
  Serial.begin(115200);
  delay(200);
  // [ALTERADO] Removido "while (!Serial);": nao e necessario no ESP32.
  Serial.println("\n--- BOVIGUARD GATEWAY INICIANDO ---");

  // Identificador fixo do cliente MQTT, a partir do chip.
  // [ALTERADO] Antes era aleatorio a cada conexao.
  uint32_t chip = (uint32_t)(ESP.getEfuseMac() >> 24) & 0xFFFFFF;
  snprintf(idCliente, sizeof(idCliente), "BoviGuard-%s-%06lX", ID_GATEWAY, (unsigned long)chip);
  snprintf(topicoStatus, sizeof(topicoStatus), "boviguard/gateway/%s/status", ID_GATEWAY);
  snprintf(topicoDescartados, sizeof(topicoDescartados), "boviguard/gateway/%s/descartados", ID_GATEWAY);

  // [NOVO] Modo bancada: se segredos.h ainda tiver os textos de exemplo,
  // o gateway so recebe pelo LoRa e mostra no Monitor Serial, sem rede.
  usarWiFi = !ehTextoDeExemplo(WIFI_SSID, "NOME_DA_REDE");
  usarMqtt = usarWiFi && !ehTextoDeExemplo(MQTT_HOST, "ENDERECO_DO_BROKER");
  if (!usarWiFi) {
    Serial.println("MODO BANCADA: Wi-Fi nao configurado em segredos.h. So recebendo pelo LoRa.");
  } else if (!usarMqtt) {
    Serial.println("ATENCAO: broker MQTT nao configurado em segredos.h. Leituras so no Monitor Serial.");
  }

  if (usarWiFi) {
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.setSleep(false);  // gateway fica na tomada: prioriza resposta rapida
    ultimaTentativaWiFi = millis() - INTERVALO_WIFI_MS;  // tenta ja no 1o loop
  }

  if (usarMqtt) {
#if MQTT_USAR_TLS
    // Conexao criptografada. setInsecure() NAO confere o certificado do
    // broker: serve para o prototipo. Para uso real, troque por
    // clienteRede.setCACert(<certificado do broker>).
    clienteRede.setInsecure();
#endif
    mqtt.setServer(MQTT_HOST, MQTT_PORTA);
    mqtt.setBufferSize(TAM_TOPICO + TAM_PAYLOAD + 16);  // padrao (256) e pequeno para o JSON
    mqtt.setSocketTimeout(5);
    mqtt.setKeepAlive(30);
    ultimaTentativaMqtt = millis() - INTERVALO_MQTT_MS;
  }

  // [ALTERADO] O LoRa e iniciado antes da rede e, se falhar, o gateway
  // tenta de novo em vez de travar para sempre com "while (1);".
  ultimaTentativaLoRa = millis() - INTERVALO_LORA_MS;
  tentarIniciarLoRa();
}

// =====================================================================
// [ALTERADO] O loop nunca fica preso esperando a rede: a cada volta ele
// escuta o LoRa primeiro e so depois cuida do Wi-Fi e do MQTT.
// =====================================================================
void loop() {
  if (loraOk) {
    verificarPacoteLoRa();
  } else {
    tentarIniciarLoRa();
  }

  if (usarWiFi) {
    manterWiFi();
  }
  if (usarMqtt) {
    manterMqtt();
    if (mqtt.connected()) {
      mqtt.loop();
      esvaziarFila();
    }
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
  // Mesma configuracao da coleira. Pacotes com erro de CRC sao descartados.
  LoRa.enableCrc();
  return true;
}

void tentarIniciarLoRa() {
  if (millis() - ultimaTentativaLoRa < INTERVALO_LORA_MS) {
    return;
  }
  ultimaTentativaLoRa = millis();

  Serial.println("Inicializando LoRa...");
  if (iniciarLoRa()) {
    loraOk = true;
    tentativasLoRa = 0;
    Serial.println("LoRa inicializado. Escutando as coleiras em 915 MHz.");
    return;
  }

  tentativasLoRa++;
  Serial.print("Falha ao iniciar o LoRa (tentativa ");
  Serial.print(tentativasLoRa);
  Serial.print(" de ");
  Serial.print(MAX_TENTATIVAS_LORA);
  Serial.println("). Confira os fios, a alimentacao em 3,3 V e os pinos.");
  if (tentativasLoRa >= MAX_TENTATIVAS_LORA) {
    Serial.println("LoRa nao respondeu. Reiniciando o ESP32...");
    Serial.flush();
    ESP.restart();
  }
}

void verificarPacoteLoRa() {
  int tamanho = LoRa.parsePacket();
  if (tamanho <= 0) {
    return;
  }

  // Le o pacote com limite de tamanho e troca caracteres estranhos por '?'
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

  // [NOVO] Forca do sinal: essencial para o teste de alcance
  int   rssi = LoRa.packetRssi();
  float snr  = LoRa.packetSnr();

  Serial.print("Pacote LoRa (");
  Serial.print(tamanho);
  Serial.print(" bytes, RSSI ");
  Serial.print(rssi);
  Serial.print(" dBm, SNR ");
  Serial.print(snr, 1);
  Serial.print(" dB): ");
  Serial.println(bruto);

  Leitura L;
  const char* motivo = "";
  char topico[TAM_TOPICO];
  char payload[TAM_PAYLOAD];
  unsigned long uptime = millis() / 1000;

  if (!interpretarMensagem(bruto, L, motivo)) {
    // [NOVO] Pacote que nao e de coleira (ou veio corrompido): nao vai para
    // o topico do gado, vai para "descartados", com o texto original.
    // Texto original limitado a 240 caracteres para o JSON sempre caber
    char escapado[241];
    int k = 0;
    for (int i = 0; bruto[i] != '\0' && k < (int)sizeof(escapado) - 2; i++) {
      if (bruto[i] == '"' || bruto[i] == '\\') escapado[k++] = '\\';
      escapado[k++] = bruto[i];
    }
    escapado[k] = '\0';
    snprintf(payload, sizeof(payload),
             "{\"motivo\":\"%s\",\"bruto\":\"%s\",\"rssi\":%d,\"snr\":%.1f,\"gateway\":\"%s\",\"uptime_s\":%lu}",
             motivo, escapado, rssi, snr, ID_GATEWAY, uptime);
    Serial.print("Descartado: ");
    Serial.println(motivo);
    publicarOuGuardar(topicoDescartados, payload, false);
    return;
  }

  // Monta o JSON da leitura
  int p = snprintf(payload, sizeof(payload), "{\"id\":\"%s\",\"status\":\"%s\"",
                   L.id, L.semGps ? "sem_gps" : "ok");
  if (!L.semGps) {
    p += snprintf(payload + p, sizeof(payload) - p, ",\"lat\":%.6f,\"lng\":%.6f", L.lat, L.lng);
  }
  if (L.temSat) {
    p += snprintf(payload + p, sizeof(payload) - p, ",\"sat\":%ld", L.sat);
  }
  if (L.temHdop) {
    p += snprintf(payload + p, sizeof(payload) - p, ",\"hdop\":%.2f", L.hdop);
  }
  snprintf(payload + p, sizeof(payload) - p,
           ",\"rssi\":%d,\"snr\":%.1f,\"gateway\":\"%s\",\"uptime_s\":%lu}",
           rssi, snr, ID_GATEWAY, uptime);

  // Mesmo esquema de topico do codigo recebido: boviguard/gado/<id>
  snprintf(topico, sizeof(topico), "boviguard/gado/%s", L.id);

  Serial.print("Leitura OK -> ");
  Serial.print(topico);
  Serial.print(" ");
  Serial.println(payload);

  // reter = true: quem abrir o dashboard depois ja recebe a ultima posicao
  publicarOuGuardar(topico, payload, true);
}

// =====================================================================
// [NOVO] Interpretacao da mensagem da coleira
// Aceita os dois formatos, para nao depender de mudar a coleira agora:
//   formato atual da coleira:  "Bovino1, Lat: -9.035000, Lng: -36.686667, Sat: 9, HDOP: 0.90"
//   aviso da coleira:          "Bovino1, SEM GPS"
//   formato do codigo recebido:"001,-8.8921,-36.4952"   (sat e hdop opcionais no final)
// Recusa: ID com caracteres proibidos em topico MQTT, coordenadas fora do
// mundo, numero mal escrito e posicao 0,0 (tipica de GPS sem sinal).
// =====================================================================
char* aparar(char* s) {
  while (*s == ' ' || *s == '\t') s++;
  char* fim = s + strlen(s);
  while (fim > s && (fim[-1] == ' ' || fim[-1] == '\t' || fim[-1] == '\r' || fim[-1] == '\n')) {
    *--fim = '\0';
  }
  return s;
}

bool lerNumero(char* texto, double& valor) {
  char* s = aparar(texto);
  if (*s == '\0') return false;
  char* fim = nullptr;
  valor = strtod(s, &fim);
  if (fim == s) return false;
  while (*fim == ' ') fim++;
  return *fim == '\0' && isfinite(valor);
}

bool comecaCom(const char* texto, const char* prefixo) {
  return strncasecmp(texto, prefixo, strlen(prefixo)) == 0;
}

bool interpretarMensagem(const char* texto, Leitura& L, const char*& motivo) {
  memset(&L, 0, sizeof(L));

  char copia[256];
  strncpy(copia, texto, sizeof(copia) - 1);
  copia[sizeof(copia) - 1] = '\0';

  // Separa por virgulas
  char* partes[10];
  int qtd = 0;
  char* inicio = copia;
  for (char* c = copia; ; c++) {
    if (*c == ',' || *c == '\0') {
      bool acabou = (*c == '\0');
      *c = '\0';
      if (qtd < 10) partes[qtd++] = aparar(inicio);
      if (acabou) break;
      inicio = c + 1;
    }
  }

  // ID da coleira: 1 a 20 caracteres, so letras, numeros, '_' ou '-'
  const char* id = partes[0];
  size_t tamId = strlen(id);
  if (tamId == 0 || tamId > 20) { motivo = "id_invalido"; return false; }
  for (size_t i = 0; i < tamId; i++) {
    char c = id[i];
    bool permitido = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                     (c >= '0' && c <= '9') || c == '_' || c == '-';
    if (!permitido) { motivo = "id_invalido"; return false; }
  }
  strncpy(L.id, id, sizeof(L.id) - 1);

  if (qtd < 2) { motivo = "sem_dados"; return false; }

  int posicional = 0;  // campos sem rotulo: lat, lng, sat, hdop (nessa ordem)
  for (int i = 1; i < qtd; i++) {
    char* t = partes[i];
    double v;
    if (*t == '\0') { motivo = "campo_vazio"; return false; }

    if (strcasecmp(t, "SEM GPS") == 0) { L.semGps = true; continue; }

    if (comecaCom(t, "Lat:")) {
      if (!lerNumero(t + 4, v)) { motivo = "lat_invalida"; return false; }
      L.lat = v; L.temLat = true; continue;
    }
    if (comecaCom(t, "Lng:") || comecaCom(t, "Lon:")) {
      if (!lerNumero(t + 4, v)) { motivo = "lng_invalida"; return false; }
      L.lng = v; L.temLng = true; continue;
    }
    if (comecaCom(t, "Sat:")) {
      if (!lerNumero(t + 4, v)) { motivo = "sat_invalido"; return false; }
      L.sat = (long)v; L.temSat = true;
      if (v != (double)L.sat) { motivo = "sat_invalido"; return false; }
      continue;
    }
    if (comecaCom(t, "HDOP:")) {
      if (!lerNumero(t + 5, v)) { motivo = "hdop_invalido"; return false; }
      L.hdop = v; L.temHdop = true; continue;
    }
    if (strchr(t, ':') != nullptr) {
      continue;  // campo com rotulo desconhecido: ignora (versoes futuras)
    }

    // Campo sem rotulo (formato "001,-8.89,-36.49")
    if (!lerNumero(t, v)) { motivo = "numero_invalido"; return false; }
    switch (posicional++) {
      case 0: L.lat = v; L.temLat = true; break;
      case 1: L.lng = v; L.temLng = true; break;
      case 2:
        L.sat = (long)v; L.temSat = true;
        if (v != (double)L.sat) { motivo = "sat_invalido"; return false; }
        break;
      case 3: L.hdop = v; L.temHdop = true; break;
      default: break;  // campos extras: ignora
    }
  }

  if (L.semGps) {
    return true;  // aviso de "coleira viva, sem GPS": valido sem posicao
  }
  if (!L.temLat || !L.temLng)               { motivo = "sem_posicao";       return false; }
  if (L.lat < -90.0  || L.lat > 90.0)       { motivo = "lat_fora_da_faixa"; return false; }
  if (L.lng < -180.0 || L.lng > 180.0)      { motivo = "lng_fora_da_faixa"; return false; }
  if (L.lat == 0.0 && L.lng == 0.0)         { motivo = "posicao_zero";      return false; }
  if (L.temSat && (L.sat < 0 || L.sat > 99))        { motivo = "sat_fora_da_faixa";  return false; }
  if (L.temHdop && (L.hdop < 0.0 || L.hdop > 99.99)) { motivo = "hdop_fora_da_faixa"; return false; }
  return true;
}

// =====================================================================
// [NOVO] Publicacao com fila
// =====================================================================
void publicarOuGuardar(const char* topico, const char* payload, bool reter) {
  if (!usarMqtt) {
    return;  // modo bancada ou sem broker: ja foi mostrado no Monitor Serial
  }
  if (mqtt.connected() && fila_qtd == 0) {
    if (mqtt.publish(topico, payload, reter)) {
      Serial.print("Publicado no MQTT: ");
      Serial.println(topico);
      return;
    }
    Serial.println("Falha ao publicar no MQTT. Guardando na fila.");
  }
  guardarNaFila(topico, payload, reter);
}

void guardarNaFila(const char* topico, const char* payload, bool reter) {
  if (fila_qtd == TAMANHO_FILA) {
    // Fila cheia: descarta a mais antiga
    fila_inicio = (fila_inicio + 1) % TAMANHO_FILA;
    fila_qtd--;
    fila_descartados++;
    Serial.print("Fila cheia: leitura mais antiga descartada (total descartado: ");
    Serial.print(fila_descartados);
    Serial.println(").");
  }
  int pos = (fila_inicio + fila_qtd) % TAMANHO_FILA;
  strncpy(fila[pos].topico, topico, TAM_TOPICO - 1);
  fila[pos].topico[TAM_TOPICO - 1] = '\0';
  strncpy(fila[pos].payload, payload, TAM_PAYLOAD - 1);
  fila[pos].payload[TAM_PAYLOAD - 1] = '\0';
  fila[pos].reter = reter;
  fila_qtd++;
  Serial.print("Leitura guardada na fila (");
  Serial.print(fila_qtd);
  Serial.print("/");
  Serial.print(TAMANHO_FILA);
  Serial.println(").");
}

void esvaziarFila() {
  int enviados = 0;
  while (fila_qtd > 0 && enviados < MAX_ENVIOS_LOOP && mqtt.connected()) {
    ItemFila& item = fila[fila_inicio];
    if (!mqtt.publish(item.topico, item.payload, item.reter)) {
      return;  // tenta de novo na proxima volta
    }
    Serial.print("Publicado da fila: ");
    Serial.println(item.topico);
    fila_inicio = (fila_inicio + 1) % TAMANHO_FILA;
    fila_qtd--;
    enviados++;
  }
}

// =====================================================================
// [ALTERADO] Wi-Fi e MQTT sem travar o gateway
// =====================================================================
void manterWiFi() {
  if (WiFi.status() == WL_CONNECTED) {
    if (!wifiAvisado) {
      wifiAvisado = true;
      Serial.print("Wi-Fi conectado. IP: ");
      Serial.println(WiFi.localIP());
    }
    return;
  }
  if (wifiAvisado) {
    wifiAvisado = false;
    Serial.println("Wi-Fi caiu. O LoRa continua recebendo; leituras vao para a fila.");
  }
  if (millis() - ultimaTentativaWiFi < INTERVALO_WIFI_MS) {
    return;
  }
  ultimaTentativaWiFi = millis();
  Serial.print("Conectando na rede Wi-Fi: ");
  Serial.println(WIFI_SSID);
  WiFi.disconnect();
  WiFi.begin(WIFI_SSID, WIFI_SENHA);
}

void manterMqtt() {
  if (WiFi.status() != WL_CONNECTED || mqtt.connected()) {
    return;
  }
  if (millis() - ultimaTentativaMqtt < INTERVALO_MQTT_MS) {
    return;
  }
  ultimaTentativaMqtt = millis();

  Serial.print("Conectando ao broker MQTT ");
  Serial.print(MQTT_HOST);
  Serial.print(":");
  Serial.print(MQTT_PORTA);
  Serial.println("...");

  // Usuario e senha vazios: conecta sem credenciais (enviar "" pode ser recusado)
  const char* usuario = (strlen(MQTT_USUARIO) > 0) ? MQTT_USUARIO : nullptr;
  const char* senha   = (strlen(MQTT_SENHA) > 0)   ? MQTT_SENHA   : nullptr;

  // [NOVO] Se o gateway cair, o broker publica "offline" sozinho
  bool ok = mqtt.connect(idCliente, usuario, senha, topicoStatus, 1, true, "offline");
  if (ok) {
    Serial.println("Conectado ao broker MQTT.");
    mqtt.publish(topicoStatus, "online", true);
  } else {
    Serial.print("Falha no MQTT, rc=");
    Serial.print(mqtt.state());
    Serial.println(". Nova tentativa em 5 segundos; o LoRa continua recebendo.");
  }
}

bool ehTextoDeExemplo(const char* valor, const char* exemplo) {
  return valor == nullptr || strlen(valor) == 0 || strcmp(valor, exemplo) == 0;
}

// =====================================================================
// ALTERACOES EM RELACAO AO CODIGO RECEBIDO
//  1. Pinos do SPI declarados (SPI.begin): corrige o conflito no GPIO 18.
//     Ligacao do RFM95W igual a da coleira.
//  2. Wi-Fi e broker movidos para segredos.h, que nao vai para o GitHub.
//  3. Modo bancada: sem Wi-Fi configurado, so recebe e mostra no Serial.
//  4. Loop nunca trava: Wi-Fi, MQTT e LoRa com novas tentativas por tempo.
//  5. Fila de ate 20 leituras quando o broker esta fora do ar.
//  6. Entende o formato atual da coleira, o aviso "SEM GPS" e o formato
//     "ID,LAT,LNG" do codigo recebido.
//  7. Valida a mensagem (ID, faixas de coordenadas, posicao 0,0) e manda
//     o que nao entende para o topico "descartados".
//  8. Publica JSON com RSSI e SNR (para o teste de alcance).
//  9. Ultima posicao de cada coleira fica retida no broker.
// 10. Topico de status do gateway ("online"/"offline") com aviso automatico.
// 11. ID de cliente MQTT fixo, a partir do chip.
// 12. CRC habilitado (igual a coleira); falha do LoRa tenta de novo e
//     reinicia o ESP32 apos ~1 minuto em vez de travar.
// 13. Opcao de conexao criptografada (MQTT_USAR_TLS em segredos.h).
// 14. Removido "while (!Serial);".
//
// NAO ALTERADO: frequencia de 915 MHz, NSS/RESET/DIO0 (18/14/26),
// parametros do radio e o esquema de topico boviguard/gado/<id>.
// =====================================================================
