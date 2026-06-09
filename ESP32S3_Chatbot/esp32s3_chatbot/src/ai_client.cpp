// ============================================================
//  ai_client.cpp — OpenAI Whisper STT + GPT Chat
//  Dùng HTTPClient + WiFiClientSecure (TLS)
// ============================================================
#include "ai_client.h"
#include "config.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <esp_heap_caps.h>

// Lịch sử chat (giữ context 4 turns)
#define MAX_HISTORY   4
#define MSG_BUF_SIZE  200

static struct {
    char role[12];
    char content[MSG_BUF_SIZE];
} _history[MAX_HISTORY * 2 + 1];   // user + assistant pairs
static int _history_count = 0;

// ── Helper: thêm vào lịch sử ─────────────────────────────
static void historyAdd(const char* role, const char* content) {
    if (_history_count >= MAX_HISTORY * 2) {
        // Xóa cặp cũ nhất (shift)
        memmove(_history, _history + 2,
                (_history_count - 2) * sizeof(_history[0]));
        _history_count -= 2;
    }
    strncpy(_history[_history_count].role,    role,    11);
    strncpy(_history[_history_count].content, content, MSG_BUF_SIZE - 1);
    _history[_history_count].role[11] = '\0';
    _history[_history_count].content[MSG_BUF_SIZE - 1] = '\0';
    _history_count++;
}

// ── Init ─────────────────────────────────────────────────
bool ai_init() {
    Serial.println("[AI] Client ready (OpenAI direct)");
    return true;
}

// ────────────────────────────────────────────────────────────
//  STT: Whisper — multipart/form-data POST với file WAV
// ────────────────────────────────────────────────────────────
bool ai_transcribe(uint8_t* wav_buf, size_t wav_size,
                   char* out_buf, size_t out_len)
{
    if (!wav_buf || wav_size == 0) return false;

    Serial.printf("[AI][STT] Sending %d bytes to Whisper...\n", wav_size);
    uint32_t t0 = millis();

    WiFiClientSecure client;
    client.setInsecure();   // bỏ verify cert (đủ cho prototype)
    client.setTimeout(15000);

    HTTPClient http;
    http.begin(client, OPENAI_STT_URL);
    http.addHeader("Authorization", "Bearer " OPENAI_API_KEY);

    // ── Xây multipart body thủ công ──────────────────────
    String boundary = "----ESP32Boundary7E3A";
    http.addHeader("Content-Type",
                   "multipart/form-data; boundary=" + boundary);

    // Part 1: model
    String pre =
        "--" + boundary + "\r\n"
        "Content-Disposition: form-data; name=\"model\"\r\n\r\n"
        "whisper-1\r\n"
        "--" + boundary + "\r\n"
        "Content-Disposition: form-data; name=\"language\"\r\n\r\n"
        "vi\r\n"
        "--" + boundary + "\r\n"
        "Content-Disposition: form-data; name=\"file\"; filename=\"audio.wav\"\r\n"
        "Content-Type: audio/wav\r\n\r\n";

    String post = "\r\n--" + boundary + "--\r\n";

    size_t totalLen = pre.length() + wav_size + post.length();
    http.addHeader("Content-Length", String(totalLen));

    uint8_t* bodyBuf = (uint8_t*)heap_caps_malloc(totalLen, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!bodyBuf) {
        bodyBuf = (uint8_t*)heap_caps_malloc(totalLen, MALLOC_CAP_8BIT);
    }
    if (!bodyBuf) {
        Serial.println("[AI][STT] multipart alloc failed");
        http.end();
        return false;
    }

    size_t offset = 0;
    memcpy(bodyBuf + offset, pre.c_str(), pre.length());
    offset += pre.length();
    memcpy(bodyBuf + offset, wav_buf, wav_size);
    offset += wav_size;
    memcpy(bodyBuf + offset, post.c_str(), post.length());

    int code = http.sendRequest("POST", bodyBuf, totalLen);
    heap_caps_free(bodyBuf);

    bool ok = false;
    if (code == HTTP_CODE_OK) {
        String body = http.getString();
        Serial.printf("[AI][STT] %d ms, body=%s\n",
                      millis() - t0, body.c_str());
        JsonDocument doc;
        if (!deserializeJson(doc, body)) {
            const char* text = doc["text"];
            if (text) {
                strncpy(out_buf, text, out_len - 1);
                out_buf[out_len - 1] = '\0';
                ok = true;
                Serial.printf("[AI][STT] → \"%s\"\n", out_buf);
            }
        }
    } else {
        Serial.printf("[AI][STT] HTTP error: %d\n", code);
    }

    http.end();
    return ok;
}

