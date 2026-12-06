// =====================================================================
// BOVIGUARD V3.1 - TDMA: cada coleira transmite na SUA janela de tempo
// Por Lucas Franca; Lara e Danielly.
//
// Ideia: o ciclo de 15 minutos (900 s) e dividido em janelas de 10 s.
// A coleira numero N transmite sempre no comeco da janela N:
//   coleira 1 -> 2 s depois de :00:00, :15:00, :30:00, :45:00 (hora do GPS)
//   coleira 2 -> 12 s depois, coleira 3 -> 22 s depois, ...
// Assim duas coleiras nunca transmitem ao mesmo tempo (ate 90 coleiras).
//
// O relogio vem do proprio GPS (hora UTC dos satelites): todas as coleiras
// tem a mesma hora sem precisar de internet nem de receber nada.
// O relogio interno do ESP32 erra alguns % no deep sleep, por isso a
// coleira acorda TDMA_ANTECEDENCIA_S antes da sua janela, pega a hora
// certa do GPS e espera a janela (em light sleep, gastando pouco).
// Ela tambem MEDE o erro do proprio relogio (comparando com a hora do GPS)
// e corrige o proximo sono: o erro fixo de cada ESP32 some depois de 1 ou 2 ciclos.
//
// Este arquivo so tem contas (sem hardware): o mesmo codigo e testado no
// computador com o simulador (testes/tdma_sim.cpp).
// =====================================================================
#pragma once
#include <stdint.h>

#define TDMA_CICLO_S         900   // ciclo de 15 minutos (divide o dia: 96 ciclos)
#define TDMA_JANELA_S        10    // cada coleira tem 10 s
#define TDMA_MARGEM_S        2     // transmite 2 s depois do inicio da janela
#define TDMA_ANTECEDENCIA_S  90    // acorda 90 s antes da janela para pegar a hora
#define TDMA_ESPERA_MAX_S    (TDMA_ANTECEDENCIA_S + 200)  // espera no maximo isso
#define TDMA_FOLGA_SEM_CALIBRAR 10  // relogio ainda nao medido: acorda 1/10 do sono mais cedo
#define TDMA_FATOR_MIN       0.80f  // erro do relogio aceito: de -20%...
#define TDMA_FATOR_MAX       1.20f  // ...ate +20%
#define TDMA_SONO_MIN_S      30    // nunca dorme menos que isso
#define TDMA_MAX_COLEIRAS    (TDMA_CICLO_S / TDMA_JANELA_S)  // 90

static const uint32_t TDMA_CICLO_MS = (uint32_t)TDMA_CICLO_S * 1000UL;
static const uint32_t TDMA_DIA_MS   = 86400UL * 1000UL;

// Momento de transmitir dentro do ciclo, em ms (coleira 1 = 2000 ms)
inline uint32_t tdmaAlvoNoCicloMs(int numero) {
  return ((uint32_t)(numero - 1) * TDMA_JANELA_S + TDMA_MARGEM_S) * 1000UL;
}

// Quantos ms faltam, a partir de msDoDia (hora do GPS), ate o proximo
// momento de transmitir desta coleira. Resultado entre 0 e 899.999 ms.
inline uint32_t tdmaFaltaMs(uint32_t msDoDia, int numero) {
  uint32_t pos = (msDoDia % TDMA_DIA_MS) % TDMA_CICLO_MS;
  uint32_t alvo = tdmaAlvoNoCicloMs(numero);
  return (alvo + TDMA_CICLO_MS - pos) % TDMA_CICLO_MS;
}

// Decide quanto esperar antes de transmitir (0 = transmitir agora).
//   primeiroBoot: ligou ou apertou EN (nao acordou do sono)
//   temHora:      o GPS deu a hora
inline uint32_t tdmaEsperaAntesDeTransmitirMs(bool primeiroBoot, bool temHora,
                                              uint32_t msDoDia, int numero) {
  if (primeiroBoot || !temHora) {
    return 0;  // teste no EN ou sem hora: transmite logo (como na v3.0)
  }
  uint32_t falta = tdmaFaltaMs(msDoDia, numero);
  if (falta <= (uint32_t)TDMA_ESPERA_MAX_S * 1000UL) {
    return falta;  // a janela esta perto: espera por ela
  }
  // A janela ja passou (acordou atrasado): transmite agora para nao perder
  // a posicao. Isso so acontece se o GPS demorou muito ou o relogio errou.
  return 0;
}

