/**
 * ╔══════════════════════════════════════════════════════════════════╗
 * ║           XiaoZhi-style AI Chatbot — ESP32-S3 N16R8             ║
 * ╠══════════════════════════════════════════════════════════════════╣
 * ║  Display  : ILI9341 240×320 (TFT_eSPI, SPI2/HSPI)              ║
 * ║  Mic      : INMP441 (I2S0 RX, 16kHz PCM)                       ║
 * ║  Speaker  : MAX98357A (I2S1 TX, 16kHz PCM)                     ║
 * ║  Network  : WiFi → WSS (WebSocket Secure)                       ║
 * ║                                                                  ║
 * ║  AI Pipeline (server-side):                                      ║
 * ║    INMP441 → I2S → WAV buffer → WebSocket →                     ║
 * ║    [STT: Whisper / Google STT / Deepgram]  →                    ║
 * ║    [LLM: GPT-4o / Claude / Gemini / DeepSeek / Qwen]  →        ║
 * ║    [TTS: ElevenLabs / OpenAI TTS / Edge-TTS / Piper]  →        ║
 * ║    PCM stream → WebSocket → I2S → MAX98357A → Speaker           ║
 * ║                                                                  ║
 * ║  Alternatively: OpenAI Realtime API (voice-to-voice, 1 WSS)    ║
 * ║                                                                  ║
 * ║  UI States: IDLE → LISTENING → THINKING → SPEAKING → IDLE      ║
 * ╚══════════════════════════════════════════════════════════════════╝
 *
 *  lib_deps (platformio.ini):
 *    bodmer/TFT_eSPI @ ^2.5.43
 *    links2004/WebSockets @ ^2.4.1
 *    bblanchon/ArduinoJson @ ^7.1.0
 *    esphome/ESP32-audioI2S @ ^2.0.7      ; optional: audio playback helper
 */

// ─────────────────────────────────────────────────────────────────────
//  STANDARD ESP32 / ARDUINO INCLUDES
// ─────────────────────────────────────────────────────────────────────
#include <Arduino.h>
#include <esp_system.h>         // esp_random(), esp_restart()
#include <esp_heap_caps.h>      // heap_caps_malloc() for PSRAM
#include <esp_log.h>            // ESP_LOGI / ESP_LOGE logging

// ─────────────────────────────────────────────────────────────────────
//  RTOS
// ─────────────────────────────────────────────────────────────────────
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>    // mutex for shared audio buffer

// ─────────────────────────────────────────────────────────────────────
//  NETWORKING
// ─────────────────────────────────────────────────────────────────────
#include <WiFi.h>
#include <WiFiClientSecure.h>   // TLS 1.2/1.3 for HTTPS / WSS
#include <HTTPClient.h>         // REST calls (STT upload, LLM query)
#include <WebSocketsClient.h>   // links2004/WebSockets — WSS client
                                // Supports: OpenAI Realtime API,
                                //           xiaozhi-server, custom WS

// ─────────────────────────────────────────────────────────────────────
//  JSON  (server responses: LLM reply, emotion tag, config)
// ─────────────────────────────────────────────────────────────────────
#include <ArduinoJson.h>        // bblanchon/ArduinoJson v7

// ─────────────────────────────────────────────────────────────────────
//  DISPLAY
// ─────────────────────────────────────────────────────────────────────
#include <TFT_eSPI.h>           // bodmer/TFT_eSPI — ILI9341 driver
                                // Pins via platformio.ini build_flags:
                                //   MOSI=11 SCLK=12 MISO=13
                                //   CS=10   DC=8    RST=9

// ─────────────────────────────────────────────────────────────────────
//  AUDIO — I2S (ESP-IDF v4.4 compatible)
// ─────────────────────────────────────────────────────────────────────
#include <driver/i2s.h>         // ESP-IDF I2S driver for v4.4
                                //
                                // MIC  (INMP441) — I2S0 RX
                                //   BCK = GPIO 4
                                //   WS  = GPIO 5
                                //   SD  = GPIO 6
                                //   L/R → GND (left channel)
                                //
                                // AMP  (MAX98357A) — I2S1 TX
                                //   BCLK = GPIO 15
                                //   LRC  = GPIO 16
                                //   DIN  = GPIO 17

// ─────────────────────────────────────────────────────────────────────
//  FLASH / SPIFFS  (store WiFi creds, TLS cert, audio cache)
// ─────────────────────────────────────────────────────────────────────
#include <SPIFFS.h>
#include <Preferences.h>        // NVS key-value (WiFi ssid/pass, API key)

