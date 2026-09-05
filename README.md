🐂 BoviGuard

Sistema de Baixo Custo de Monitoramento e Geofencing para Bovinos Baseado em Redes LoRa

O BoviGuard é um projeto de Internet das Coisas (IoT) desenvolvido para auxiliar pequenos e médios produtores rurais no monitoramento, localização e segurança de rebanhos bovinos.

A solução utiliza coleiras inteligentes equipadas com GPS e comunicação LoRa, permitindo o acompanhamento da localização dos animais mesmo em regiões com pouca ou nenhuma cobertura de redes móveis. Os dados são encaminhados para um Gateway LoRa, que os disponibiliza para uma plataforma de monitoramento em nuvem.

---

📌 Sobre o projeto

O projeto foi proposto no âmbito do Espaço CRIA da Escola Técnica Estadual Francisco de Matos Sobrinho, em Bom Conselho — PE, tendo como foco a aplicação de tecnologia para enfrentar problemas presentes na bacia leiteira da região.

Entre os principais desafios identificados estão:

- 🐄 Abigeato (furto de animais);
- 📍 Dificuldade no monitoramento georreferenciado do rebanho;
- 🌱 Dificuldade no gerenciamento das áreas de pastagem;
- 📡 Ausência de cobertura de redes móveis em áreas rurais afastadas;
- 💰 Alto custo de soluções comerciais baseadas em satélite ou redes 3G/4G.

O BoviGuard busca oferecer uma alternativa de baixo custo, baixo consumo energético e independente de operadoras de telefonia, utilizando uma rede privada baseada em LoRa.

---

🎯 Objetivos

Objetivo geral

Desenvolver e validar um protótipo funcional de sistema de geolocalização e segurança bovina utilizando redes IoT/LoRa, integrando programação, eletrônica aplicada, cultura maker e sistemas embarcados.

Objetivos específicos

- Desenvolver coleiras inteligentes utilizando microcontroladores de baixo consumo;
- Integrar GPS e transceptores LoRa às coleiras;
- Implementar um algoritmo de geofencing (cerca virtual);
- Desenvolver um Dashboard para acompanhamento do rebanho;
- Permitir a visualização da localização dos animais;
- Gerar alertas automáticos quando um animal ultrapassar os limites definidos;
- Capacitar estudantes em programação, IoT, redes sem fio e prototipagem física.

---

⚙️ Como funciona?

O funcionamento do BoviGuard pode ser dividido em quatro etapas principais:

┌─────────────────────┐
│ 🐄 Coleira BoviGuard │
│                     │
│ GPS + ESP32 + LoRa  │
└──────────┬──────────┘
           │
           │ Comunicação LoRa
           ▼
┌─────────────────────┐
│ 📡 Gateway LoRa     │
│                     │
│ Raspberry Pi + HAT  │
└──────────┬──────────┘
           │
           │ MQTT
           ▼
┌─────────────────────┐
│ ☁️ Plataforma Cloud │
│                     │
│ Broker MQTT         │
│ + Dashboard         │
└──────────┬──────────┘
           │
           ▼
┌─────────────────────┐
│ 👨‍🌾 Produtor Rural  │
│                     │
│ Mapa + Alertas      │
└─────────────────────┘

1. 📍 Coleta da localização

O GPS instalado na coleira captura as coordenadas de latitude e longitude do bovino.

No ciclo proposto, a localização é obtida aproximadamente a cada 10 minutos, reduzindo o consumo de energia.

2. 📡 Comunicação LoRa

As coordenadas são transmitidas através da tecnologia LoRa (Long Range) até o Gateway instalado na propriedade.

A proposta estima um alcance prático de aproximadamente 5 a 8 km em áreas rurais, dependendo das condições topográficas.

3. ☁️ Processamento e armazenamento

O Gateway concentra os dados recebidos e os encaminha para um broker MQTT, utilizando Wi-Fi ou 4G/LTE como conexão de uplink.

O projeto prevê o uso do HiveMQ Cloud ou Mosquitto como broker MQTT.

4. 🗺️ Dashboard e alertas

