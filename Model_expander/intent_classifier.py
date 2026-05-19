import re


def normalize_text(text: str):

    text = text.lower().strip()

    replace_map = {
        # speech lỗi
        "tô đèn": "đèn",
        "cái đèn": "đèn",

        # polite words
        "giùm": "",
        "giúp": "",
        "dùm": "",
        "hộ": "",
        "cho tôi": "",
        "cho em": "",
        "giúp tôi": "",

        # number words
        "một": "1",
        "hai": "2",
        "ba": "3",
        "bốn": "4",
        "năm": "5",
        "sáu": "6",
        "bảy": "7",
        "tám": "8",
        "chín": "9",
        "mười": "10",
        "hai mươi": "20",
        "ba ba" : "33",
        "ba mươi": "30",
        "bốn mươi": "40",
        "năm mươi": "50",
        "sáu mươi": "60",
        "bảy mươi": "70",
    }

    # replace dài trước (tránh bốn -> 4 phá bốn mươi)
    for k in sorted(replace_map, key=len, reverse=True):
        text = text.replace(k, replace_map[k])

    return text
# ── Light control patterns ─────────────────────────────────────────────────
LIGHT_PATTERNS = [
    # "mở/bật/tắt ... đèn" – cho phép có từ xen giữa (vd: "mở dùm tôi đèn 35")
    r"\b(bọt|bọc|bật|tắc|tắt|mở|đóng|giúp|dùm|hộ)\b.{0,20}\b(đèn|đỉnh|đầy|đề|để|điện|đèn điện|đèn phòng|bóng đèn)\b",
    # "đèn ... bật/tắt/mở" – thứ tự ngược
    r"\b(đèn|đèn điện|đèn phòng|bóng đèn)\b.{0,20}\b(bật|tắt|mở|đóng)\b",
    # English
    r"\b(turn\s*(on|off)|switch\s*(on|off))\s*(light|lamp|bulb)\b",
    r"\b(light|lamp|bulb).*(turn|switch).*(on|off)\b",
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


def parse_light_command(text):

    t = normalize_text(text)

    if re.search(r"\b(bật|mở|on)\b", t):
        return True

    if re.search(r"\b(tắt|đóng|off)\b", t):
        return False

    return None
def is_calendar_create_intent(text: str) -> bool:
    return classify_intent(text) == "tao_lich"

def is_calendar_query_intent(text: str) -> bool:
    t = text.lower().strip()

    keywords = [
        "lịch",
        "sự kiện",
        "đặt lịch",
        "lệch",
        "lực",
        "có gì",
        "làm gì",
        "kế hoạch",
        "họp",
        "meeting",
        "deadline",
        "nhắc",
        "schedule",
        "hôm nay",
        "ngày mai",
        "tuần này",
        "tuần sau",
        "tuần tới",
        "next week",
        "tomorrow",
    ]

    return any(k in t for k in keywords)


def need_calendar_user(text: str) -> bool:
    return is_calendar_create_intent(text) or is_calendar_query_intent(text)