// ─────────────────────────────────────────────────────────────────────
//  UTILITIES
// ─────────────────────────────────────────────────────────────────────
#include <math.h>               // sinf(), cosf() for face animation

// ─────────────────────────────────────────────────────────────────────
//  USER CONFIG  (edit before flash)
// ─────────────────────────────────────────────────────────────────────
namespace Config {
    // WiFi
    constexpr const char* WIFI_SSID     = "YOUR_SSID";
    constexpr const char* WIFI_PASS     = "YOUR_PASSWORD";

    // ── Choose ONE AI backend ──────────────────────────────────────
    // Option A: OpenAI Realtime API (voice-to-voice, lowest latency)
    constexpr const char* OAI_HOST      = "api.openai.com";
    constexpr const char* OAI_WS_PATH   = "/v1/realtime?model=gpt-4o-realtime-preview";
    constexpr const char* OAI_API_KEY   = "sk-...";

    // Option B: xiaozhi-server (open-source, self-hosted)
    // constexpr const char* WS_HOST    = "192.168.1.100";
    // constexpr int         WS_PORT    = 8765;
    // constexpr const char* WS_PATH    = "/xiaozhi/v1/";

    // Option C: Custom server (Whisper + GPT/Claude/Gemini + TTS)
    // constexpr const char* WS_HOST    = "your-server.com";
    // constexpr int         WS_PORT    = 443;
    // constexpr const char* WS_PATH    = "/ws/voice";

    // Audio
    constexpr int   SAMPLE_RATE         = 16000;    // Hz — Whisper native
    constexpr int   SAMPLE_BITS         = 32;       // INMP441 needs 32-bit slot
    constexpr int   RECORD_BITS_ACTUAL  = 16;       // shift >> 16 after read
    constexpr int   REC_BUF_MS          = 100;      // DMA chunk size (ms)
    constexpr int   MAX_REC_SEC         = 10;       // max recording duration

    // I2S pins — MIC (INMP441)
    constexpr gpio_num_t MIC_BCK        = GPIO_NUM_4;
    constexpr gpio_num_t MIC_WS         = GPIO_NUM_5;
    constexpr gpio_num_t MIC_SD         = GPIO_NUM_6;

    // I2S pins — AMP (MAX98357A)
    constexpr gpio_num_t AMP_BCLK       = GPIO_NUM_15;
    constexpr gpio_num_t AMP_LRC        = GPIO_NUM_16;
    constexpr gpio_num_t AMP_DIN        = GPIO_NUM_17;

    // Wake button
    constexpr gpio_num_t BTN_WAKE       = GPIO_NUM_0;  // BOOT button

    // PSRAM audio buffer
    constexpr size_t REC_BUF_BYTES      = SAMPLE_RATE * (RECORD_BITS_ACTUAL/8) * MAX_REC_SEC;
}

// ─────────────────────────────────────────────────────────────────────
//  STATE MACHINE
// ─────────────────────────────────────────────────────────────────────
enum class AppState : uint8_t {
    IDLE,           // waiting for wake word / button
    LISTENING,      // recording audio from INMP441
    THINKING,       // audio sent, waiting for LLM reply
    SPEAKING,       // TTS audio playing via MAX98357A
    ERROR           // WiFi lost / server error
};

volatile AppState appState = AppState::IDLE;

// ─────────────────────────────────────────────────────────────────────
//  DISPLAY OBJECTS
// ─────────────────────────────────────────────────────────────────────
TFT_eSPI    tft;
TFT_eSprite faceSprite(&tft);   // 200×200 — emoji face
TFT_eSprite barSprite(&tft);    // 240×30  — status bar
TFT_eSprite subSprite(&tft);    // 240×60  — subtitle / transcript

// ─────────────────────────────────────────────────────────────────────
//  NETWORKING OBJECTS
// ─────────────────────────────────────────────────────────────────────
WiFiClientSecure  tlsClient;
WebSocketsClient  wsClient;
Preferences       prefs;

// ─────────────────────────────────────────────────────────────────────
//  I2S HANDLES  (ESP-IDF v4.4 style)
// ─────────────────────────────────────────────────────────────────────
i2s_port_t  rxHandle = I2S_NUM_0;   // MIC  input
i2s_port_t  txHandle = I2S_NUM_1;   // AMP  output
bool        rxInstalled = false;
bool        txInstalled = false;

