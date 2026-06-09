# ESP32-S3 Voice Chatbot

**ESP32-S3 N16R8 + TFT 2.8" ILI9341 + INMP441 mic → Whisper STT → GPT-4o**

---

## Sơ đồ nối dây

### TFT ILI9341 2.8"
| TFT  | ESP32-S3 | Ghi chú            |
|------|----------|--------------------|
| VCC  | 3.3V     |                    |
| GND  | GND      |                    |
| CS   | GPIO15   |                    |
| RST  | GPIO5    |                    |
| DC   | GPIO23   |                    |
| MOSI | GPIO20   | SPI2 MOSI          |
| SCK  | GPIO21   | SPI2 SCLK          |
| MISO | GPIO19   | SPI2 MISO          |
| LED  | 3.3V     | Không cần GPIO BL  |

### Touch XPT2046 (cùng SPI bus)
| Touch | ESP32-S3 |
|-------|----------|
| T_CS  | GPIO14   |
| T_IRQ | GPIO15   |
| CLK   | GPIO21   |
| MOSI  | GPIO20   |
| MISO  | GPIO19   |

### INMP441 Microphone (I2S0)
| INMP441 | ESP32-S3 | Ghi chú               |
|---------|----------|-----------------------|
| VCC     | 3.3V     |                       |
| GND     | GND      |                       |
| WS      | GPIO4    | Word Select           |
| SCK     | GPIO18   | Serial Clock          |
| SD      | GPIO17   | Serial Data (output)  |
| L/R     | GND      | Chọn kênh Left        |

---

## Cài đặt

### 1. Chỉnh config.h
```cpp
#define WIFI_SSID      "TEN_WIFI"
#define WIFI_PASSWORD  "MAT_KHAU"
#define OPENAI_API_KEY "sk-..."
```

### 2. Build & Upload trong PlatformIO
```
Ctrl+Alt+B  → Build
Ctrl+Alt+U  → Upload
Ctrl+Alt+S  → Serial Monitor
```

### 3. (Tuỳ chọn) Chạy Python server
```bash
pip install flask openai
set OPENAI_API_KEY=sk-...       # Windows
export OPENAI_API_KEY=sk-...    # Linux/Mac
python server.py
```
Sau đó trong config.h:
```cpp
#define USE_PYTHON_SERVER  true
#define PYTHON_SERVER_URL  "http://IP_MAY_TINH:5000/chat"
```

---

## Cách dùng
1. Nhấn giữ nút **BOOT (GPIO0)** → TFT hiển thị "LISTENING"
2. Nói câu hỏi vào mic INMP441
3. Thả nút → ESP32 gửi WAV lên Whisper
4. Text hiện lên TFT → GPT-4o trả lời
5. Câu trả lời stream từng chữ lên màn hình

---

## Cấu trúc project
```
ESP32S3_Chatbot/
├── platformio.ini      ← cấu hình board + lib
├── server.py           ← Python backend (tuỳ chọn)
├── include/
│   ├── config.h        ← WiFi, API key, pin numbers
│   ├── ui.h
│   ├── mic.h
│   └── ai_client.h
└── src/
    ├── main.cpp        ← state machine chính
    ├── ui.cpp          ← TFT display + animation
    ├── mic.cpp         ← INMP441 I2S → PSRAM WAV
    └── ai_client.cpp   ← Whisper STT + GPT-4o
```

---

## Troubleshoot

| Triệu chứng | Nguyên nhân | Fix |
|-------------|-------------|-----|
| Màn hình trắng | LED cắm 3.3V chưa | Kiểm tra dây LED |
| Màn hình đen | DC/RST sai | Kiểm tra GPIO23, GPIO5 |
| MIC không ghi | WS/SCK sai | Kiểm tra GPIO4, GPIO18, GPIO17 |
| STT timeout | WiFi chậm / API key sai | Check Serial monitor |
| PSRAM not found | firmware không đúng | platformio.ini: qio_opi |
