// ============================================================
//  ui.cpp — Giao diện TFT 2.8" ILI9341 (240×320)
// ============================================================
#include "ui.h"
#include "config.h"
#include <TFT_eSPI.h>

TFT_eSPI tft;

// ── Layout constants ─────────────────────────────────────
#define SCR_W       240
#define SCR_H       320
#define STATUSBAR_H  18
#define AVATAR_Y     22
#define AVATAR_CX   120
#define AVATAR_CY    80   // centre Y của avatar
#define WAVE_Y      138
#define WAVE_H       28
#define CHAT_Y      172
#define CHAT_H      120
#define BOTTOM_Y    300
#define BOTTOM_H     20

// ── State ────────────────────────────────────────────────
static AppState  _state      = STATE_IDLE;
static uint32_t  _anim_tick  = 0;
static uint8_t   _anim_frame = 0;
static bool      _eye_blink  = false;

// Chat bubble buffer (2 dòng: user + bot)
static char _user_text[80] = "";
static char _bot_text[120] = "";
static bool _streaming      = false;
static int  _stream_len     = 0;

// Waveform
static int16_t _wave_bars[24] = {0};

// ── Màu theo state ───────────────────────────────────────
static uint16_t stateColor() {
    switch (_state) {
        case STATE_LISTENING: return COLOR_GREEN;
        case STATE_THINKING:  return COLOR_AMBER;
        case STATE_SPEAKING:  return COLOR_CYAN;
        default:              return COLOR_CYAN_DIM;
    }
}

static const char* stateLabel() {
    switch (_state) {
        case STATE_LISTENING: return "LISTENING";
        case STATE_THINKING:  return "THINKING...";
        case STATE_SPEAKING:  return "SPEAKING";
        default:              return "READY";
    }
}

// ─────────────────────────────────────────────────────────
//  Vẽ avatar robot (64×64 pixel) tại (cx-32, y)
// ─────────────────────────────────────────────────────────
static void drawRobot(int cx, int y, uint16_t eyeColor, bool blink) {
    int x = cx - 32;
    // Thân đầu
    tft.fillRoundRect(x+4, y,    56, 46, 6, COLOR_BG);
    tft.drawRoundRect(x+4, y,    56, 46, 6, stateColor());
    // Tai trái / phải
    tft.fillRoundRect(x,   y+8,  6,  18, 2, COLOR_BG);
    tft.drawRoundRect(x,   y+8,  6,  18, 2, stateColor());
    tft.fillRoundRect(x+58,y+8,  6,  18, 2, COLOR_BG);
    tft.drawRoundRect(x+58,y+8,  6,  18, 2, stateColor());
    // Anten
    tft.drawLine(cx, y, cx, y-8, stateColor());
    tft.fillCircle(cx, y-10, 3, stateColor());
    // Mắt trái
    tft.fillRoundRect(x+8,  y+10, 18, 12, 3, TFT_BLACK);
    if (!blink) tft.fillRoundRect(x+10, y+12, 14, 8, 2, eyeColor);
    else        tft.fillRect(x+10, y+15, 14, 2, eyeColor);   // nhắm
    tft.fillRect(x+12, y+13, 4, 4, TFT_WHITE); // shine
    // Mắt phải
    tft.fillRoundRect(x+38, y+10, 18, 12, 3, TFT_BLACK);
    if (!blink) tft.fillRoundRect(x+40, y+12, 14, 8, 2, eyeColor);
    else        tft.fillRect(x+40, y+15, 14, 2, eyeColor);
    tft.fillRect(x+42, y+13, 4, 4, TFT_WHITE);
    // Miệng
    tft.fillRoundRect(x+12, y+30, 40, 8, 3, TFT_BLACK);
    if (_state == STATE_SPEAKING) {
        // miệng động
        int mw = 8 + (_anim_frame % 4) * 6;
        tft.fillRoundRect(x+12 + (40-mw)/2, y+32, mw, 4, 2, stateColor());
    } else {
        tft.fillRoundRect(x+16, y+32, 32, 4, 2, eyeColor);
    }
}