// ─────────────────────────────────────────────────────────────────────
//  AUDIO BUFFERS  (PSRAM)
// ─────────────────────────────────────────────────────────────────────
int16_t* recBuf      = nullptr;   // recording buffer (PSRAM)
size_t   recBufBytes = 0;         // bytes written so far
SemaphoreHandle_t audioBufMutex = nullptr;

// ─────────────────────────────────────────────────────────────────────
//  CHAT STATE
// ─────────────────────────────────────────────────────────────────────
char     transcript[256]  = "";   // STT result shown on screen
char     aiReply[512]     = "";   // LLM text reply
char     subtitleBuf[128] = "Say 'Hey XiaoZhi'...";
bool     subtitleDirty    = true;
bool     wifiConnected    = false;
bool     wsConnected      = false;

// Emotion from LLM response tag  e.g. [happy] / [sad] / [thinking]
enum class Emotion : uint8_t { NEUTRAL, HAPPY, SAD, ANGRY, SURPRISED, THINKING };
Emotion currentEmotion = Emotion::NEUTRAL;

// ─────────────────────────────────────────────────────────────────────
//  ANIMATION VARIABLES
// ─────────────────────────────────────────────────────────────────────
float    swayAngle   = 0.0f;
int16_t  swayX = 0, swayY = 0;

uint32_t lastBlink   = 0;
uint32_t blinkInterval = 3000;
bool     isBlinking  = false;
uint32_t blinkStart  = 0;
float    eyeOpenL    = 1.0f;
float    eyeOpenR    = 1.0f;

float    mouthOpen   = 0.0f;
float    mouthTarget = 0.0f;
uint32_t lastMouth   = 0;
uint8_t  mouthPhase  = 0;

uint8_t  thinkDot    = 0;
uint32_t lastThink   = 0;

// ─────────────────────────────────────────────────────────────────────
//  COLOUR PALETTE
// ─────────────────────────────────────────────────────────────────────
#define COL_BG_IDLE     0x0841
#define COL_BG_LISTEN   0x0020
#define COL_BG_THINK    0x2008
#define COL_BG_SPEAK    0x0480
#define COL_BG_ERROR    0x8000

#define COL_FACE_IDLE   0xFFE0
#define COL_FACE_LISTEN 0x07FF
#define COL_FACE_THINK  0xF81F
#define COL_FACE_SPEAK  0x07E0

#define COL_ACCENT      0xFD20
#define COL_BAR         0x2104

static uint16_t stateBg(AppState s) {
    switch (s) {
        case AppState::IDLE:      return COL_BG_IDLE;
        case AppState::LISTENING: return COL_BG_LISTEN;
        case AppState::THINKING:  return COL_BG_THINK;
        case AppState::SPEAKING:  return COL_BG_SPEAK;
        default:                  return COL_BG_ERROR;
    }
}
static uint16_t faceFill(AppState s) {
    switch (s) {
        case AppState::IDLE:      return COL_FACE_IDLE;
        case AppState::LISTENING: return COL_FACE_LISTEN;
        case AppState::THINKING:  return COL_FACE_THINK;
        case AppState::SPEAKING:  return COL_FACE_SPEAK;
        default:                  return TFT_RED;
    }
}
static const char* stateLabel(AppState s) {
    switch (s) {
        case AppState::IDLE:      return "IDLE";
        case AppState::LISTENING: return "LISTENING";
        case AppState::THINKING:  return "THINKING";
        case AppState::SPEAKING:  return "SPEAKING";
        default:                  return "ERROR";
    }
}

// ─────────────────────────────────────────────────────────────────────
//  I2S INIT
// ─────────────────────────────────────────────────────────────────────
void initI2S_Mic() {
    const i2s_config_t i2s_cfg = {
        .mode = static_cast<i2s_mode_t>(I2S_MODE_MASTER | I2S_MODE_RX),
        .sample_rate = Config::SAMPLE_RATE,
        .bits_per_sample = I2S_BITS_PER_SAMPLE_32BIT,
        .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count = 4,
        .dma_buf_len = 1024,
        .use_apll = false,
        .tx_desc_auto_clear = false,
        .fixed_mclk = 0
    };

    const i2s_pin_config_t pin_cfg = {
        .mck_io_num = I2S_PIN_NO_CHANGE,
        .bck_io_num = Config::MIC_BCK,
        .ws_io_num = Config::MIC_WS,
        .data_out_num = I2S_PIN_NO_CHANGE,
        .data_in_num = Config::MIC_SD
    };

    i2s_driver_install(rxHandle, &i2s_cfg, 0, nullptr);
    i2s_set_pin(rxHandle, &pin_cfg);
    i2s_zero_dma_buffer(rxHandle);
    i2s_start(rxHandle);
    rxInstalled = true;

    ESP_LOGI("I2S", "MIC ready (INMP441) — BCK=%d WS=%d SD=%d",
             Config::MIC_BCK, Config::MIC_WS, Config::MIC_SD);
}

