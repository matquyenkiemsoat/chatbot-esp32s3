"""
server.py — Python backend cho ESP32-S3 Chatbot
Chạy: pip install flask openai && python server.py

ESP32 gửi POST /chat với JSON {"message": "..."}
Server trả về JSON {"reply": "..."}
"""

from flask import Flask, request, jsonify
import openai
import os

app = Flask(__name__)

# Cấu hình OpenAI
openai.api_key = os.getenv("OPENAI_API_KEY", "sk-...")

SYSTEM_PROMPT = (
    "Bạn là XiaoBot, trợ lý AI thân thiện chạy trên ESP32-S3. "
    "Trả lời ngắn gọn tối đa 2-3 câu, bằng tiếng Việt. "
    "Không dùng markdown hay ký tự đặc biệt."
)

# Lưu lịch sử chat (per session đơn giản)
chat_history = []

@app.route("/chat", methods=["POST"])
def chat():
    data = request.json
    user_msg = data.get("message", "").strip()
    if not user_msg:
        return jsonify({"error": "empty message"}), 400

    # Thêm vào history
    chat_history.append({"role": "user", "content": user_msg})
    if len(chat_history) > 8:
        chat_history.pop(0)

    try:
        messages = [{"role": "system", "content": SYSTEM_PROMPT}] + chat_history

        response = openai.chat.completions.create(
            model="gpt-4o",
            messages=messages,
            max_tokens=200,
            temperature=0.7,
        )
        reply = response.choices[0].message.content.strip()
        chat_history.append({"role": "assistant", "content": reply})

        print(f"[USER] {user_msg}")
        print(f"[BOT]  {reply}\n")
        return jsonify({"reply": reply})

    except Exception as e:
        print(f"[ERROR] {e}")
        return jsonify({"reply": "Lỗi server. Thử lại sau."}), 500


@app.route("/transcribe", methods=["POST"])
def transcribe():
    """Nhận file WAV → Whisper STT → trả về text"""
    if "file" not in request.files:
        return jsonify({"error": "no file"}), 400

    f = request.files["file"]
    try:
        transcript = openai.audio.transcriptions.create(
            model="whisper-1",
            file=f,
            language="vi"
        )
        text = transcript.text.strip()
        print(f"[STT] {text}")
        return jsonify({"text": text})

    except Exception as e:
        print(f"[STT ERROR] {e}")
        return jsonify({"text": ""}), 500


@app.route("/pipeline", methods=["POST"])
def pipeline():
    """Nhận WAV → STT → Chat → trả về cả text + reply"""
    if "file" not in request.files:
        return jsonify({"error": "no file"}), 400

    f = request.files["file"]
    try:
        # STT
        transcript = openai.audio.transcriptions.create(
            model="whisper-1", file=f, language="vi"
        )
        user_text = transcript.text.strip()

        # Chat
        chat_history.append({"role": "user", "content": user_text})
        messages = [{"role": "system", "content": SYSTEM_PROMPT}] + chat_history

        response = openai.chat.completions.create(
            model="gpt-4o", messages=messages, max_tokens=200
        )
        reply = response.choices[0].message.content.strip()
        chat_history.append({"role": "assistant", "content": reply})

        print(f"[STT]  {user_text}")
        print(f"[CHAT] {reply}\n")
        return jsonify({"text": user_text, "reply": reply})

    except Exception as e:
        return jsonify({"error": str(e)}), 500


@app.route("/health", methods=["GET"])
def health():
    return jsonify({"status": "ok", "model": "gpt-4o"})


if __name__ == "__main__":
    print("=" * 50)
    print("  XiaoBot Python Server")
    print("  http://0.0.0.0:5000")
    print("  Set OPENAI_API_KEY env var trước khi chạy")
    print("=" * 50)
    app.run(host="0.0.0.0", port=5000, debug=False)
