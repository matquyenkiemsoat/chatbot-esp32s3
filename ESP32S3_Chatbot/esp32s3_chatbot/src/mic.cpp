// ============================================================
//  mic.cpp — INMP441 qua I2S0, ghi WAV vào PSRAM
// ============================================================
#include "mic.h"
#include "config.h"
#include <driver/i2s.h>
#include <esp_heap_caps.h>

#define WAV_HEADER_SIZE 44
#define MAX_WAV_BYTES   (SAMPLE_RATE * RECORD_SECONDS * 2 + WAV_HEADER_SIZE)
// 16kHz × 4s × 2 bytes = 128KB — nằm gọn trong PSRAM

static uint8_t* _psram_buf = nullptr;
static size_t   _recorded  = 0;
static bool     _recording = false;

// ── WAV header writer ────────────────────────────────────
static void writeWavHeader(uint8_t* buf, uint32_t dataBytes) {
    uint32_t totalSize  = dataBytes + 36;
    uint32_t sampleRate = SAMPLE_RATE;
    uint32_t byteRate   = SAMPLE_RATE * 2;     // 16kHz × 16bit × 1ch
    uint16_t blockAlign = 2;
    uint16_t bitsPerSample = 16;
    uint16_t numChannels   = 1;
    uint16_t audioFormat   = 1;                // PCM

    memcpy(buf,      "RIFF", 4);
    memcpy(buf +  4, &totalSize,     4);
    memcpy(buf +  8, "WAVE",         4);
    memcpy(buf + 12, "fmt ",         4);
    uint32_t subchunk1 = 16;
    memcpy(buf + 16, &subchunk1,     4);
    memcpy(buf + 20, &audioFormat,   2);
    memcpy(buf + 22, &numChannels,   2);
    memcpy(buf + 24, &sampleRate,    4);
    memcpy(buf + 28, &byteRate,      4);
    memcpy(buf + 32, &blockAlign,    2);
    memcpy(buf + 34, &bitsPerSample, 2);
    memcpy(buf + 36, "data",         4);
    memcpy(buf + 40, &dataBytes,     4);
}

// ── Init I2S0 cho INMP441 ────────────────────────────────
bool mic_init() {
    i2s_config_t cfg = {
        .mode                 = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX),
        .sample_rate          = SAMPLE_RATE,
        .bits_per_sample      = I2S_BITS_PER_SAMPLE_32BIT,  // INMP441 output 32bit
        .channel_format       = I2S_CHANNEL_FMT_ONLY_LEFT,  // L/R pin → GND = Left
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .intr_alloc_flags     = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count        = 8,
        .dma_buf_len          = I2S_BUFFER_SIZE / 4,
        .use_apll             = false,
        .tx_desc_auto_clear   = false,
        .fixed_mclk           = 0
    };

    i2s_pin_config_t pins = {
        .mck_io_num   = I2S_PIN_NO_CHANGE,
        .bck_io_num   = MIC_SCK,
        .ws_io_num    = MIC_WS,
        .data_out_num = I2S_PIN_NO_CHANGE,
        .data_in_num  = MIC_SD
    };

    esp_err_t err = i2s_driver_install(I2S_MIC_PORT, &cfg, 0, NULL);
    if (err != ESP_OK) {
        Serial.printf("[MIC] i2s_driver_install failed: %s\n", esp_err_to_name(err));
        return false;
    }
    err = i2s_set_pin(I2S_MIC_PORT, &pins);
    if (err != ESP_OK) {
        Serial.printf("[MIC] i2s_set_pin failed: %s\n", esp_err_to_name(err));
        return false;
    }
    i2s_zero_dma_buffer(I2S_MIC_PORT);
    Serial.println("[MIC] INMP441 initialized OK");
    return true;
}

// ── Bắt đầu ghi ─────────────────────────────────────────
bool mic_start_recording() {
    if (_recording) return false;

    // Cấp phát PSRAM
    if (_psram_buf) {
        heap_caps_free(_psram_buf);
        _psram_buf = nullptr;
    }
    _psram_buf = (uint8_t*)heap_caps_malloc(MAX_WAV_BYTES, MALLOC_CAP_SPIRAM);
    if (!_psram_buf) {
        Serial.println("[MIC] PSRAM alloc failed!");
        return false;
    }

    _recorded  = WAV_HEADER_SIZE;  // bỏ trống header, điền sau
    _recording = true;

    Serial.printf("[MIC] Recording... (%d sec max, buf=%d KB)\n",
                  RECORD_SECONDS, MAX_WAV_BYTES / 1024);
    return true;
}

// ── Đọc I2S và lưu vào PSRAM (gọi liên tục trong loop) ──
// Trả về true khi đang ghi, false khi đầy / kết thúc
bool mic_read_chunk() {
    if (!_recording || !_psram_buf) return false;
    if (_recorded >= MAX_WAV_BYTES) {
        mic_stop_recording();
        return false;
    }

    int32_t raw32[I2S_BUFFER_SIZE / 4];
    size_t bytes_read = 0;
    i2s_read(I2S_MIC_PORT, raw32, sizeof(raw32), &bytes_read, portMAX_DELAY);

    int samples = bytes_read / 4;
    for (int i = 0; i < samples && _recorded + 2 <= MAX_WAV_BYTES; i++) {
        // INMP441: dữ liệu 18-bit nằm ở bit 31..14 của word 32-bit
        int16_t s16 = (int16_t)(raw32[i] >> 14);
        _psram_buf[_recorded++] = (uint8_t)(s16 & 0xFF);
        _psram_buf[_recorded++] = (uint8_t)(s16 >> 8);
    }
    return true;
}

// ── Dừng ghi ─────────────────────────────────────────────
void mic_stop_recording() {
    _recording = false;
    if (_psram_buf) {
        uint32_t dataBytes = _recorded - WAV_HEADER_SIZE;
        writeWavHeader(_psram_buf, dataBytes);
        Serial.printf("[MIC] Stopped. WAV size = %d bytes (%.1f sec)\n",
                      _recorded, (float)dataBytes / (SAMPLE_RATE * 2));
    }
}

uint8_t* mic_get_wav_buffer() { return _psram_buf; }
size_t   mic_get_wav_size()   { return _recorded; }

void mic_free_buffer() {
    if (_psram_buf) {
        heap_caps_free(_psram_buf);
        _psram_buf = nullptr;
    }
    _recorded = 0;
}

bool mic_is_recording() { return _recording; }