// Quanto da espera pode ser feita em light sleep. O relogio interno erra
// alguns % dormindo, entao dorme so 90% da espera (menos 3 s) e depois
// acerta a hora de novo pelo GPS, acordado, antes de transmitir.
inline uint32_t tdmaLightSleepMs(uint32_t esperaMs) {
  if (esperaMs <= 5000UL) return 0;
  uint32_t ms = esperaMs / 10UL * 9UL;
  return ms > 3000UL ? ms - 3000UL : 0;
}

// Quantos segundos dormir depois de transmitir.
//   temHora:          o GPS deu a hora
//   msDoDiaAgora:     hora do GPS AGORA (ja somado o tempo desde a leitura)
//   acordadoMs:       quanto tempo a coleira ficou acordada neste ciclo
//   relogioCalibrado: o erro do relogio interno ja foi medido (depois do
//                     primeiro ciclo). Se nao, acorda 1/10 do sono mais cedo.
inline uint32_t tdmaDormirS(bool temHora, uint32_t msDoDiaAgora, int numero,
                            uint32_t acordadoMs, bool relogioCalibrado = true) {
  if (!temHora) {
    // Sem hora: mantem o ritmo de 15 min (como na v3.0)
    uint32_t acordadoS = acordadoMs / 1000UL;
    if (acordadoS + TDMA_SONO_MIN_S >= TDMA_CICLO_S) return TDMA_SONO_MIN_S;
    return TDMA_CICLO_S - acordadoS;
  }
  // Acorda TDMA_ANTECEDENCIA_S antes da proxima janela
  uint32_t faltaS = tdmaFaltaMs(msDoDiaAgora, numero) / 1000UL;
  uint32_t antes = TDMA_ANTECEDENCIA_S + (relogioCalibrado ? 0 : faltaS / TDMA_FOLGA_SEM_CALIBRAR);
  if (faltaS < antes + TDMA_SONO_MIN_S) {
    faltaS += TDMA_CICLO_S;  // janela muito perto: fica para o ciclo seguinte
    antes = TDMA_ANTECEDENCIA_S + (relogioCalibrado ? 0 : faltaS / TDMA_FOLGA_SEM_CALIBRAR);
  }
  return faltaS - antes;
}

// ---------------------------------------------------------------------
// Correcao do erro do relogio interno (fator = quanto o sono real dura
// em relacao ao programado; 1.0 = relogio perfeito).
// ---------------------------------------------------------------------

// A medida do ultimo sono e confiavel? (usada para saber se o relogio ja foi medido)
inline bool tdmaMedidaValida(uint32_t programadoS, uint32_t msDormiu, uint32_t msAcordou) {
  if (programadoS < TDMA_SONO_MIN_S) return false;
  uint32_t realMs = (msAcordou + TDMA_DIA_MS - msDormiu) % TDMA_DIA_MS;
  float medido = (float)realMs / ((float)programadoS * 1000.0f);
  return medido >= TDMA_FATOR_MIN && medido <= TDMA_FATOR_MAX;
}

// Atualiza o fator com a medida do ultimo sono:
//   programadoS: quanto foi programado para dormir
//   msDormiu:    hora do GPS quando foi dormir
//   msAcordou:   hora do GPS quando acordou
//   jaCalibrado: ja tinha uma medida antes (se nao, usa esta direto)
inline float tdmaAtualizarFator(float fator, uint32_t programadoS,
                                uint32_t msDormiu, uint32_t msAcordou,
                                bool jaCalibrado = true) {
  if (fator < TDMA_FATOR_MIN || fator > TDMA_FATOR_MAX) fator = 1.0f;
  if (!tdmaMedidaValida(programadoS, msDormiu, msAcordou)) return fator;  // medida estranha
  uint32_t realMs = (msAcordou + TDMA_DIA_MS - msDormiu) % TDMA_DIA_MS;
  float medido = (float)realMs / ((float)programadoS * 1000.0f);
  if (!jaCalibrado) return medido;      // primeira medida: usa direto
  return 0.5f * fator + 0.5f * medido;  // depois: media, nao pula com uma medida ruim
}

// Quanto programar no timer para o sono REAL durar "desejadoS"
inline uint32_t tdmaProgramarSonoS(uint32_t desejadoS, float fator) {
  if (fator < TDMA_FATOR_MIN || fator > TDMA_FATOR_MAX) fator = 1.0f;
  uint32_t s = (uint32_t)((float)desejadoS / fator + 0.5f);
  return s < TDMA_SONO_MIN_S ? TDMA_SONO_MIN_S : s;
}