void initI2S_Amp() {
    const i2s_config_t i2s_cfg = {
        .mode = static_cast<i2s_mode_t>(I2S_MODE_MASTER | I2S_MODE_TX),
        .sample_rate = Config::SAMPLE_RATE,
        .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
        .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count = 8,
        .dma_buf_len = 512,
        .use_apll = false,
        .tx_desc_auto_clear = false,
        .fixed_mclk = 0
    };

    const i2s_pin_config_t pin_cfg = {
        .mck_io_num = I2S_PIN_NO_CHANGE,
        .bck_io_num = Config::AMP_BCLK,
        .ws_io_num = Config::AMP_LRC,
        .data_out_num = Config::AMP_DIN,
        .data_in_num = I2S_PIN_NO_CHANGE
    };

    i2s_driver_install(txHandle, &i2s_cfg, 0, nullptr);
    i2s_set_pin(txHandle, &pin_cfg);
    i2s_zero_dma_buffer(txHandle);
    i2s_start(txHandle);
    txInstalled = true;

    ESP_LOGI("I2S", "AMP ready (MAX98357A) — BCLK=%d LRC=%d DIN=%d",
             Config::AMP_BCLK, Config::AMP_LRC, Config::AMP_DIN);
}

// ─────────────────────────────────────────────────────────────────────
//  AUDIO RECORDING
// ─────────────────────────────────────────────────────────────────────
void startRecording() {
    if (xSemaphoreTake(audioBufMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        recBufBytes = 0;
        xSemaphoreGive(audioBufMutex);
    }
    appState = AppState::LISTENING;
    snprintf(subtitleBuf, sizeof(subtitleBuf), "Listening...");
    subtitleDirty = true;
    ESP_LOGI("REC", "Recording started");
}

/**
 * Called from a FreeRTOS task — reads I2S DMA in chunks,
 * shifts 32-bit INMP441 samples to 16-bit, stores in PSRAM.
 */
void recordingTask(void* /*param*/) {
    const size_t dmaChunk = Config::SAMPLE_RATE * (Config::SAMPLE_BITS/8)
                            * Config::REC_BUF_MS / 1000;
    int32_t* tmpBuf = (int32_t*)malloc(dmaChunk);

    while (true) {
        // Wait for LISTENING state
        if (appState != AppState::LISTENING) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }

        size_t bytesRead = 0;
        esp_err_t err = i2s_read(rxHandle, tmpBuf, dmaChunk,
                                   &bytesRead, pdMS_TO_TICKS(100));
        if (err != ESP_OK) continue;

        // Convert int32 → int16 (INMP441 data in upper bits)
        size_t samples = bytesRead / sizeof(int32_t);
        xSemaphoreTake(audioBufMutex, portMAX_DELAY);
        for (size_t i = 0; i < samples; i++) {
            if (recBufBytes + sizeof(int16_t) >= Config::REC_BUF_BYTES) break;
            recBuf[recBufBytes / sizeof(int16_t)] = (int16_t)(tmpBuf[i] >> 16);
            recBufBytes += sizeof(int16_t);
        }
        xSemaphoreGive(audioBufMutex);

        // Auto-stop after MAX_REC_SEC
        if (recBufBytes >= Config::REC_BUF_BYTES) {
            appState = AppState::THINKING;
        }
    }
    free(tmpBuf);
    vTaskDelete(nullptr);
}

// ─────────────────────────────────────────────────────────────────────
//  AUDIO PLAYBACK
// ─────────────────────────────────────────────────────────────────────
/**
 * Write PCM16 chunk to I2S TX → MAX98357A → speaker.
 * Called from WebSocket onEvent when binary TTS frame arrives.
 */
void playPCMChunk(const uint8_t* data, size_t len) {
    if (!txInstalled) return;
    size_t written = 0;
    i2s_write(txHandle, data, len, &written, pdMS_TO_TICKS(200));
}

// ─────────────────────────────────────────────────────────────────────
//  WEBSOCKET
// ─────────────────────────────────────────────────────────────────────

/**
 * Build minimal WAV header for raw PCM16 mono 16kHz.
 * Total size = 44 + pcmBytes.
 */
