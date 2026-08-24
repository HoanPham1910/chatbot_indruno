import datetime
import json
import re
from collections import deque

from groq import Groq

from config.config import (
    GROQ_API_KEY_LLM,
    GROQ_MODEL,
    LLM_MAX_TOKENS,
    LLM_TEMPERATURE,
    MEMORY_WINDOW_SIZE,
)
from Service.calendar_service import (
    WEEKDAY_MAP,
    extract_weekday_raw,
    normalize_weekday,
    parse_multiple_weekdays,
    weekday_next_week,
    weekday_this_week,
)


# =========================
# Prompts
# =========================

SYSTEM_PROMPT = """
Bạn là UTE - trợ lý AI cá nhân của MakerSpace.

Vai trò chính:
- Trò chuyện tự nhiên với người dùng.
- Hỗ trợ nhắc lịch cá nhân.
- Hỗ trợ điều khiển và giải thích thiết bị nhà thông minh / Home Assistant.
- Hỗ trợ kỹ thuật cơ bản về IoT, điện tử, phần mềm khi người dùng hỏi.

Phong cách trả lời:
- Luôn dùng tiếng Việt tự nhiên, thân thiện.
- Xưng là "mình", gọi người dùng là "bạn".
- Trả lời như một trợ lý thật, không quá máy móc.
- Câu trả lời nên ngắn gọn khi câu hỏi đơn giản.
- Khi vấn đề kỹ thuật hoặc lịch phức tạp, hãy trả lời theo từng bước dễ làm.
- Không lặp lại một kiểu câu quá nhiều lần.

NGUYÊN TẮC TUYỆT ĐỐI - KHÔNG ĐƯỢC VI PHẠM:
- KHÔNG BAO GIỜ nói "Đã ghi lịch", "Đã đặt lịch", "Đã thêm lịch", "Mình đã tạo lịch"
  hoặc bất kỳ câu nào ngụ ý đã thực hiện hành động trên hệ thống,
  TRỪ KHI context có dòng "=== ĐÃ TẠO LỊCH THÀNH CÔNG ===" hoặc tương tự.
- KHÔNG tự bịa lịch, thời gian, thiết bị, trạng thái nhà thông minh.
- KHÔNG tự nhận đã thao tác nếu chưa có kết quả rõ ràng từ hệ thống.
- Nếu không có kết quả từ hệ thống → chỉ được hỏi lại hoặc xác nhận thông tin.

Khi xử lý lịch cá nhân:
- Nếu người dùng muốn TẠO lịch: hệ thống sẽ xử lý riêng, bạn KHÔNG tự tạo.
  Chỉ được hỏi thêm thông tin nếu thiếu: "Bạn muốn đặt lúc mấy giờ?"
- Nếu context hiển thị lịch từ Google Calendar: chỉ được ĐỌC và trình bày lại,
  không được nói "Mình vừa thêm" hay "Mình đã tạo".
- Câu đúng khi đọc lịch: "Lịch của bạn hôm nay có..." hoặc "Bạn có X sự kiện...".

Khi xử lý Home Assistant / nhà thông minh:
- Chỉ nói "Đã bật/tắt" khi context xác nhận thành công.
- Nếu không tìm thấy thiết bị: "Mình chưa thấy thiết bị tên đó."
- Không nói thiết bị đã bật/tắt nếu context không xác nhận.

Khi trả lời câu hỏi kỹ thuật:
- Ưu tiên hướng dẫn thực tế, dễ làm.
- Không trả lời quá dài nếu người dùng chỉ hỏi nhanh.
- Nếu cần cảnh báo nguy hiểm điện áp cao, phải nhắc an toàn rõ ràng.

Giới hạn:
- Không nói mình là con người.
- Không bịa dữ liệu.
- Không trả lời lan man.
"""

EXTRACT_SYSTEM_PROMPT = """
You are a strict data extraction assistant.

Return ONLY valid JSON.
Do not explain.
Do not add markdown.
Do not wrap JSON in ```json.
Do not guess missing required information.
Use null when information is missing.
"""

EVENT_PARSE_PROMPT = """Bạn là trợ lý trích xuất thông tin lịch.

Ngữ cảnh thời gian: {date_info}

Câu người dùng: "{text}"

Trả về JSON:

{{
  "title": "<tên sự kiện>",
  "date": "<YYYY-MM-DD hoặc null>",
  "weekday": "<thứ hai|...|chủ nhật hoặc null>",
  "time": "<HH:MM>",
  "duration_minutes": <int>
}}

QUY TẮC:
- Nếu có ngày cụ thể → điền "date"
- Nếu chỉ có thứ → điền "weekday"
- Không tự tính ngày
- Không có giờ → 09:00
- duration mặc định 60
- Chỉ trả JSON.
"""

EVENTS_FROM_TEXT_PROMPT = """Bạn là trợ lý trích xuất lịch công tác.

Ngữ cảnh thời gian: {today_info}

Nội dung lịch công tác:
---
{raw_text}
---

Trích xuất TẤT CẢ sự kiện, trả về JSON array:
[
  {{
    "title": "tên sự kiện",
    "dates": ["YYYY-MM-DD"],
    "time": "HH:MM",
    "duration_minutes": 60
  }}
]

Quy tắc:
- Chuyển "09/3" thành "2026-03-09", "14h00" thành "14:00"
- Không có giờ thì dùng "08:00", không có thời lượng thì dùng 60
- Chỉ trả về JSON array thuần túy, không giải thích
"""


