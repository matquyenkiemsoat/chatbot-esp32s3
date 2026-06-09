// ============================================================
//  mic.h — INMP441 I2S microphone
// ============================================================
#pragma once
#include <Arduino.h>
#include <stdint.h>

bool     mic_init();
bool     mic_start_recording();   // bắt đầu ghi
bool     mic_read_chunk();        // đọc dữ liệu mic liên tục trong loop
void     mic_stop_recording();    // dừng ghi
uint8_t* mic_get_wav_buffer();    // trả về con trỏ WAV trong PSRAM
size_t   mic_get_wav_size();      // kích thước WAV (bytes)
void     mic_free_buffer();       // giải phóng PSRAM