void buildWavHeader(uint8_t* hdr, size_t pcmBytes) {
    uint32_t fileSize  = 36 + pcmBytes;
    uint32_t byteRate  = Config::SAMPLE_RATE * 2;  // 16-bit mono
    uint16_t blockAlign= 2;
    memcpy(hdr,      "RIFF", 4);
    memcpy(hdr + 4,  &fileSize,          4);
    memcpy(hdr + 8,  "WAVEfmt ", 8);
    uint32_t chunkSz = 16; memcpy(hdr + 16, &chunkSz, 4);
    uint16_t pcmFmt  = 1;  memcpy(hdr + 20, &pcmFmt,  2);
    uint16_t chans   = 1;  memcpy(hdr + 22, &chans,   2);
    uint32_t sr      = Config::SAMPLE_RATE;
    memcpy(hdr + 24, &sr,         4);
    memcpy(hdr + 28, &byteRate,   4);
    memcpy(hdr + 32, &blockAlign, 2);
    uint16_t bps = 16;     memcpy(hdr + 34, &bps, 2);
    memcpy(hdr + 36, "data", 4);
    memcpy(hdr + 40, &pcmBytes, 4);
}

void sendAudioOverWS() {
    if (!wsConnected) return;
    xSemaphoreTake(audioBufMutex, portMAX_DELAY);
    size_t pcmBytes = recBufBytes;
    xSemaphoreGive(audioBufMutex);
    if (pcmBytes == 0) return;

    // Allocate WAV buffer in PSRAM
    size_t wavSize = 44 + pcmBytes;
    uint8_t* wavBuf = (uint8_t*)heap_caps_malloc(wavSize, MALLOC_CAP_SPIRAM);
    if (!wavBuf) { ESP_LOGE("WS", "PSRAM alloc failed"); return; }

    buildWavHeader(wavBuf, pcmBytes);
    memcpy(wavBuf + 44, recBuf, pcmBytes);
    wsClient.sendBIN(wavBuf, wavSize);
    heap_caps_free(wavBuf);
    ESP_LOGI("WS", "Sent %u bytes WAV", (unsigned)wavSize);
}

/**
 * Parse emotion tag from LLM JSON or inline text.
 * xiaozhi-server sends: {"emotion":"happy","text":"..."}
 * OpenAI Realtime:      delta events with audio + text
 */
void parseEmotion(const char* json) {
    JsonDocument doc;
    if (deserializeJson(doc, json) != DeserializationError::Ok) return;

    const char* em = doc["emotion"] | "neutral";
    if      (strcmp(em, "happy")     == 0) currentEmotion = Emotion::HAPPY;
    else if (strcmp(em, "sad")       == 0) currentEmotion = Emotion::SAD;
    else if (strcmp(em, "angry")     == 0) currentEmotion = Emotion::ANGRY;
    else if (strcmp(em, "surprised") == 0) currentEmotion = Emotion::SURPRISED;
    else if (strcmp(em, "thinking")  == 0) currentEmotion = Emotion::THINKING;
    else                                    currentEmotion = Emotion::NEUTRAL;

    const char* txt = doc["text"] | doc["transcript"] | "";
    if (strlen(txt)) {
        strlcpy(subtitleBuf, txt, sizeof(subtitleBuf));
        subtitleDirty = true;
    }
}

void onWebSocketEvent(WStype_t type, uint8_t* payload, size_t length) {
    switch (type) {
        case WStype_CONNECTED:
            wsConnected = true;
            ESP_LOGI("WS", "Connected");
            break;

        case WStype_DISCONNECTED:
            wsConnected = false;
            ESP_LOGW("WS", "Disconnected — retrying...");
            break;

        case WStype_TEXT:
            // JSON from server: emotion + transcript / reply text
            parseEmotion((const char*)payload);
            break;

        case WStype_BIN:
            // Binary PCM16 audio from TTS → play immediately
            if (appState == AppState::THINKING || appState == AppState::SPEAKING) {
                appState = AppState::SPEAKING;
                playPCMChunk(payload, length);
            }
            break;

        case WStype_ERROR:
            ESP_LOGE("WS", "Error");
            appState = AppState::ERROR;
            break;

        default:
            break;
    }
}

