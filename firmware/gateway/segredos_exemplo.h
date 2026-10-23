// =====================================================================
// BOVIGUARD GATEWAY - modelo de configuracao de rede
//
// 1. Copie este arquivo para "segredos.h", na mesma pasta.
// 2. Preencha "segredos.h" com os dados reais.
// 3. NAO coloque senhas neste arquivo de exemplo: ele vai para o GitHub.
//
// Enquanto WIFI_SSID for "NOME_DA_REDE", o gateway funciona em MODO
// BANCADA: recebe pelo LoRa e mostra no Monitor Serial, sem rede.
// =====================================================================
#pragma once

// Rede Wi-Fi (2,4 GHz: o ESP32 nao conecta em redes so de 5 GHz)
#define WIFI_SSID     "NOME_DA_REDE"
#define WIFI_SENHA    "SENHA_DA_REDE"

// Broker MQTT
#define MQTT_HOST     "ENDERECO_DO_BROKER"   // IP (ex.: "192.168.0.10") ou endereco
#define MQTT_PORTA    1883                   // 1883 sem criptografia; 8883 com
#define MQTT_USUARIO  ""                     // deixe "" se o broker nao pedir
#define MQTT_SENHA    ""

// 0 = sem criptografia (porta 1883)
// 1 = com criptografia (porta 8883, exigida por brokers na nuvem como o HiveMQ Cloud)
#define MQTT_USAR_TLS 0