// ─────────────────────────────────────────────────────────
//  Status bar
// ─────────────────────────────────────────────────────────
static void drawStatusBar() {
    tft.fillRect(0, 0, SCR_W, STATUSBAR_H, COLOR_BORDER);
    tft.drawFastHLine(0, STATUSBAR_H, SCR_W, stateColor());
    // Tên
    tft.setTextColor(COLOR_CYAN, COLOR_BORDER);
    tft.setTextSize(1);
    tft.setCursor(6, 5);
    tft.print("XIAOBOT AI");
    // State text phải
    tft.setTextColor(stateColor(), COLOR_BORDER);
    int tx = SCR_W - strlen(stateLabel())*6 - 6;
    tft.setCursor(tx, 5);
    tft.print(stateLabel());
}

// ─────────────────────────────────────────────────────────
//  Waveform bars
// ─────────────────────────────────────────────────────────
static void drawWaveform() {
    tft.fillRect(0, WAVE_Y, SCR_W, WAVE_H, COLOR_BG);
    int barW = 4, gap = 5;
    int totalW = 24 * (barW + gap) - gap;
    int startX = (SCR_W - totalW) / 2;
    uint16_t col = stateColor();
    for (int i = 0; i < 24; i++) {
        int h = _wave_bars[i];
        if (h < 2) h = 2;
        if (h > WAVE_H - 2) h = WAVE_H - 2;
        int bx = startX + i * (barW + gap);
        int by = WAVE_Y + (WAVE_H - h) / 2;
        tft.fillRoundRect(bx, by, barW, h, 1, col);
    }
}

// ─────────────────────────────────────────────────────────
//  Animated waveform (khi không có audio thật)
// ─────────────────────────────────────────────────────────
static void animateWaveform() {
    static const uint8_t pattern[24] = {
        2,5,10,16,22,18,14,20,24,20,14,8,
        12,20,24,18,12,16,22,16,10,6,4,2
    };
    for (int i = 0; i < 24; i++) {
        int offset = (i + _anim_frame) % 24;
        if (_state == STATE_LISTENING || _state == STATE_SPEAKING) {
            _wave_bars[i] = pattern[offset];
        } else {
            _wave_bars[i] = 2;
        }
    }
}

// ─────────────────────────────────────────────────────────
//  Chat bubbles (khu vực 240×120 px)
// ─────────────────────────────────────────────────────────
static void drawChatArea() {
    tft.fillRect(0, CHAT_Y, SCR_W, CHAT_H, COLOR_BG);
    // Đường phân cách
    tft.drawFastHLine(0, CHAT_Y, SCR_W, COLOR_BORDER);

    tft.setTextSize(1);
    int y = CHAT_Y + 6;

    // Bot bubble
    if (_bot_text[0]) {
        // Label
        tft.setTextColor(COLOR_CYAN, COLOR_BG);
        tft.setCursor(6, y); tft.print("BOT");
        y += 10;
        // Bubble background
        int bh = 28;
        tft.fillRoundRect(4, y, SCR_W - 8, bh, 4, COLOR_BOT_BG);
        tft.drawRoundRect(4, y, SCR_W - 8, bh, 4, COLOR_CYAN_DIM);
        tft.setTextColor(0xAEFF, COLOR_BOT_BG);  // light blue text
        // Word-wrap đơn giản (max 36 ký tự/dòng)
        char line1[37] = {0}, line2[37] = {0};
        int len = strlen(_bot_text);
        if (len <= 36) {
            strncpy(line1, _bot_text, 36);
        } else {
            strncpy(line1, _bot_text, 36);
            strncpy(line2, _bot_text + 36, 36);
        }
        tft.setCursor(8, y + 5);  tft.print(line1);
        tft.setCursor(8, y + 15); tft.print(line2);
        // Cursor nhấp nháy khi streaming
        if (_streaming && (_anim_frame % 4 < 2)) {
            tft.fillRect(8 + _stream_len * 6, y + 5, 4, 8, COLOR_CYAN);
        }
        y += bh + 6;
    }

    // User bubble
    if (_user_text[0]) {
        tft.setTextColor(COLOR_GREEN, COLOR_BG);
        int lx = SCR_W - strlen("YOU")*6 - 6;
        tft.setCursor(lx, y); tft.print("YOU");
        y += 10;
        int bh = 18;
        int bw = min((int)strlen(_user_text) * 6 + 12, SCR_W - 8);
        int bx = SCR_W - bw - 4;
        tft.fillRoundRect(bx, y, bw, bh, 4, COLOR_USER_BG);
        tft.drawRoundRect(bx, y, bw, bh, 4, 0x03A0);
        tft.setTextColor(0x97F0, COLOR_USER_BG);  // light green
        tft.setCursor(bx + 6, y + 5);
        // cắt text nếu quá dài
        char tmp[32] = {0};
        strncpy(tmp, _user_text, 31);
        tft.print(tmp);
    }
}