void initWebSocket() {
    // Using OpenAI Realtime API (WSS, port 443)
    // For custom server: wsClient.begin(host, port, path);
    tlsClient.setInsecure();   // ← replace with CA cert in production
    wsClient.beginSSL(Config::OAI_HOST, 443, Config::OAI_WS_PATH,
                      nullptr, "realtime");
    wsClient.setExtraHeaders(
        ("Authorization: Bearer " + String(Config::OAI_API_KEY) +
         "\r\nOpenAI-Beta: realtime=v1").c_str());
    wsClient.onEvent(onWebSocketEvent);
    wsClient.setReconnectInterval(3000);
    wsClient.enableHeartbeat(15000, 3000, 2);
    ESP_LOGI("WS", "Connecting to %s", Config::OAI_HOST);
}

// ─────────────────────────────────────────────────────────────────────
//  DRAW HELPERS
// ─────────────────────────────────────────────────────────────────────
#define FACE_CX 100
#define FACE_CY 100
#define FACE_R   88
#define EYE_L_X  -34
#define EYE_L_Y  -18
#define EYE_R_X   34
#define EYE_R_Y  -18
#define EYE_W     22
#define EYE_H     18
#define MOUTH_Y   32
#define MOUTH_W   42
#define MOUTH_H_MIN  6
#define MOUTH_H_MAX 28

void drawFace() {
    AppState s  = appState;
    uint16_t bg = stateBg(s);
    uint16_t ff = faceFill(s);

    faceSprite.fillSprite(bg);
    faceSprite.fillCircle(FACE_CX, FACE_CY, FACE_R, ff);
    faceSprite.drawCircle(FACE_CX, FACE_CY, FACE_R,     COL_BAR);
    faceSprite.drawCircle(FACE_CX, FACE_CY, FACE_R - 1, COL_BAR);

    int lx = FACE_CX + EYE_L_X, ly = FACE_CY + EYE_L_Y;
    int rx = FACE_CX + EYE_R_X, ry = FACE_CY + EYE_R_Y;
    int ehL = max(1, (int)(EYE_H * eyeOpenL));
    int ehR = max(1, (int)(EYE_H * eyeOpenR));

    // Eyes
    faceSprite.fillEllipse(lx, ly, EYE_W, EYE_H + 3, TFT_WHITE);
    faceSprite.fillEllipse(rx, ry, EYE_W, EYE_H + 3, TFT_WHITE);
    faceSprite.fillEllipse(lx, ly, EYE_W - 6, ehL, TFT_BLACK);
    faceSprite.fillEllipse(rx, ry, EYE_W - 6, ehR, TFT_BLACK);
    if (ehL > 4) faceSprite.fillCircle(lx - 5, ly - ehL/3, 3, TFT_WHITE);
    if (ehR > 4) faceSprite.fillCircle(rx - 5, ry - ehR/3, 3, TFT_WHITE);

    // Emotion-specific eyebrows
    if (s == AppState::LISTENING || currentEmotion == Emotion::SURPRISED) {
        faceSprite.drawLine(lx-EYE_W+2, ly-EYE_H-8, lx+EYE_W-4, ly-EYE_H-4, TFT_BLACK);
        faceSprite.drawLine(rx-EYE_W+4, ry-EYE_H-4, rx+EYE_W-2, ry-EYE_H-8, TFT_BLACK);
    } else if (currentEmotion == Emotion::SAD || currentEmotion == Emotion::ANGRY) {
        faceSprite.drawLine(lx-EYE_W+2, ly-EYE_H-4, lx+EYE_W-4, ly-EYE_H-8, TFT_BLACK);
        faceSprite.drawLine(rx-EYE_W+4, ry-EYE_H-8, rx+EYE_W-2, ry-EYE_H-4, TFT_BLACK);
    }

    // Mouth
    int mx = FACE_CX, my = FACE_CY + MOUTH_Y;
    int mh = MOUTH_H_MIN + (int)((MOUTH_H_MAX - MOUTH_H_MIN) * mouthOpen);

    if (s == AppState::THINKING) {
        for (int i = -MOUTH_W; i <= MOUTH_W; i += 4) {
            int y1 = my + (int)(5.f * sinf(i * 0.18f + thinkDot * 0.8f));
            int y2 = my + (int)(5.f * sinf((i+4) * 0.18f + thinkDot * 0.8f));
            faceSprite.drawLine(mx+i, y1, mx+i+4, y2, TFT_BLACK);
            faceSprite.drawLine(mx+i, y1+1, mx+i+4, y2+1, TFT_BLACK);
        }
    } else if (s == AppState::IDLE && currentEmotion != Emotion::SAD) {
        // Smile
        for (int i = -MOUTH_W; i <= MOUTH_W; i++) {
            float t = (float)i / MOUTH_W;
            int yo = (int)(12.f * t * t);
            faceSprite.drawPixel(mx+i, my+yo, TFT_BLACK);
            faceSprite.drawPixel(mx+i, my+yo+1, TFT_BLACK);
        }
    } else if (currentEmotion == Emotion::SAD) {
        // Frown (inverted)
        for (int i = -MOUTH_W; i <= MOUTH_W; i++) {
            float t = (float)i / MOUTH_W;
            int yo = -(int)(12.f * t * t) + 8;
            faceSprite.drawPixel(mx+i, my+yo, TFT_BLACK);
            faceSprite.drawPixel(mx+i, my+yo+1, TFT_BLACK);
        }
    } else {
        faceSprite.fillEllipse(mx, my, MOUTH_W, mh, TFT_BLACK);
        if (s == AppState::SPEAKING && mh > 8)
            faceSprite.fillRect(mx-MOUTH_W+4, my-mh/2+2, (MOUTH_W-4)*2, mh/3, TFT_WHITE);
    }

    if (s == AppState::THINKING) {
        for (int d = 0; d < 3; d++) {
            uint16_t col = (d == thinkDot % 3) ? COL_ACCENT : 0x4208;
            faceSprite.fillCircle(FACE_CX - 18 + d*18, FACE_CY + 68, 7, col);
        }
    }

    faceSprite.pushSprite(swayX + 20, swayY + 30);
}

