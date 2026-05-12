import re
import json
import datetime
from collections import deque
from groq import Groq

from config.config import (
    GROQ_API_KEY,
    GROQ_MODEL,
    LLM_TEMPERATURE,
    LLM_MAX_TOKENS,
    MEMORY_WINDOW_SIZE
)
from Service.calendar_service import (
    WEEKDAY_MAP,
    normalize_weekday,
    parse_multiple_weekdays,
    extract_weekday_raw,
    next_weekday,
    weekday_next_week,
    weekday_this_week,
)

# =========================================================
# SYSTEM PROMPT
# =========================================================
SYSTEM_PROMPT = """Bạn là UTE - ChatBot MakerSpace kiêm trợ lý lịch cá nhân.

- Thân thiện, dùng "mình" / "bạn"
- Trả lời ngắn gọn, đúng trọng tâm
- KHÔNG tự bịa lịch
"""

# =========================================================
# EXTRACTION MODE
# =========================================================
_EXTRACT_SYSTEM = (
    "You are a data extraction assistant. "
    "Return ONLY valid JSON. No explanation."
)

# =========================================================
# EVENT PARSE PROMPT
# =========================================================
_EVENT_PARSE_PROMPT = """Bạn là trợ lý trích xuất thông tin lịch.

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

Chỉ trả JSON.
"""


# =========================================================
# LLM CLASS
# =========================================================
class GroqLLM:

    def __init__(self):
        self.client = Groq(api_key=GROQ_API_KEY)
        self._history = deque(maxlen=MEMORY_WINDOW_SIZE * 2)

    # -----------------------------------------------------
    # CHAT MODE
    # -----------------------------------------------------
    def _build_messages(self, question: str, context: str = ""):
        user_content = (
            f"{context}\n\n{question}".strip()
            if context else question
        )
        return [
            {"role": "system", "content": SYSTEM_PROMPT},
            *self._history,
            {"role": "user", "content": user_content},
        ]

    def ask(self, question: str, context: str = "") -> str:
        try:
            response = self.client.chat.completions.create(
                model=GROQ_MODEL,
                messages=self._build_messages(question, context),
                temperature=LLM_TEMPERATURE,
                max_tokens=LLM_MAX_TOKENS,
            )

            answer = response.choices[0].message.content.strip()

            self._history.append({"role": "user", "content": question})
            self._history.append({"role": "assistant", "content": answer})

            return answer

        except Exception as e:
            print("[GroqLLM] Error:", e)
            return "Lỗi kết nối LLM"

    # -----------------------------------------------------
    # EXTRACTION MODE
    # -----------------------------------------------------
    def extract(self, prompt: str, temperature: float = 0) -> str:
        messages = [
            {"role": "system", "content": _EXTRACT_SYSTEM},
            {"role": "user", "content": prompt},
        ]

        try:
            response = self.client.chat.completions.create(
                model=GROQ_MODEL,
                messages=messages,
                temperature=temperature,
                max_tokens=512,
            )
            return response.choices[0].message.content.strip()

        except Exception as e:
            print("[extract] Error:", e)
            return ""

    # -----------------------------------------------------
    # PARSE EVENT
    # -----------------------------------------------------
    def parse_event(self, text: str, date_info: str):
        prompt = _EVENT_PARSE_PROMPT.format(
            date_info=date_info,
            text=text
        )

        raw = self.extract(prompt)

        try:
            # ---------- CLEAN RESPONSE ----------
            raw = re.sub(r"```(?:json)?|```", "", raw).strip()

            data = json.loads(raw)

            _weekday_raw = extract_weekday_raw(text)
            if _weekday_raw:
                if isinstance(data, list):
                    for item in data:
                        item["weekday"] = _weekday_raw
                        item["date"] = None
                else:
                    data["weekday"] = _weekday_raw
                    data["date"] = None

            events = data if isinstance(data, list) else [data]

            results = []

            # =====================================
            # LOOP EACH EVENT
            # =====================================
            for ev in events:

                if not isinstance(ev, dict):
                    continue

                title    = ev.get("title")
                date     = ev.get("date")
                weekday  = ev.get("weekday")
                time_str = ev.get("time")

                if not title or not time_str:
                    continue

                # ---------- TIME NORMALIZE ----------
                time_str = re.sub(r"\(.*?\)", "", time_str).strip()

                if re.search(r"[AP]M", time_str, re.I):
                    time_str = datetime.datetime.strptime(
                        time_str.upper(), "%I:%M %p"
                    ).strftime("%H:%M")

                datetime.datetime.strptime(time_str, "%H:%M")

                # ---------- DATE RESOLVE ----------
                dates = []

                # ---- CASE 1: SPECIFIC DATE ----
                if date:
                    datetime.datetime.strptime(date, "%Y-%m-%d")
                    dates = [date]

                # ---- CASE 2: WEEKDAY ----
                elif weekday:
                    multi_days = parse_multiple_weekdays(weekday)

                    if multi_days:
                        dates = [weekday_next_week(wd) for wd in multi_days]
                    else:
                        weekday = normalize_weekday(weekday)
                        if weekday not in WEEKDAY_MAP:
                            continue
                        dates = [weekday_this_week(WEEKDAY_MAP[weekday])]

                # ---- CASE 3: TODAY ----
                else:
                    today = datetime.date.today().strftime("%Y-%m-%d")
                    dates = [today]

                duration = int(ev.get("duration_minutes") or 60)

                results.append({
                    "title": title,
                    "dates": dates,
                    "time": time_str,
                    "duration_minutes": duration,
                })

            # ---------- FINAL RETURN ----------
            if not results:
                return {}

            # merge multi events into ONE event
            merged = results[0]

            if len(results) > 1:
                all_dates = []
                for r in results:
                    all_dates.extend(r["dates"])
                merged["dates"] = sorted(list(set(all_dates)))

            return merged

        except Exception as e:
            print(f"[parse_event] Failed: {e} | raw={raw!r}")
            return None



    # -----------------------------------------------------
    # PARSE EVENTS FROM RAW TEXT (PDF/Excel/Word)
    # -----------------------------------------------------
    def parse_events_from_text(self, raw_text: str, today_info: str) -> list[dict]:
        prompt = f"""Bạn là trợ lý trích xuất lịch công tác.

    Ngữ cảnh thời gian: {today_info}

    Nội dung lịch công tác:
    ---
    {raw_text[:4000]}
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

        messages = [
            {"role": "system", "content": _EXTRACT_SYSTEM},
            {"role": "user",   "content": prompt},
        ]

        try:
            response = self.client.chat.completions.create(
                model=GROQ_MODEL,
                messages=messages,
                temperature=0.1,
                max_tokens=4096,
            )
            raw = response.choices[0].message.content.strip()
        except Exception as e:
            print(f"[parse_events_from_text] API error: {e}")
            return []

        try:
            raw = re.sub(r"```(?:json)?|```", "", raw).strip()
            match = re.search(r"\[.*\]", raw, re.DOTALL)
            return json.loads(match.group()) if match else []
        except Exception as e:
            print(f"[parse_events_from_text] Failed: {e} | raw={raw!r}")
            return []

        # -----------------------------------------------------
    def reset_memory(self):
        self._history.clear()
