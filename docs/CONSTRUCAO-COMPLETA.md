# AiKoder S3 LCD — a história completa

Este é o segundo aparelho "Xiaozhi clone" que decifrei, comprado na mesma loja
da AliExpress que o [Xiaotu ESP32-C3](https://github.com/iuridomingos/xiaotu-esp32-c3)
(meu primeiro projeto do tipo). Este aqui é uma placa diferente — **AiKoder S3
LCD**, baseada em ESP32-S3 com PSRAM — e veio com o mesmo problema: firmware
Xiaozhi modificado, travado, sem OTA, sem código aberto.

## 1. Ponto de partida: uma discussão que eu mesmo abri

Diferente do Xiaotu C3 (onde tive que fazer engenharia reversa completa via
disassembly RISC-V), aqui o processo começou de um jeito mais favorável: eu
já tinha aberto uma [discussão pública no repositório oficial do
xiaozhi-esp32](https://github.com/78/xiaozhi-esp32/discussions/1371)
tentando decifrar esse aparelho, e na época só tinha conseguido fazer o
**display** funcionar.

Nessa mesma discussão, o próprio **fabricante do produto** (usuário GitHub
`GM050`) apareceu e postou o `board_config.h` original completo — pinout
de display, áudio, botões, energia, cartão SD, tudo. Isso pulou a etapa mais
trabalhosa do projeto anterior (extrair strings do firmware, fazer
disassembly RISC-V pra achar GPIOs).

## 2. Identificação do hardware

```
python -m esptool --chip esp32s3 --port COM10 flash-id
```
```
Chip type:          ESP32-S3 (QFN56) (revision v0.2)
Features:           Wi-Fi, BT 5 (LE), Dual Core + LP Core, 240MHz,
                     Embedded PSRAM 2MB (AP_3v3)
MAC:                28:37:2f:f8:3e:f4
Detected flash size: 16MB
```

Diferente do Xiaotu C3 (sem PSRAM), este aparelho **tem 2MB de PSRAM** — o
que muda bastante o que é viável fazer (wake-word customizada, rosto animado
com muitos widgets, tudo fica mais simples com mais RAM disponível).

Fiz um backup completo da flash de fábrica antes de mexer em qualquer coisa:
```
python -m esptool --chip esp32s3 --port COM10 --baud 921600 read-flash 0x0 0x1000000 full_backup_16MB.bin
```

## 3. Montando a board customizada

Com o pinout do fabricante em mãos, criei `main/boards/aikoder-s3-lcd/` no
projeto [xiaozhi-esp32](https://github.com/78/xiaozhi-esp32) oficial,
reaproveitando:
- O driver de display `esp_lcd_jd9853` (mesmo chip controlador do Xiaotu C3)
- O codec `Es8311AudioCodec`, já nativo do projeto (o ES8311 é um codec I2S
  padrão — bem mais simples que o VB6824 por UART do outro aparelho, que
  precisou de driver customizado inteiro)

Registrei a board em `Kconfig.projbuild` e `CMakeLists.txt`, apontei o
target pra `esp32s3` e mandei buildar. **Primeira compilação, zero erros.**

## 4. Primeira gravação: PSRAM travando o boot

A primeira gravação não passou do boot:
```
E (34) octal_psram: PSRAM chip is not connected, or wrong PSRAM line mode
E cpu_start: Failed to init external RAM!
abort() was called at PC 0x420046c3 on core 0
```

O `idf.py set-target esp32s3` assume por padrão que a PSRAM é **Octal**
(o mais comum em módulos WROOM-1/N16R8). Mas esse chip específico
(`Embedded PSRAM 2MB (AP_3v3)`) usa modo **Quad**. Troquei
`CONFIG_SPIRAM_MODE_OCT` por `CONFIG_SPIRAM_MODE_QUAD=y` no sdkconfig e
regravei — boot limpo, PSRAM detectada:
```
I (35) esp_psram: Found 2MB PSRAM device
I (35) esp_psram: Speed: 80MHz
```

## 5. Display, áudio, Wi-Fi — tudo funcionando de primeira

Com a PSRAM corrigida, o log de boot mostrou tudo funcionando junto, sem
nenhum outro ajuste:
- Display JD9853 inicializado, backlight em 75%
- ES8311 com canais duplex criados (mic + alto-falante)
- Wi-Fi conectando, MQTT conectando no servidor Xiaozhi
- **WakeNet nativo carregado** (`wn9_nihaoxiaozhi_tts`) — e funcionando de
  verdade, porque ao contrário do Xiaotu C3 este aparelho TEM PSRAM (é
  justamente a falta de PSRAM que travava a wake-word customizada no outro
  projeto, por um bug da própria Espressif)

## 6. Orientação da tela: retrato, não paisagem

Ao ligar, a tela mostrava a interface toda rotacionada — texto de status
("待命"/standby) e ícones aparecendo verticalmente, na lateral direita,
em vez de no topo. O motivo: copiei sem pensar as configurações de rotação
"paisagem" do outro aparelho (Xiaotu C3, que é uma caixa larga), mas o
**AiKoder S3 é uma caixa mais alta que larga** (retrato). Troquei
`DISPLAY_WIDTH`/`DISPLAY_HEIGHT` de 296x240 para **240x296** e zerei os
flags de mirror/swap — resolvido.

## 7. Faixa azul residual no topo da tela

Depois de corrigir a rotação, sobrou uma faixa horizontal com um padrão
gráfico estranho bem no topo da tela, por baixo da barra de status. A
suspeita inicial (baseada na experiência do Xiaotu C3) foi de que a RAM do
controlador JD9853 era maior que a resolução do painel e sobrava uma faixa
não coberta pelo nosso framebuffer (`esp_lcd_panel_set_gap`). Testei com um
gap de 24 linhas — a faixa só mudou de lugar (foi pro topo em vez do
rodapé). Tirei o `set_gap` completamente: **o problema não existia neste
painel** — resolvido sem gap nenhum. Diferente do Xiaotu C3, este display
não tem sobra de GRAM.

## 8. Wake-word "Sophia"

Como este aparelho tem PSRAM, trocar a wake-word é trivial — é só escolher
outro modelo pré-treinado do ESP-SR no Kconfig, sem workaround nenhum
(compare com a saga do "Hi,乐鑫" no Xiaotu C3, que travava por um bug de
biblioteca fechada da Espressif por falta de PSRAM):
```
CONFIG_SR_WN_WN9_SOPHIA_TTS=y
```
Log de boot confirmando:
```
I (11074) AfeWakeWord: Model 0: wn9_sophia_tts
MC Quantized wakenet9: wakenet9l_tts1h8v2_Sophia_3_0.647_0.649, ...
```

## 9. Auto-desligamento provando que o power management funciona

Durante os testes, o aparelho "sumiu" da porta serial duas vezes, com a tela
apagada. A princípio pareceu um bug — mas na verdade era o `PowerSaveTimer`
fazendo exatamente o que devia: depois de ~5 minutos parado (enquanto eu
ficava compilando/gravando), o firmware desligava a placa de verdade via o
pino de auto-retenção de energia (GPIO40 em nível baixo).

Isso só passou a acontecer depois de um ajuste: inicialmente eu tinha escrito
o código de retenção de energia usando `rtc_gpio_*()` (funções de GPIO do
domínio RTC), copiado do padrão de outro board de referência. Só que
**GPIO40 não é RTC-capable no ESP32-S3** — as chamadas falhavam
silenciosamente (`E RTCIO: rtc_gpio_init(49): RTCIO number error`, sem
crashar) e a retenção nunca era aplicada de verdade. Troquei para as funções
`gpio_*()` normais — e aí sim o desligamento passou a funcionar de verdade
(o que inicialmente pareceu um "bug" era, na verdade, a prova de que o fix
funcionou).

## 10. Rosto animado — portando do Xiaotu C3

Depois de tudo estável, portei o **rosto de robô animado** (21 expressões,
piscar, olhar ao redor, boca com lip-sync por amplitude de áudio) que já
tinha desenvolvido para o Xiaotu C3. Duas adaptações principais:

**a) Retrato em vez de paisagem.** O desenho original foi calibrado para uma
tela 296×240 (paisagem), com centro em (148,120). A tela do AiKoder S3 é
240×296 (retrato). Como todas as coordenadas do desenho são absolutas (por
causa de como o LVGL desenha linhas), recalculei o centro para (120,148) e
apliquei o deslocamento correspondente (x−28, y+28) em toda coordenada
absoluta do arquivo — sobrancelhas, boca, olhos fechados, corações,
bochechas etc. — preservando exatamente a mesma geometria relativa do
desenho original.

**b) Sincronia de áudio genérica.** O lip-sync do Xiaotu C3 usava um método
`SetAudioLevelCallback` que só existia na classe customizada `VbAudioCodec`
(específica do módulo de voz VB6824). Este aparelho usa `Es8311AudioCodec`,
a classe padrão do projeto. Em vez de duplicar a lógica, movi o hook de
"nível de áudio" pra classe-base `AudioCodec` (em `OutputData()`, chamado
por todo codec do projeto antes de `Write()`) — assim qualquer board pode
ligar o rosto animado num codec de áudio padrão, não só no VB6824.

Resultado: rosto funcionando de primeira depois do ajuste de coordenadas,
sem crashes, sem precisar aumentar pool de memória do LVGL (diferente do
Xiaotu C3 — aqui a PSRAM já cobre isso automaticamente via `malloc` padrão).

## Resultado final

- ✅ Display com **rosto de robô animado** (21 expressões, piscar, olhar ao
  redor, boca com lip-sync real por amplitude de áudio), em modo retrato
- ✅ Microfone e alto-falante funcionando (ES8311)
- ✅ Wake-word por voz ("Sophia"), rodando no próprio ESP32-S3 (WakeNet)
- ✅ Wi-Fi + nuvem (conversa com IA)
- ✅ Botão de escuta + botão de energia física (liga/desliga real, não sleep)
- ✅ **Atualização OTA** — o firmware original não tinha nenhuma

## Atualizações posteriores

Depois da primeira versão funcional, o rosto animado recebeu um redesenho
visual (portado do mesmo trabalho feito no Xiaotu C3 e no Xingzhi Cube):

- **Olhos estilo "sólido"**: preenchidos, com um brilho (glint) centralizado,
  em vez do anel + pupila original.
- **Óculos novos** (expressão Cool): 2 lentes arredondadas + ponte + hastes,
  em vez de uma barra única.
- **Expressão Loving sem coração**: o coração geométrico (2 bolinhas +
  losango) foi trocado por olhos na cor rosa — o widget rotacionado usado
  pro coração se mostrou instável em testes no Xiaotu C3 (mesmo código,
  removido de todos os aparelhos por consistência e segurança).
- **Tema claro/escuro em tempo real**: `SetTheme(Theme*)` recolore os
  widgets do rosto já existentes sem recriar nada — acionável por voz via
  a ferramenta MCP `self.screen.set_theme` ("muda pro modo escuro/claro").
