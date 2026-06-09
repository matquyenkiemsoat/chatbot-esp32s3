// ============================================================
//  ai_client.h — Gọi OpenAI Whisper STT + GPT-4o
// ============================================================
#pragma once
#include <Arduino.h>

bool ai_init();

// STT: gửi WAV → trả về text (lưu vào out_buf)
bool ai_transcribe(uint8_t* wav_buf, size_t wav_size,
                   char* out_buf, size_t out_len);

// Chat: gửi text → trả về text
bool ai_chat(const char* user_text,
             char* out_buf, size_t out_len);

// Kết hợp: transcribe + chat trong 1 lần gọi
bool ai_process(uint8_t* wav_buf, size_t wav_size,
                char* stt_out,  size_t stt_len,
                char* chat_out, size_t chat_len);
