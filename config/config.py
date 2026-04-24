# === GROQ ===
GROQ_API_KEY    = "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"
GROQ_MODEL      = "llama-3.1-8b-instant"
LLM_TEMPERATURE = 0.1
LLM_MAX_TOKENS  = 200
REMINDER_CHECK_INTERVAL = 60 
# === MEMORY ===
MEMORY_WINDOW_SIZE = 5

# === HTTP SERVER ===
HTTP_HOST = "0.0.0.0"
HTTP_PORT = 8019

# === GOOGLE CALENDAR ===
GOOGLE_CREDENTIALS_FILE = "Token/credentials.json"   # tải từ Google Cloud Console
GOOGLE_TOKEN_FILE       = "Token/token.json"          # tự sinh sau lần đăng nhập đầu
GOOGLE_CALENDAR_ID      = "primary"             # "primary" = lịch chính tài khoản
REMINDER_MINUTES_BEFORE = 20                    # nhắc trước bao nhiêu phút
REMINDER_CHECK_INTERVAL = 60                    # kiểm tra lịch mỗi X giây
REMINDER_STAGES = [
    (20, "Còn 20 phút nữa bạn sẽ {title}. Nhớ chuẩn bị sớm nhé!"),
    (15, "Còn 15 phút nữa bạn sẽ {title}. Chuẩn bị nhé!"),
    (10, "Còn 10 phút nữa bạn sẽ {title}. Mau nhanh chóng chuẩn bị nhé!"),
    (5,  "Còn 5 phút nữa bạn sẽ {title}. Đến giờ rồi đó!"),
]
NGROK_AUTHTOKEN = "377AHsre7oM9I9sGCj7MKKmUNDr_545LbtommQL8Wq7Bi4tV6"