Os dados são apresentados em um Dashboard, permitindo ao produtor visualizar a localização dos animais e acompanhar possíveis movimentações fora do perímetro estabelecido.

---

🚨 Geofencing

O geofencing é um dos principais recursos do BoviGuard.

Ele consiste na criação de uma cerca virtual, representada por um polígono definido pelas coordenadas dos limites da propriedade.

          Limite da propriedade
       ┌────────────────────────┐
       │                        │
       │     🐄                │
       │                        │
       │            🐄          │
       │                        │
       │                   🐄   │ ← Dentro
       └────────────────────────┘

                    🐄
                    ↑
                  FORA
                    │
               🚨 ALERTA

O sistema verifica se a coordenada recebida está dentro ou fora do polígono:

DENTRO → posição registrada normalmente.

FORA → sistema dispara um alerta para o produtor.

Para reduzir falsos alertas causados por oscilações do GPS, a proposta utiliza:

- Tolerância de aproximadamente ±5 metros;
- Histerese;
- Alerta somente após o animal permanecer fora do perímetro por mais de duas leituras.

---

🔧 Hardware

Coleira inteligente

Componente| Especificação
🧠 Microcontrolador| ESP32-WROOM-32D
📍 GPS| NEO-M8N (u-blox)
📡 LoRa| SX1276 (Semtech)
🔋 Bateria| LiPo 3,7 V — 2000 mAh
🖨️ Gabinete| PETG com impressão 3D
💧 Proteção| IP65
⚡ Consumo médio estimado| ~5 mA
🔋 Autonomia estimada| 15–20 dias

As coleiras utilizam deep sleep no ESP32 para reduzir o consumo energético.

Gateway

O Gateway proposto utiliza:

- Raspberry Pi 4B;
- HAT LoRa Dragino LPS8;
- Antenas Omni de 5 dBi;
- Antena direcional de 8 dBi;
- Wi-Fi como conexão principal;
- Modem 4G/LTE como contingência;
- MQTT para comunicação com a nuvem.

---

💻 Software

O ecossistema de software previsto inclui:

Tecnologia| Função
Arduino IDE| Desenvolvimento do firmware
ESP32| Controle da coleira
MQTT| Comunicação dos dados
HiveMQ Cloud| Broker MQTT
Mosquitto| Alternativa de broker MQTT
ThingsBoard| Dashboard IoT
Node-RED| Alternativa para desenvolvimento da interface
Wokwi / Tinkercad| Simulação e prototipagem inicial
CAD| Modelagem dos gabinetes
KiCad| Esquemáticos dos circuitos

O projeto prioriza ferramentas de código aberto e serviços com camadas gratuitas para reduzir os custos de implementação.

---

🔋 Eficiência energética

Um dos objetivos do BoviGuard é manter o consumo energético das coleiras o mais baixo possível.

O ESP32 pode permanecer em Deep Sleep, sendo ativado periodicamente para:

1. Ativar o GPS;
2. Obter as coordenadas;
3. Transmitir os dados via LoRa;
4. Retornar ao modo de baixo consumo.

A estimativa apresentada na proposta considera um consumo médio de aproximadamente 5 mA, resultando em cerca de 16–17 dias de autonomia para uma bateria de 2000 mAh.

---

📊 Indicadores de sucesso

O projeto estabelece as seguintes metas:

Indicador| Meta
🔋 Autonomia da bateria| ≥ 15 dias
📍 Precisão do GPS| ± 2,5 m
📡 Alcance LoRa| ≥ 5 km
🚨 Acurácia do geofencing| > 95%
🖥️ Uptime do sistema| ≥ 99%
👨‍🌾 Satisfação do produtor| ≥ 4/5
✅ Conclusão do projeto| 100%

---

🧪 Testes de campo

A validação será realizada em uma propriedade rural parceira no entorno de Bom Conselho — PE.

Serão avaliados:

- Alcance real da comunicação LoRa;
- Influência da topografia;
- Zonas de sombra de sinal;
- Precisão do georreferenciamento;
- Comportamento físico das coleiras;
- Eficiência dos alertas de fuga;
- Diferentes distâncias do Gateway;
- Diferentes horários;
- Condições climáticas variadas.

---

📅 Cronograma

