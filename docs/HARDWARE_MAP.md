# Xiaozhi ESP32-S3 (clone "AiKoder S3 LCD") — Mapa de Hardware

Pinout confirmado pelo próprio fabricante (usuário GitHub **GM050**, postado em
resposta a uma discussão pública sobre este aparelho) e validado por testes
reais no dispositivo. Ao contrário do outro aparelho deste tipo que compramos
(o Xiaotu ESP32-C3), aqui não foi preciso engenharia reversa por disassembly —
o fabricante publicou o `board_config.h` original completo.

## Núcleo
| Item | Valor |
|------|-------|
| MCU | ESP32-S3 (QFN56) rev v0.2, dual-core 240MHz |
| PSRAM | 2 MB embarcada, modo **Quad** (não Octal — ver nota abaixo) |
| USB | USB-Serial/JTAG nativo (USB-C direto no chip) |
| Flash | 16 MB, Boya (0x68 / 0x4018) |
| Firmware de fábrica | xiaozhi-esp32, board `aikoder-s3-lcd`, ESP-IDF v5.4.1-dirty |
| ESP-IDF do firmware limpo | v5.5.4 |
| MAC | 28:37:2f:f8:3e:f4 |

## Display — JD9853 (SPI) — CONFIRMADO, funcionando
Mesmo chip controlador de display do outro aparelho (Xiaotu C3); o driver
`esp_lcd_jd9853` é reaproveitável entre os dois projetos.

| Sinal | GPIO |
|-------|------|
| MOSI (SDA) | **GPIO17** |
| SCLK (SCL) | **GPIO18** |
| CS | **GPIO21** |
| DC | **GPIO16** |
| RESET | **GPIO15** |
| Backlight (PWM) | **GPIO13** |

Parâmetros do painel:
- Clock SPI: **40 MHz** ; SPI host: SPI2 ; mode 0 ; lcd_cmd_bits=8 ; lcd_param_bits=8
- Cor: **RGB565** (16 bpp) ; ordem RGB ; `invert_color = true`
- Resolução: **240 x 296 (retrato)** — a caixa deste aparelho é mais alta
  que larga (diferente do Xiaotu C3, que é paisagem)
- `swap_xy = false`, `mirror_x = false`, `mirror_y = false`
- `set_gap`: **não é necessário** — diferente do outro aparelho, aqui a
  resolução do painel já bate com a RAM do controlador, sem sobra visível

## Áudio — codec ES8311 (padrão I2S+I2C) — CONFIRMADO, funcionando (mic + alto-falante)
Ao contrário do Xiaotu C3 (que usa um módulo de voz separado VB6824 por UART),
este aparelho usa o **ES8311**, um codec de áudio I2S padrão já suportado
nativamente pelo xiaozhi-esp32 (`Es8311AudioCodec`), sem driver customizado.

**Barramento I2C (controle):**
| Sinal | GPIO |
|-------|------|
| SDA | **GPIO2** |
| SCL | **GPIO1** |
| Endereço | 0x18 |

**Barramento I2S (áudio):**
| Sinal | GPIO |
|-------|------|
| MCLK | **GPIO4** |
| WS (LRCK) | **GPIO6** |
| BCLK | **GPIO8** |
| DIN (do mic) | **GPIO7** |
| DOUT (pro alto-falante) | **GPIO5** |
| PA (amplificador) | **GPIO9** |

## Wake-word — "Sophia" (WakeNet nativo ESP-SR)
Diferente do Xiaotu C3 (sem PSRAM, onde uma wake-word customizada travava por
um bug da própria Espressif ao tentar alocar em PSRAM inexistente), este
aparelho **tem PSRAM**, então o WakeNet roda 100% no próprio ESP32-S3, sem
depender de módulo externo. Basta trocar a opção no Kconfig
(`CONFIG_SR_WN_WN9_SOPHIA_TTS=y`) — nenhum workaround necessário.

## Botões — CONFIRMADO E TESTADO
| GPIO | Função no nosso firmware |
|------|---------------------------|
| **GPIO0** | Clique = abre/fecha o microfone (escuta) · Segurar = modo de configuração Wi-Fi |
| **GPIO48** | Botão de energia física: clique = acorda o timer de economia · Segurar = **desliga** |

## Energia — self-latch (liga/desliga)
| Sinal | GPIO |
|-------|------|
| Botão físico de energia (detecção) | **GPIO48** |
| Auto-retenção de energia ("power hold") | **GPIO40** |
| Detecção de carga da bateria | **GPIO10** |
| Detecção de "carregando" | **GPIO39** |

O circuito é auto-retido: ao ligar, o firmware precisa colocar o GPIO40 em
nível alto rapidamente para manter a alimentação; ao apagar (toque longo no
botão ou timeout de inatividade — 5 minutos parado), o firmware coloca o
GPIO40 em nível baixo e a placa desliga de verdade (não é só sleep).

⚠️ **Nota importante:** o GPIO40 **não está no domínio RTC** do ESP32-S3
(diferente de placas onde o pino de retenção de energia é RTC-capable).
Usar `rtc_gpio_*()` nesse pino falha silenciosamente (`RTCIO number error`
no log, sem crash) e a retenção nunca é aplicada de verdade. É preciso usar
as funções `gpio_*()` normais.

## PSRAM — modo Quad, não Octal
O `idf.py set-target esp32s3` no ESP-IDF assume por padrão **PSRAM Octal**,
que é o mais comum em módulos WROOM-1/N16R8 etc. Este chip específico
(`ESP32-S3 QFN56 rev v0.2, Embedded PSRAM 2MB (AP_3v3)`) usa **PSRAM Quad**.
Usar o modo errado trava o boot logo no início com:
```
E (34) octal_psram: PSRAM chip is not connected, or wrong PSRAM line mode
E cpu_start: Failed to init external RAM!
```
Corrigido com `CONFIG_SPIRAM_MODE_QUAD=y` no lugar de `CONFIG_SPIRAM_MODE_OCT`.

## GPIOs — resumo de ocupação (FINAL)
| GPIO | Função |
|------|--------|
| 0 | Botão (escuta / config Wi-Fi) |
| 1 | ES8311 I2C SCL |
| 2 | ES8311 I2C SDA |
| 4 | ES8311 I2S MCLK |
| 5 | ES8311 I2S DOUT (alto-falante) |
| 6 | ES8311 I2S WS |
| 7 | ES8311 I2S DIN (microfone) |
| 8 | ES8311 I2S BCLK |
| 9 | ES8311 PA (amplificador) |
| 10 | Bateria — detecção de nível |
| 13 | Display — Backlight (PWM) |
| 15 | Display — RESET |
| 16 | Display — DC |
| 17 | Display — MOSI |
| 18 | Display — SCLK |
| 21 | Display — CS |
| 39 | Bateria — detecção de carga |
| 40 | Retenção de energia (self-latch) |
| 48 | Botão de energia física |

## Backups
Backup completo de 16MB da flash original feito antes de qualquer gravação:
```
python -m esptool --chip esp32s3 --port COM10 --baud 921600 read-flash 0x0 0x1000000 full_backup_16MB.bin
```