// ─────────────────────────────────────────────────────────
//  Bottom bar
// ─────────────────────────────────────────────────────────
static void drawBottomBar() {
    tft.fillRect(0, BOTTOM_Y, SCR_W, BOTTOM_H, COLOR_BORDER);
    tft.drawFastHLine(0, BOTTOM_Y, SCR_W, stateColor());
    // Mic icon
    uint16_t micCol = (_state == STATE_LISTENING) ? COLOR_GREEN : COLOR_MUTED;
    tft.fillCircle(20, BOTTOM_Y + 10, 6, micCol);
    tft.setTextColor(TFT_BLACK, micCol);
    tft.setCursor(17, BOTTOM_Y + 7); tft.print("M");
    // Hint text
    tft.setTextColor(COLOR_MUTED, COLOR_BORDER);
    tft.setCursor(34, BOTTOM_Y + 6);
    if (_state == STATE_IDLE)      tft.print("Hold BTN0 to speak");
    if (_state == STATE_LISTENING) tft.print("Listening...      ");
    if (_state == STATE_THINKING)  tft.print("Processing...     ");
    if (_state == STATE_SPEAKING)  tft.print("Speaking...       ");
    // WiFi dot
    tft.fillCircle(SCR_W - 8, BOTTOM_Y + 10, 3, COLOR_GREEN);
}

// ─────────────────────────────────────────────────────────
//  Thinking spinner (hiển thị thay avatar khi thinking)
// ─────────────────────────────────────────────────────────
static void drawThinkingSpinner(int cx, int cy) {
    // Xóa vùng avatar
    tft.fillCircle(cx, cy, 34, COLOR_BG);
    // Vẽ vòng tròn spinner
    for (int i = 0; i < 8; i++) {
        float angle = (i * 45 + _anim_frame * 15) * 3.14159f / 180.0f;
        int dx = (int)(cos(angle) * 28);
        int dy = (int)(sin(angle) * 28);
        uint8_t alpha = (i * 32) % 256;
        uint16_t col = (alpha > 128) ? COLOR_AMBER : COLOR_BORDER;
        tft.fillCircle(cx + dx, cy + dy, 3, col);
    }
}

// ─────────────────────────────────────────────────────────
//  PUBLIC API
// ─────────────────────────────────────────────────────────

