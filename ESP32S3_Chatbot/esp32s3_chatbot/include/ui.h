#pragma once
#include <TFT_eSPI.h>

// ============================================================
//  ui.h — Giao diện TFT 2.8" (240x320, ILI9341)
// ============================================================

extern TFT_eSPI tft;

// Màu sắc custom (RGB565)
#define COLOR_BG        0x0208   // #030510 deep navy
#define COLOR_CYAN      0x07FF   // #00FFFF
#define COLOR_CYAN_DIM  0x0410   // dim cyan
#define COLOR_GREEN     0x07E0   // #00FF00
#define COLOR_AMBER     0xFD20   // #FFB400
#define COLOR_RED       0xF800
#define COLOR_WHITE     0xFFFF
#define COLOR_MUTED     0x39C7   // grey-blue
#define COLOR_BORDER    0x0A10
#define COLOR_BOT_BG    0x0208
#define COLOR_USER_BG   0x0109

// Trạng thái UI
typedef enum {
    STATE_IDLE = 0,
    STATE_LISTENING,
    STATE_THINKING,
    STATE_SPEAKING
} AppState;

// ── Khai báo hàm ──────────────────────────────────────────
void ui_init();
void ui_set_state(AppState state);
void ui_show_user_bubble(const char* text);
void ui_show_bot_bubble(const char* text);
void ui_stream_char(char c);
void ui_stream_end();
void ui_update_status(const char* text);
void ui_clear_chat();
void ui_draw_waveform(int16_t* samples, int count);
void ui_tick();   // gọi trong loop() để cập nhật animation