void drawStatusBar() {
    barSprite.fillSprite(COL_BAR);

    // WiFi status
    if (wifiConnected) {
        barSprite.drawArc(12, 15, 10, 8, 225, 315, 0x07E0, 0x0000);
        barSprite.drawArc(12, 15,  6, 4, 225, 315, 0x07E0, 0x0000);
        barSprite.fillCircle(12, 15, 2, 0x07E0);
    } else {
        barSprite.setTextColor(TFT_RED, COL_BAR);
        barSprite.drawString("!", 8, 8, 2);
    }

    // WS connected dot
    barSprite.fillCircle(28, 15, 4, wsConnected ? 0x07E0 : TFT_RED);

    // State label
    barSprite.setTextColor(TFT_WHITE, COL_BAR);
    barSprite.setTextDatum(MC_DATUM);
    barSprite.drawString(stateLabel(appState), 120, 15, 2);

    // Battery mock
    barSprite.drawRect(218, 8, 16, 10, TFT_WHITE);
    barSprite.fillRect(234, 10, 3, 6, TFT_WHITE);
    barSprite.fillRect(220, 10, 12, 6, 0x07E0);

    barSprite.pushSprite(0, 0);
}

void drawSubtitle() {
    uint16_t bg = stateBg(appState);
    subSprite.fillSprite(bg);
    subSprite.drawLine(10, 0, 230, 0, 0x4208);
    subSprite.setTextColor(TFT_WHITE, bg);
    subSprite.setTextDatum(MC_DATUM);
    subSprite.drawString(subtitleBuf, 120, 30, 2);
    subSprite.pushSprite(0, 260);
    subtitleDirty = false;
}

// ─────────────────────────────────────────────────────────────────────
//  ANIMATION UPDATE
// ─────────────────────────────────────────────────────────────────────
void updateAnimations() {
    uint32_t now = millis();

    swayAngle += 0.04f;
    swayX = (int)(sinf(swayAngle) * 4.0f);
    swayY = (int)(cosf(swayAngle * 0.7f) * 2.5f);

    // Blink
    if (!isBlinking && now - lastBlink > blinkInterval) {
        isBlinking = true; blinkStart = now;
        blinkInterval = 2500 + random(2000);
    }
    if (isBlinking) {
        float t = (float)(now - blinkStart) / 120.0f;
        if      (t < 0.5f) eyeOpenL = eyeOpenR = 1.f - t * 2.f;
        else if (t < 1.0f) eyeOpenL = eyeOpenR = (t - 0.5f) * 2.f;
        else { eyeOpenL = eyeOpenR = 1.f; isBlinking = false; lastBlink = now; }
        if (appState == AppState::LISTENING) eyeOpenR = min(1.f, eyeOpenR + 0.3f);
    } else {
        eyeOpenL = eyeOpenR = 1.f;
    }

    // Mouth
    if (appState == AppState::SPEAKING) {
        if (now - lastMouth > 80) {
            mouthPhase++;
            mouthTarget = (mouthPhase % 2 == 0)
                ? 0.2f + random(60) / 100.f
                : 0.05f + random(20) / 100.f;
            lastMouth = now;
        }
        mouthOpen += (mouthTarget - mouthOpen) * 0.35f;
    } else if (appState == AppState::LISTENING) {
        mouthOpen = 0.25f + 0.1f * sinf(now * 0.004f);
    } else {
        mouthOpen *= 0.85f;
    }

    // Thinking dots
    if (appState == AppState::THINKING && now - lastThink > 350) {
        thinkDot++; lastThink = now;
    }
}