void ui_init() {
    tft.init();
    tft.setRotation(0);          // portrait 240×320
    tft.fillScreen(COLOR_BG);
    tft.setTextWrap(false);

    // Boot screen
    tft.setTextColor(COLOR_CYAN, COLOR_BG);
    tft.setTextSize(2);
    tft.setCursor(40, 130);  tft.print("XIAOBOT");
    tft.setTextSize(1);
    tft.setTextColor(COLOR_MUTED, COLOR_BG);
    tft.setCursor(54, 155);  tft.print("ESP32-S3 AI");
    tft.setCursor(36, 170);  tft.print("Connecting WiFi...");

    // Diagnostics: print display ID and do a quick color flash
    uint32_t tid = tft.readcommand32(0x04);
    Serial.printf("[UI] TFT initialized 240x320, ReadID=0x%X\n", tid);
    if (tid == 0) {
        Serial.println("[UI] WARNING: TFT readcommand32 returned 0 - check wiring and User_Setup defines");
    }
    // Quick flash to ensure drawing works (white -> background)
    tft.fillScreen(TFT_WHITE);
    delay(150);
    tft.fillScreen(COLOR_BG);
}

void ui_set_state(AppState state) {
    _state = state;
    // Vẽ lại toàn bộ khi state thay đổi
    tft.fillScreen(COLOR_BG);
    drawStatusBar();
    drawChatArea();
    drawBottomBar();
    // Vẽ avatar lần đầu
    uint16_t eyeCol = stateColor();
    drawRobot(AVATAR_CX, AVATAR_Y, eyeCol, false);
    Serial.printf("[UI] State → %s\n", stateLabel());
}

void ui_show_user_bubble(const char* text) {
    strncpy(_user_text, text, sizeof(_user_text) - 1);
    _user_text[sizeof(_user_text) - 1] = '\0';
    _bot_text[0] = '\0';
    _streaming    = false;
    _stream_len   = 0;
    drawChatArea();
}

void ui_show_bot_bubble(const char* text) {
    strncpy(_bot_text, text, sizeof(_bot_text) - 1);
    _bot_text[sizeof(_bot_text) - 1] = '\0';
    _streaming  = false;
    drawChatArea();
}

// Gọi từng ký tự khi streaming
void ui_stream_char(char c) {
    if (_stream_len < (int)sizeof(_bot_text) - 1) {
        _bot_text[_stream_len++] = c;
        _bot_text[_stream_len]   = '\0';
    }
    _streaming = true;
    drawChatArea();
}

void ui_stream_end() {
    _streaming = false;
    drawChatArea();
}

void ui_update_status(const char* text) {
    // Cập nhật dòng hint trên bottom bar
    tft.setTextColor(COLOR_MUTED, COLOR_BORDER);
    tft.setTextSize(1);
    tft.setCursor(34, BOTTOM_Y + 6);
    tft.print(text);
}

void ui_clear_chat() {
    _user_text[0] = '\0';
    _bot_text[0]  = '\0';
    _stream_len   = 0;
    _streaming    = false;
    drawChatArea();
}

void ui_draw_waveform(int16_t* samples, int count) {
    // Tính amplitude mỗi band
    int band = count / 24;
    for (int i = 0; i < 24; i++) {
        int32_t sum = 0;
        for (int j = 0; j < band; j++) {
            sum += abs(samples[i * band + j]);
        }
        _wave_bars[i] = map(sum / band, 0, 32768, 2, WAVE_H - 2);
    }
    drawWaveform();
}

// Gọi trong loop() ~30ms một lần
void ui_tick() {
    static uint32_t last = 0;
    uint32_t now = millis();
    if (now - last < 80) return;  // ~12fps
    last = now;
    _anim_frame++;

    // Blink mắt mỗi 3 giây
    _eye_blink = (_anim_frame % 38 == 0);

    // Vẽ lại avatar và waveform mỗi frame
    if (_state == STATE_THINKING) {
        drawThinkingSpinner(AVATAR_CX, AVATAR_CY);
    } else {
        drawRobot(AVATAR_CX, AVATAR_Y, stateColor(), _eye_blink);
    }

    animateWaveform();
    drawWaveform();
    drawStatusBar();
    drawBottomBar();
}