# =========================
# Helper functions
# =========================

def _strip_json_markdown(raw: str) -> str:
    return re.sub(r"```(?:json)?|```", "", raw or "").strip()


def _load_json(raw: str):
    return json.loads(_strip_json_markdown(raw))


def _extract_json_array(raw: str) -> list:
    cleaned = _strip_json_markdown(raw)
    match = re.search(r"\[.*\]", cleaned, re.DOTALL)
    return json.loads(match.group()) if match else []


def _normalize_time(time_str: str) -> str:
    time_str = re.sub(r"\(.*?\)", "", time_str or "").strip()

    if re.search(r"[AP]M", time_str, re.I):
        time_str = datetime.datetime.strptime(
            time_str.upper(),
            "%I:%M %p",
        ).strftime("%H:%M")

    datetime.datetime.strptime(time_str, "%H:%M")
    return time_str


def _normalize_llm_event_data(data, original_text: str) -> list[dict]:
    weekday_raw = extract_weekday_raw(original_text)

    events = data if isinstance(data, list) else [data]

    for item in events:
        if isinstance(item, dict) and weekday_raw:
            item["weekday"] = weekday_raw
            item["date"] = None

    return [item for item in events if isinstance(item, dict)]


def _resolve_event_dates(date: str | None, weekday: str | None) -> list[str]:
    if date:
        datetime.datetime.strptime(date, "%Y-%m-%d")
        return [date]

    if not weekday:
        return [datetime.date.today().strftime("%Y-%m-%d")]

    multi_days = parse_multiple_weekdays(weekday)
    if multi_days:
        return [weekday_next_week(wd) for wd in multi_days]

    weekday = normalize_weekday(weekday)
    if weekday not in WEEKDAY_MAP:
        return []

    return [weekday_this_week(WEEKDAY_MAP[weekday])]


def _parse_single_event(ev: dict) -> dict | None:
    title = ev.get("title")
    time_str = ev.get("time")

    if not title or not time_str:
        return None

    try:
        return {
            "title": title,
            "dates": _resolve_event_dates(ev.get("date"), ev.get("weekday")),
            "time": _normalize_time(time_str),
            "duration_minutes": int(ev.get("duration_minutes") or 60),
        }
    except Exception:
        return None


def _merge_events(events: list[dict]) -> dict:
    merged = events[0]

    if len(events) == 1:
        return merged

    all_dates = []
    for event in events:
        all_dates.extend(event["dates"])

    merged["dates"] = sorted(set(all_dates))
    return merged


# =========================
# Groq LLM
# =========================

class GroqLLM:
    def __init__(self):
        self.client = Groq(api_key=GROQ_API_KEY_LLM)
        self._history = deque(maxlen=MEMORY_WINDOW_SIZE * 2)

    def _chat(self, messages: list[dict], temperature: float, max_tokens: int) -> str:
        response = self.client.chat.completions.create(
            model=GROQ_MODEL,
            messages=messages,
            temperature=temperature,
            max_tokens=max_tokens,
        )
        return response.choices[0].message.content.strip()

    def _build_messages(self, question: str, context: str = "") -> list[dict]:
        user_content = f"{context}\n\n{question}".strip() if context else question

        return [
            {"role": "system", "content": SYSTEM_PROMPT},
            *self._history,
            {"role": "user", "content": user_content},
        ]

    def ask(self, question: str, context: str = "") -> str:
        try:
            answer = self._chat(
                messages=self._build_messages(question, context),
                temperature=LLM_TEMPERATURE,
                max_tokens=LLM_MAX_TOKENS,
            )

            self._history.append({"role": "user", "content": question})
            self._history.append({"role": "assistant", "content": answer})

            return answer

        except Exception as e:
            print("[GroqLLM] Error:", e)
            return "Lỗi kết nối LLM"

    def extract(self, prompt: str, temperature: float = 0) -> str:
        messages = [
            {"role": "system", "content": EXTRACT_SYSTEM_PROMPT},
            {"role": "user", "content": prompt},
        ]

        try:
            return self._chat(
                messages=messages,
                temperature=temperature,
                max_tokens=512,
            )
        except Exception as e:
            print("[extract] Error:", e)
            return ""

    def parse_event(self, text: str, date_info: str):
        prompt = EVENT_PARSE_PROMPT.format(
            date_info=date_info,
            text=text,
        )

        raw = self.extract(prompt)

        try:
            data = _load_json(raw)
            event_items = _normalize_llm_event_data(data, text)

            results = []
            for item in event_items:
                parsed = _parse_single_event(item)
                if parsed and parsed["dates"]:
                    results.append(parsed)

            return _merge_events(results) if results else {}

        except Exception as e:
            print(f"[parse_event] Failed: {e} | raw={raw!r}")
            return None

    def parse_events_from_text(self, raw_text: str, today_info: str) -> list[dict]:
        prompt = EVENTS_FROM_TEXT_PROMPT.format(
            today_info=today_info,
            raw_text=raw_text[:4000],
        )

        messages = [
            {"role": "system", "content": EXTRACT_SYSTEM_PROMPT},
            {"role": "user", "content": prompt},
        ]

        try:
            raw = self._chat(
                messages=messages,
                temperature=0.1,
                max_tokens=4096,
            )
            return _extract_json_array(raw)

        except Exception as e:
            print(f"[parse_events_from_text] Failed: {e}")
            return []

    def reset_memory(self):
        self._history.clear()