// ────────────────────────────────────────────────────────────
//  CHAT: GPT
// ────────────────────────────────────────────────────────────
bool ai_chat(const char* user_text,
             char* out_buf, size_t out_len)
{
    if (!user_text || strlen(user_text) == 0) return false;
    Serial.printf("[AI][CHAT] User: \"%s\"\n", user_text);
    uint32_t t0 = millis();

    // ── Dùng Python server nếu bật ───────────────────────
    if (USE_PYTHON_SERVER) {
        WiFiClient client;
        HTTPClient http;
        http.begin(client, PYTHON_SERVER_URL);
        http.addHeader("Content-Type", "application/json");

        JsonDocument req;
        req["message"] = user_text;
        String body;
        serializeJson(req, body);

        int code = http.POST(body);
        bool ok = false;
        if (code == HTTP_CODE_OK) {
            String resp = http.getString();
            JsonDocument doc;
            if (!deserializeJson(doc, resp)) {
                const char* reply = doc["reply"];
                if (reply) {
                    strncpy(out_buf, reply, out_len - 1);
                    out_buf[out_len - 1] = '\0';
                    ok = true;
                }
            }
        }
        http.end();
        return ok;
    }

    // ── OpenAI GPT trực tiếp ──────────────────────────
    historyAdd("user", user_text);

    // Build JSON
    JsonDocument req;
    req["model"] = OPENAI_MODEL;
    req["max_completion_tokens"] = 200;

    JsonArray msgs = req["messages"].to<JsonArray>();
    // System prompt
    JsonObject sys = msgs.add<JsonObject>();
    sys["role"]    = "system";
    sys["content"] = SYSTEM_PROMPT;
    // Lịch sử
    for (int i = 0; i < _history_count; i++) {
        JsonObject m = msgs.add<JsonObject>();
        m["role"]    = _history[i].role;
        m["content"] = _history[i].content;
    }

    String reqBody;
    serializeJson(req, reqBody);

    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(30000);

    HTTPClient http;
    http.begin(client, OPENAI_CHAT_URL);
    http.addHeader("Authorization",  "Bearer " OPENAI_API_KEY);
    http.addHeader("Content-Type",   "application/json");
    http.setTimeout(30000);

    int code = http.POST(reqBody);
    bool ok = false;

    if (code == HTTP_CODE_OK) {
        String body = http.getString();
        Serial.printf("[AI][CHAT] %d ms\n", millis() - t0);

        JsonDocument doc;
        if (!deserializeJson(doc, body)) {
            const char* reply =
                doc["choices"][0]["message"]["content"];
            if (reply) {
                strncpy(out_buf, reply, out_len - 1);
                out_buf[out_len - 1] = '\0';
                historyAdd("assistant", out_buf);
                ok = true;
                Serial.printf("[AI][CHAT] → \"%s\"\n", out_buf);
            }
        }
    } else {
        Serial.printf("[AI][CHAT] HTTP error: %d — %s\n",
                      code, http.getString().c_str());
    }

    http.end();
    return ok;
}

// ── Pipeline: STT + Chat ─────────────────────────────────
bool ai_process(uint8_t* wav_buf, size_t wav_size,
                char* stt_out,  size_t stt_len,
                char* chat_out, size_t chat_len)
{
    if (!ai_transcribe(wav_buf, wav_size, stt_out, stt_len)) {
        strncpy(stt_out, "[STT failed]", stt_len - 1);
        stt_out[stt_len - 1] = '\0';
        return false;
    }
    if (!ai_chat(stt_out, chat_out, chat_len)) {
        strncpy(chat_out, "[Chat failed]", chat_len - 1);
        chat_out[chat_len - 1] = '\0';
        return false;
    }
    return true;
}