// ─────────────────────────────────────────────────────────────────────
//  BUTTON HANDLER
// ─────────────────────────────────────────────────────────────────────
void IRAM_ATTR onWakeButton() {
    static uint32_t lastPress = 0;
    uint32_t now = millis();
    if (now - lastPress < 300) return;   // debounce
    lastPress = now;

    if (appState == AppState::IDLE) {
        startRecording();
    } else if (appState == AppState::LISTENING) {
        // Manual stop → send to server
        appState = AppState::THINKING;
        snprintf(subtitleBuf, sizeof(subtitleBuf), "Thinking...");
        subtitleDirty = true;
        sendAudioOverWS();
    }
}

// ─────────────────────────────────────────────────────────────────────
//  SETUP
// ─────────────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);
    delay(500);
    Serial.println("\n=== XiaoZhi AI — ESP32-S3 N16R8 + ILI9341 ===");

    // PSRAM check
    if (psramFound()) {
        Serial.printf("PSRAM: %u MB free\n", esp_get_free_heap_size() / 1024 / 1024);
        recBuf = (int16_t*)heap_caps_malloc(Config::REC_BUF_BYTES, MALLOC_CAP_SPIRAM);
    } else {
        Serial.println("[WARN] No PSRAM — recording disabled");
    }
    audioBufMutex = xSemaphoreCreateMutex();

    // NVS
    prefs.begin("xiaozhi", false);

    // SPIFFS
    if (!SPIFFS.begin(true)) Serial.println("[WARN] SPIFFS mount failed");

    // Display
    tft.init();
    tft.setRotation(0);
    tft.fillScreen(COL_BG_IDLE);
    faceSprite.createSprite(200, 200);
    barSprite.createSprite(240, 30);
    subSprite.createSprite(240, 60);

    // I2S
    initI2S_Mic();
    initI2S_Amp();

    // GPIO
    pinMode(Config::BTN_WAKE, INPUT_PULLUP);
    attachInterrupt(Config::BTN_WAKE, onWakeButton, FALLING);

    // WiFi
    WiFi.begin(Config::WIFI_SSID, Config::WIFI_PASS);
    Serial.print("Connecting WiFi");
    uint8_t tries = 0;
    while (WiFi.status() != WL_CONNECTED && tries++ < 20) {
        delay(500); Serial.print('.');
    }
    wifiConnected = (WiFi.status() == WL_CONNECTED);
    if (wifiConnected) {
        Serial.printf("\nWiFi OK — IP: %s\n", WiFi.localIP().toString().c_str());
    } else {
        Serial.println("\n[WARN] WiFi failed — offline mode");
    }

    // WebSocket (only if WiFi up)
    if (wifiConnected) initWebSocket();

    // FreeRTOS tasks
    xTaskCreatePinnedToCore(
        recordingTask, "RecTask",
        4096, nullptr, 2,
        nullptr, 1   // Core 1 (Core 0 = WiFi/BT)
    );

    randomSeed(esp_random());
    lastBlink = millis() + 1500;
    Serial.println("Setup complete. Press BOOT button to speak.");
}

// ─────────────────────────────────────────────────────────────────────
//  LOOP
// ─────────────────────────────────────────────────────────────────────
void loop() {
    // Drive WebSocket
    if (wifiConnected) wsClient.loop();

    // WiFi reconnect watchdog
    if (WiFi.status() != WL_CONNECTED) {
        wifiConnected = false;
        static uint32_t lastReconnect = 0;
        if (millis() - lastReconnect > 10000) {
            lastReconnect = millis();
            WiFi.reconnect();
        }
    } else {
        wifiConnected = true;
    }

    // After SPEAKING ends (WS audio stream stops),
    // check if speaking is done → return IDLE
    // (In practice: server sends a JSON {"type":"speech_stopped"})
    // Implement detection here if needed.

    // Render UI
    updateAnimations();
    drawStatusBar();
    drawFace();
    if (subtitleDirty) drawSubtitle();

    delay(16);  // ~60 FPS
}