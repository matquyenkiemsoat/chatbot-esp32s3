#pragma once
// ============================================================
//  config.h — Chỉnh WIFI + API KEY tại đây
// ============================================================

// ── WiFi ─────────────────────────────────────────────────
#define WIFI_SSID       "XuanBach"
#define WIFI_PASSWORD   "12345789"

// ── OpenAI ───────────────────────────────────────────────
// Tao key moi tai https://platform.openai.com/api-keys roi dan vao day.
// Khong commit/chia se file nay neu co key that.
#define OPENAI_API_KEY  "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"
#define OPENAI_STT_URL  "https://api.openai.com/v1/audio/transcriptions"
#define OPENAI_CHAT_URL "https://api.openai.com/v1/chat/completions"
#define OPENAI_MODEL    "gpt-5.2"

// ── Python Server (tuỳ chọn) ─────────────────────────────
#define PYTHON_SERVER_URL  "http://192.168.1.100:5000/chat"
#define USE_PYTHON_SERVER   false

// ── TFT Pin (ESP32-S3 Dev-Module) ────────────────────────
//  Important: avoid GPIO9/10/11 on ESP32-S3 because they are flash pins.
//  MOSI=20  SCLK=21  MISO=19  CS=15  DC=23  RST=5
//  LED → 3.3V (không cần GPIO BL pin)
#define PIN_TFT_MOSI  20    // GPIO 20 - SPI Data In
#define PIN_TFT_SCLK  21    // GPIO 21 - SPI Clock
#define PIN_TFT_MISO  19    // GPIO 19 - SPI Data Out
#define PIN_TFT_CS    15    // GPIO 15 - Chip Select
#define PIN_TFT_DC    23    // GPIO 23 - Data/Command
#define PIN_TFT_RST    5    // GPIO 5  - Reset

// ── Touch XPT2046 ─────────────────────────────────────────
//  Chia sẻ SPI bus với TFT (MOSI=11, SCK=12, MISO=13)
#define PIN_TOUCH_CS   14   // GPIO 14 - Chip Select
#define PIN_TOUCH_IRQ  15   // GPIO 15 - Interrupt Request

// ── INMP441 Microphone (I2S0) ──────────────────────────────
#define MIC_WS    4         // GPIO 4  - Word Select (LRCLK)
#define MIC_SCK   18        // GPIO 18 - Bit Clock
#define MIC_SD    17        // GPIO 17 - Serial Data
#define I2S_MIC_PORT  I2S_NUM_0

// ── Nút nhấn ─────────────────────────────────────────────
#define BTN_RECORD  0   // GPIO0 = nút BOOT

// ── Ghi âm ───────────────────────────────────────────────
#define SAMPLE_RATE       16000
#define RECORD_SECONDS    4
#define I2S_BUFFER_SIZE   1024

// ── System prompt ─────────────────────────────────────────
#define SYSTEM_PROMPT \
    "Ban la XiaoBot, tro ly AI than thien tren ESP32-S3. " \
    "Tra loi ngan gon toi da 2-3 cau, bang tieng Viet. " \
    "Khong dung markdown hay ky tu dac biet."