O desenvolvimento está planejado para 6 meses:

Mês| Etapa
1| Planejamento, seleção e nivelamento
2| Prototipagem das coleiras
3| Gateway e infraestrutura de rede
4| Dashboard e gabinetes físicos
5| Testes de campo e validação
6| Disseminação, relatórios e encerramento

---

📁 Estrutura do repositório

A estrutura sugerida para este repositório é:

BoviGuard/
│
├── firmware/
│   ├── coleira/
│   └── gateway/
│
├── hardware/
│   ├── esquematicos/
│   └── pcb/
│
├── modelos-3d/
│   ├── coleira/
│   └── gateway/
│
├── dashboard/
│
├── docs/
│   ├── guia-replicacao.md
│   ├── arquitetura.md
│   └── testes.md
│
├── testes/
│
├── imagens/
│
├── LICENSE
└── README.md

O repositório deverá concentrar o código-fonte do firmware, esquemáticos, arquivos 3D, documentação e guia de replicação, conforme previsto na estratégia de disseminação do projeto.

---

🔐 Segurança e privacidade

A proposta prevê:

- Comunicação de dados criptografada por TLS/SSL;
- Restrição de acesso ao Dashboard;
- Autenticação por senha;
- Armazenamento dos dados relacionado à propriedade do produtor;
- Ausência de coleta de dados pessoais, considerando os dados de localização dos animais.

---

🌱 Impactos esperados

💡 Inovação

- Desenvolvimento de pelo menos 3 coleiras inteligentes funcionais;
- Implementação de um Gateway LoRa;
- Criação de uma plataforma de monitoramento;
- Aplicação de geofencing para segurança do rebanho.

🎓 Educação

O projeto também possui finalidade educacional, capacitando estudantes em:

- Programação;
- Sistemas embarcados;
- IoT;
- Redes LoRa;
- Eletrônica;
- Modelagem e impressão 3D;
- Cultura Maker.

Além disso, os códigos e esquemáticos poderão servir como material didático para futuras turmas.

🐄 Impacto socioeconômico

O BoviGuard pretende contribuir para a mitigação do abigeato, oferecendo uma alternativa tecnológica de baixo custo e sem taxas mensais de conectividade celular, além de aproximar a escola da comunidade agrícola local.

---

🚀 Futuro do projeto

Após a validação do protótipo, o projeto poderá servir como base para:

- Replicação em outras propriedades rurais;
- Adaptação para diferentes tipos de rebanhos;
- Aprimoramento do sistema de monitoramento;
- Desenvolvimento de novas funcionalidades;
- Expansão para outras instituições de ensino;
- Criação de iniciativas de empreendedorismo tecnológico voltadas ao agronegócio.

---

📜 Licença

O projeto está previsto para ser disponibilizado sob a licença GNU General Public License v3.0 (GPL-3.0).

A licença permite:

- Uso para fins educacionais e comerciais;
- Modificação;
- Distribuição;
- Desenvolvimento de versões derivadas;

mantendo as condições estabelecidas pela GPL-3.0 e a atribuição aos autores do projeto.

---

🏫 Instituição

Escola Técnica Estadual Francisco de Matos Sobrinho

Projeto: BoviGuard

Tema: Agronegócios

Local: Bom Conselho — Pernambuco, Brasil

Coordenação Geral: Prof. Kledson Dário Gomes Silva

Desenvolvimento: Espaço CRIA — ETE Francisco de Matos Sobrinho

---

📌 Status

🟡 Em desenvolvimento

O BoviGuard encontra-se em fase de desenvolvimento e validação do protótipo. As funcionalidades e especificações apresentadas neste repositório poderão ser atualizadas conforme os resultados dos testes laboratoriais e de campo.

---

🐂 BoviGuard

Tecnologia para proteger o rebanho.
Inovação para fortalecer o campo

![Image Alt](https://github.com/boviguardcria-cmd/BoviGuard-Sistema-de-Baixo-Custo-de-Monitoramento-e-Geofencing-para-Bonivos-Baseado-em-Redes-LoRa/blob/main/WhatsApp%20Image%202026-09-05%20at%2009.13.04.jpeg?raw=true)
