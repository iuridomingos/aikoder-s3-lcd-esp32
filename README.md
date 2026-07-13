# AiKoder S3 LCD — de firmware travado a robô com rosto animado

Comprei este "assistente de voz IA" na AliExpress — mesma loja de um outro
aparelho parecido que já tinha decifrado ([Xiaotu ESP32-C3](https://github.com/iuridomingos/xiaotu-esp32-c3)),
mas esta é uma placa diferente, baseada em **ESP32-S3 com PSRAM**. Veio com
o mesmo problema: firmware Xiaozhi **modificado, desatualizado e travado** —
sem atualização (OTA), sem código aberto.

Eu mesmo já tinha aberto uma [discussão pública no repositório oficial do
xiaozhi-esp32](https://github.com/78/xiaozhi-esp32/discussions/1371) sobre
esse aparelho, mas na época só tinha conseguido fazer o display funcionar.
Este repositório é o resultado de terminar o trabalho: o firmware de fábrica
foi substituído pelo **[xiaozhi-esp32](https://github.com/78/xiaozhi-esp32)
oficial e open-source**, com **cada pedaço de hardware funcionando** — tela,
microfone, alto-falante, wake-word por voz ("Sophia"), Wi-Fi, liga/desliga
por toque no botão, atualização OTA (que o firmware original não tinha) e,
por cima disso, o mesmo **rosto de robô animado** (21 expressões, lip-sync
em tempo real) que já tinha desenvolvido para o outro aparelho, portado para
a tela em modo retrato deste.

<p align="center">
  <img src="docs/images/aparelho-finalizado.jpg" width="70%" alt="AiKoder S3 LCD finalizado, mostrando o rosto animado feliz">
</p>
<p align="center"><em>O rosto animado rodando no aparelho finalizado.</em></p>

## O que tem aqui

| Pasta | Conteúdo |
|---|---|
| [`docs/CONSTRUCAO-COMPLETA.md`](docs/CONSTRUCAO-COMPLETA.md) | A história completa, passo a passo: como o pinout foi obtido direto do fabricante, a saga da PSRAM Quad vs Octal, o ajuste de tela retrato, a wake-word "Sophia", e a adaptação do rosto animado do outro projeto (coordenadas + sincronia de áudio genérica). |
| [`docs/HARDWARE_MAP.md`](docs/HARDWARE_MAP.md) | Pinout completo (todos os GPIOs), chips identificados (ESP32-S3, display JD9853, codec ES8311), parâmetros do display. |
| [`firmware/`](firmware/) | **O firmware final, pronto pra gravar** — imagem única (`aikoder-s3-lcd-firmware-completo-16MB.bin`) + script de gravação (`flash.ps1`). |
| [`board-source/`](board-source/) | O código-fonte que escrevemos: a "board" customizada do xiaozhi-esp32 para este aparelho (display, botões, áudio, energia, rosto animado). |

## O aparelho

- **MCU**: ESP32-S3 (dual-core, 240MHz, **com PSRAM** — 2MB)
- **Flash**: 16 MB
- **Display**: JD9853 colorido via SPI, 240×296 (retrato)
- **Áudio**: codec **ES8311** via I2S — padrão, nativamente suportado pelo xiaozhi-esp32
- **Botão de escuta** + **botão de energia física** (liga/desliga real)

## Resultado final

- ✅ Display com **rosto de robô animado** (21 expressões emocionais, piscar, olhar ao redor, boca com lip-sync real por amplitude de áudio), em modo retrato
- ✅ Microfone e alto-falante funcionando (ES8311)
- ✅ Wake-word por voz ("Sophia"), rodando no próprio ESP32-S3
- ✅ Wi-Fi + nuvem (conversa com IA)
- ✅ Botão de escuta e liga/desliga por toque no botão de energia (desligamento real, não sleep)
- ✅ **Atualização OTA** — o firmware original não tinha nenhuma

## Como gravar no seu aparelho

```powershell
cd firmware
.\flash.ps1              # grava na COM10 (ou .\flash.ps1 -Port COM7)
```

Na primeira vez, conecte no hotspot Wi-Fi que o aparelho cria e configure sua rede.

## Como recompilar do zero

1. Clone o [xiaozhi-esp32](https://github.com/78/xiaozhi-esp32) oficial.
2. Copie o conteúdo de `board-source/aikoder-s3-lcd/` para `main/boards/aikoder-s3-lcd/` no clone.
3. Registre a board `aikoder-s3-lcd` no `main/Kconfig.projbuild` e `main/CMakeLists.txt`,
   e aplique o hook de sincronia de áudio em `main/audio/audio_codec.h`/`.cc`
   (veja `board-source/PATCHES.md` para o diff exato).
4. `idf.py set-target esp32s3 && idf.py build && idf.py -p COM10 flash`

## Créditos

- [xiaozhi-esp32](https://github.com/78/xiaozhi-esp32) — o firmware open-source por trás de tudo.
- [GM050](https://github.com/78/xiaozhi-esp32/discussions/1371) — fabricante do produto, que publicou o pinout original completo na discussão da comunidade.
