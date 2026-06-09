// ============================================================
//  main.cpp — ESP32-S3 Voice Chatbot
//  Pipeline: INMP441 → Whisper STT → GPT-4o → TFT display
//
//  Cách dùng:
//    - Nhấn giữ nút BOOT (GPIO0) để ghi âm
//    - Thả ra → tự gửi lên AI xử lý
//    - Kết quả hiện lên TFT 2.8"
// ============================================================
#include <Arduino.h>
#include <WiFi.h>
#include <esp_heap_caps.h>

#include "config.h"
#include "ui.h"
#include "mic.h"
#include "ai_client.h"

// ── State machine ─────────────────────────────────────────
static AppState appState = STATE_IDLE;

// ── Buffers (stack — nhỏ thôi, data thật ở PSRAM) ────────
static char sttText[200]  = "";
static char chatText[500] = "";

// ── Button debounce ───────────────────────────────────────
static bool     btnPrev    = HIGH;
static uint32_t btnPressT  = 0;
static bool     btnLongHeld = false;
#define BTN_HOLD_MS  300   // giữ 300ms = bắt đầu ghi

// ─────────────────────────────────────────────────────────
//  WiFi connect
// ─────────────────────────────────────────────────────────
static bool connectWiFi() {
    Serial.printf("[WiFi] Connecting to %s", WIFI_SSID);
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED) {
        if (millis() - t0 > 15000) {
            Serial.println("\n[WiFi] TIMEOUT!");
            return false;
        }
        delay(500);
        Serial.print(".");
    }
    Serial.printf("\n[WiFi] IP: %s\n", WiFi.localIP().toString().c_str());
    return true;
}

// ─────────────────────────────────────────────────────────
//  State transitions
// ─────────────────────────────────────────────────────────
static void setState(AppState s) {
    appState = s;
    ui_set_state(s);
}

// ─────────────────────────────────────────────────────────
//  Main pipeline: record → STT → Chat → display
// ─────────────────────────────────────────────────────────
static void runPipeline() {
    // 1. THINKING
    setState(STATE_THINKING);
    ui_show_user_bubble(sttText);

    // 2. Chat với AI
    bool ok = ai_chat(sttText, chatText, sizeof(chatText));

    // 3. Hiển thị kết quả
    setState(STATE_SPEAKING);
    if (ok) {
        // Streaming từng ký tự lên màn hình
        for (int i = 0; chatText[i] != '\0'; i++) {
            ui_stream_char(chatText[i]);
            delay(25);  // tốc độ stream ~40 ký tự/giây
        }
        ui_stream_end();
        Serial.printf("[MAIN] Reply: %s\n", chatText);
    } else {
        ui_show_bot_bubble("Loi ket noi. Thu lai sau.");
    }

    delay(2000);
    setState(STATE_IDLE);
}

// ─────────────────────────────────────────────────────────
//  setup()
// ─────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);
    delay(500);
    Serial.println("\n╔══════════════════════════════╗");
    Serial.println("║  ESP32-S3 Voice Chatbot v1.0 ║");
    Serial.println("╚══════════════════════════════╝");

    // Kiểm tra PSRAM
    if (psramFound()) {
        Serial.printf("[SYS] PSRAM: %d KB free\n",
                      heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024);
    } else {
        Serial.println("[SYS] WARNING: PSRAM not found!");
    }

    // Button
    pinMode(BTN_RECORD, INPUT_PULLUP);

    // TFT init (boot screen)
    ui_init();

    // WiFi
    if (!connectWiFi()) {
        // Hiển thị lỗi WiFi lên TFT
        tft.fillScreen(TFT_BLACK);
        tft.setTextColor(TFT_RED, TFT_BLACK);
        tft.setTextSize(1);
        tft.setCursor(10, 140);
        tft.println("WiFi connect FAILED!");
        tft.setCursor(10, 155);
        tft.println("Check config.h");
        while (true) delay(1000);
    }

    // Mic
    if (!mic_init()) {
        tft.fillScreen(TFT_BLACK);
        tft.setTextColor(TFT_RED, TFT_BLACK);
        tft.setCursor(10, 140);
        tft.println("MIC init FAILED!");
        while (true) delay(1000);
    }

    // AI client
    ai_init();

    // Sẵn sàng
    setState(STATE_IDLE);
    Serial.println("[SYS] System ready! Hold BOOT button to speak.");
}

// ─────────────────────────────────────────────────────────
//  loop()
// ─────────────────────────────────────────────────────────
void loop() {
    // ── Đọc nút nhấn ────────────────────────────────────
    bool btnNow = digitalRead(BTN_RECORD);

    if (btnNow == LOW && btnPrev == HIGH) {
        // Nhấn xuống
        btnPressT  = millis();
        btnLongHeld = false;
    }

    if (btnNow == LOW && !btnLongHeld) {
        if (millis() - btnPressT >= BTN_HOLD_MS) {
            btnLongHeld = true;
            // Bắt đầu ghi âm
            if (appState == STATE_IDLE) {
                setState(STATE_LISTENING);
                mic_start_recording();
                Serial.println("[MAIN] Recording...");
            }
        }
    }

    if (btnNow == HIGH && btnPrev == LOW) {
        // Thả nút
        if (appState == STATE_LISTENING) {
            mic_stop_recording();
            Serial.println("[MAIN] Recording stopped");

            // STT trực tiếp
            setState(STATE_THINKING);
            ui_show_bot_bubble("Dang xu ly...");

            bool sttOk = ai_transcribe(
                mic_get_wav_buffer(),
                mic_get_wav_size(),
                sttText,
                sizeof(sttText)
            );
            mic_free_buffer();

            if (sttOk && strlen(sttText) > 0) {
                Serial.printf("[MAIN] STT: \"%s\"\n", sttText);
                runPipeline();
            } else {
                ui_show_bot_bubble("Khong nghe ro. Thu lai!");
                delay(1500);
                setState(STATE_IDLE);
            }
        }
        btnLongHeld = false;
    }

    btnPrev = btnNow;

    // ── Đọc mic liên tục khi đang ghi ───────────────────
    if (appState == STATE_LISTENING) {
        // mic_read_chunk trả false khi đầy → tự dừng
        if (!mic_read_chunk()) {
            // Đầy PSRAM — dừng và xử lý
            mic_stop_recording();
            setState(STATE_THINKING);
            bool sttOk = ai_transcribe(
                mic_get_wav_buffer(),
                mic_get_wav_size(),
                sttText, sizeof(sttText)
            );
            mic_free_buffer();
            if (sttOk && strlen(sttText) > 0) {
                runPipeline();
            } else {
                ui_show_bot_bubble("Khong nghe ro.");
                delay(1500);
                setState(STATE_IDLE);
            }
        }
    }

    // ── Animation tick ───────────────────────────────────
    ui_tick();

    // ── WiFi watchdog ────────────────────────────────────
    static uint32_t lastWifiCheck = 0;
    if (millis() - lastWifiCheck > 10000) {
        lastWifiCheck = millis();
        if (WiFi.status() != WL_CONNECTED) {
            Serial.println("[WiFi] Reconnecting...");
            WiFi.reconnect();
        }
    }
}
