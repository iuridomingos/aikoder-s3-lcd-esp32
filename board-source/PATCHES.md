# Alterações necessárias no xiaozhi-esp32 original

Além de adicionar `aikoder-s3-lcd/` em `main/boards/`, são precisas estas
pequenas mudanças no projeto original:

## 1. `main/Kconfig.projbuild`

Dentro do bloco `choice BOARD_TYPE`, adicione:

```kconfig
    config BOARD_TYPE_AIKODER_S3_LCD
        bool "AiKoder S3 LCD (ESP32-S3 + JD9853)"
        depends on IDF_TARGET_ESP32S3
```

## 2. `main/CMakeLists.txt`

Dentro da cadeia `elseif(CONFIG_BOARD_TYPE_...)`, adicione:

```cmake
elseif(CONFIG_BOARD_TYPE_AIKODER_S3_LCD)
    set(BOARD_TYPE "aikoder-s3-lcd")
    set(BUILTIN_TEXT_FONT font_puhui_basic_20_4)
    set(BUILTIN_ICON_FONT font_awesome_20_4)
    set(DEFAULT_EMOJI_COLLECTION twemoji_32)
```

Nenhuma alteração em `PRIV_REQUIRES` é necessária — o ES8311 já é compilado
globalmente pelo projeto (diferente do VB6824 usado no outro aparelho, que
exigia um componente próprio).

## 3. `main/audio/audio_codec.h` e `main/audio/audio_codec.cc`

Para o rosto animado mover a boca em sincronia real com o áudio, a classe
base `AudioCodec` (usada por todo codec do projeto, incluindo o ES8311)
ganhou um hook opcional de "nível de áudio":

**`audio_codec.h`** — dentro da classe `AudioCodec`:
```cpp
    // Optional hook: called from OutputData() with the mean amplitude
    // (0.0-1.0) of each block actually sent to the speaker. Used to drive
    // mouth lip-sync animations off the real audio signal.
    void SetAudioLevelCallback(std::function<void(float)> callback) {
        on_audio_level_ = callback;
    }
```
E no bloco `protected:`, adicione o membro:
```cpp
    std::function<void(float)> on_audio_level_;
```

**`audio_codec.cc`** — em `AudioCodec::OutputData()`:
```cpp
void AudioCodec::OutputData(std::vector<int16_t>& data) {
    if (on_audio_level_) {
        int64_t sum = 0;
        for (int16_t sample : data) {
            sum += sample < 0 ? -sample : sample;
        }
        float mean_abs = data.empty() ? 0.0f : (float)sum / data.size();
        on_audio_level_(mean_abs / 32768.0f);
    }
    Write(data.data(), data.size());
}
```

Essa mudança é central (afeta a classe base), mas é **opt-in**: nenhum outro
board é afetado a menos que chame `SetAudioLevelCallback`.

## 4. `sdkconfig` (via `idf.py menuconfig` ou editando direto)

```
CONFIG_BOARD_TYPE_AIKODER_S3_LCD=y
CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y
CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions/v2/16m.csv"

# O chip tem PSRAM Quad (não Octal) — o padrão do ESP-IDF para S3 é Octal,
# e usar o modo errado trava o boot com "PSRAM chip is not connected".
CONFIG_SPIRAM_MODE_QUAD=y

# Wake-word "Sophia" (nativo do ESP-SR, roda no próprio ESP32-S3 já que
# este aparelho TEM PSRAM — ao contrário do Xiaotu C3).
CONFIG_SR_WN_WN9_SOPHIA_TTS=y
```

Detalhes e o "porquê" de cada mudança estão em
[`../docs/CONSTRUCAO-COMPLETA.md`](../docs/CONSTRUCAO-COMPLETA.md).
