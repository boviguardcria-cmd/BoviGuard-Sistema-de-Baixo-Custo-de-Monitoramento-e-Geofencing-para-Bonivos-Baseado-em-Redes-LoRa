// =====================================================================
// BOVIGUARD V2.0 - Leitura da mensagem da coleira (usado pelos gateways)
// Este arquivo e IGUAL nas pastas gateway_tagoio e gateway_raspberry.
// Se mudar um, copie para o outro.
//
// Formatos aceitos:
//   coleira V2.0 (atual):  "BOVI-001,LAT:-9.170000,LNG:-36.680000,SAT:7,HDOP:1.20"
//   coleira V2.0 sem GPS:  "BOVI-001,ERRO:SEM_SINAL_GPS"
//   codigo do professor:   "BOVI-001,LAT:-9.170000,LNG:-36.680000"
//   coleira V1.0 (antiga): "Bovino1, Lat: -9.17, Lng: -36.68, Sat: 7, HDOP: 1.20"
//   coleira V1.0 sem GPS:  "Bovino1, SEM GPS"
//   formato curto antigo:  "001,-8.8921,-36.4952"
// Os rotulos (LAT, Lat, lat...) podem vir em maiusculas ou minusculas.
//
// Recusa: ID com caracteres proibidos, coordenadas fora do mundo,
// numero mal escrito e posicao 0,0 (tipica de GPS sem sinal).
// =====================================================================
#pragma once
#include <Arduino.h>
#include <math.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>

struct Leitura {
  char   id[21];
  bool   semGps;
  bool   temLat, temLng, temSat, temHdop;
  double lat, lng, hdop;
  long   sat;
};

inline char* bgAparar(char* s) {
  while (*s == ' ' || *s == '\t') s++;
  char* fim = s + strlen(s);
  while (fim > s && (fim[-1] == ' ' || fim[-1] == '\t' || fim[-1] == '\r' || fim[-1] == '\n')) {
    *--fim = '\0';
  }
  return s;
}

inline bool bgLerNumero(char* texto, double& valor) {
  char* s = bgAparar(texto);
  if (*s == '\0') return false;
  char* fim = nullptr;
  valor = strtod(s, &fim);
  if (fim == s) return false;
  while (*fim == ' ') fim++;
  return *fim == '\0' && isfinite(valor);
}

inline bool bgComecaCom(const char* texto, const char* prefixo) {
  return strncasecmp(texto, prefixo, strlen(prefixo)) == 0;
}

// Devolve true se a mensagem e de uma coleira e esta valida.
// Se devolver false, "motivo" diz por que foi recusada.
inline bool interpretarMensagem(const char* texto, Leitura& L, const char*& motivo) {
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
      if (qtd < 10) partes[qtd++] = bgAparar(inicio);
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

    // Aviso de "coleira viva, sem GPS" (V2.0 e V1.0)
    if (bgComecaCom(t, "ERRO:") || strcasecmp(t, "SEM GPS") == 0) {
      L.semGps = true;
      continue;
    }
    if (bgComecaCom(t, "LAT:")) {
      if (!bgLerNumero(t + 4, v)) { motivo = "lat_invalida"; return false; }
      L.lat = v; L.temLat = true; continue;
    }
    if (bgComecaCom(t, "LNG:") || bgComecaCom(t, "LON:")) {
      if (!bgLerNumero(t + 4, v)) { motivo = "lng_invalida"; return false; }
      L.lng = v; L.temLng = true; continue;
    }
    if (bgComecaCom(t, "SAT:")) {
      if (!bgLerNumero(t + 4, v)) { motivo = "sat_invalido"; return false; }
      L.sat = (long)v; L.temSat = true;
      if (v != (double)L.sat) { motivo = "sat_invalido"; return false; }
      continue;
    }
    if (bgComecaCom(t, "HDOP:")) {
      if (!bgLerNumero(t + 5, v)) { motivo = "hdop_invalido"; return false; }
      L.hdop = v; L.temHdop = true; continue;
    }
    if (strchr(t, ':') != nullptr) {
      continue;  // rotulo desconhecido: ignora (versoes futuras)
    }

    // Campo sem rotulo (formato curto "001,-8.89,-36.49")
    if (!bgLerNumero(t, v)) { motivo = "numero_invalido"; return false; }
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
    return true;  // valido mesmo sem posicao
  }
  if (!L.temLat || !L.temLng)                        { motivo = "sem_posicao";        return false; }
  if (L.lat < -90.0  || L.lat > 90.0)                { motivo = "lat_fora_da_faixa";  return false; }
  if (L.lng < -180.0 || L.lng > 180.0)               { motivo = "lng_fora_da_faixa";  return false; }
  if (L.lat == 0.0 && L.lng == 0.0)                  { motivo = "posicao_zero";       return false; }
  if (L.temSat && (L.sat < 0 || L.sat > 99))         { motivo = "sat_fora_da_faixa";  return false; }
  if (L.temHdop && (L.hdop < 0.0 || L.hdop > 99.99)) { motivo = "hdop_fora_da_faixa"; return false; }
  return true;
}

// Copia "origem" para "destino" trocando " e \ por versoes seguras para JSON.
inline void escaparJson(const char* origem, char* destino, size_t tamanho) {
  size_t k = 0;
  for (size_t i = 0; origem[i] != '\0' && k + 2 < tamanho; i++) {
    if (origem[i] == '"' || origem[i] == '\\') destino[k++] = '\\';
    destino[k++] = origem[i];
  }
  destino[k] = '\0';
}
