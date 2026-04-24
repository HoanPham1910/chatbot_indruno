import re

# ── Light control patterns ─────────────────────────────────────────────────
LIGHT_PATTERNS = [
    r"\b(bật|tắt|mở|đóng)\s*(đèn|đèn điện|đèn phòng|bóng đèn)",
    r"\b(turn\s*(on|off)|switch\s*(on|off))\s*(light|lamp|bulb)",
    r"\bđèn\b.*(bật|tắt|mở)",
    r"(bật|tắt).*(đèn)",
]

# ── Calendar creation patterns ─────────────────────────────────────────────
CREATE_CALENDAR_PATTERNS = [
    # Đặt / thêm / tạo lịch
    r"\b(đặt|thêm|tạo|lên|thêm vào)\s*(lịch|cuộc hẹn|sự kiện|meeting|họp|nhắc|reminder)",
    r"\b(nhắc\s*tôi|remind\s*me)\b",
    r"\b(schedule|book|set)\s*(a\s*)?(meeting|event|appointment|reminder)\b",
    # "lịch + động từ hành động" – ví dụ: "lịch họp lúc 3 giờ"
    r"\blịch\s+\w+\s+(lúc|vào|lúc vào|lúc lúc)\b",
    # Động từ rõ ràng
    r"\b(đặt\s+hẹn|ghi\s+lịch|add\s+event)\b",
]

INTENTS = ["giao_tiep", "on_off_den", "tao_lich"]


def classify_intent(text: str) -> str:
    lower = text.lower().strip()

    for pattern in LIGHT_PATTERNS:
        if re.search(pattern, lower):
            return "on_off_den"

    for pattern in CREATE_CALENDAR_PATTERNS:
        if re.search(pattern, lower):
            return "tao_lich"

    return "giao_tiep"


def parse_light_command(text: str) -> bool:
    lower = text.lower()
    off_words = ["tắt", "turn off", "switch off", "off", "đóng"]
    for w in off_words:
        if w in lower:
            return False
    return True  