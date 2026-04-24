import datetime
import pytz
import re
from google.auth.transport.requests import Request
from google.oauth2.credentials import Credentials
from googleapiclient.discovery import build
from Service.google_auth import load_user_token, save_user_token, creds_to_dict
from config.config import (
    GOOGLE_CREDENTIALS_FILE, GOOGLE_TOKEN_FILE,
    GOOGLE_CALENDAR_ID, REMINDER_MINUTES_BEFORE, REMINDER_CHECK_INTERVAL
)

# Full access (read + write) – token đã được cấp khi OAuth với scope calendar
SCOPES   = ["https://www.googleapis.com/auth/calendar"]
TIMEZONE = pytz.timezone("Asia/Ho_Chi_Minh")

WEEKDAY_VI = ["thứ 2", "thứ 3", "thứ 4", "thứ 5", "thứ 6", "thứ 7", "chủ nhật"]



WEEKDAY_MAP = {
    "thứ hai": 0,
    "thứ ba": 1,
    "thứ tư": 2,
    "thứ năm": 3,
    "thứ sáu": 4,
    "thứ bảy": 5,
    "chủ nhật": 6,
}


def normalize_weekday(text: str | None) -> str | None:
    if not text:
        return None
    text = text.lower().strip()
    aliases = {
        "thứ 2": "thứ hai", "t2": "thứ hai",
        "thứ 3": "thứ ba",  "t3": "thứ ba",
        "thứ 4": "thứ tư",  "t4": "thứ tư",
        "thứ 5": "thứ năm", "t5": "thứ năm",
        "thứ 6": "thứ sáu", "t6": "thứ sáu",
        "thứ 7": "thứ bảy", "t7": "thứ bảy",
        "cn": "chủ nhật",   "chủ nhật": "chủ nhật",
    }
    return aliases.get(text, text)


def parse_multiple_weekdays(text: str) -> list[int]:
    if not text:
        return []
    text = text.lower().replace("tới", "đến").replace("-", " đến ")
    results = []

    if "đến" in text:
        try:
            start, end = text.split("đến")
            start = normalize_weekday(start.strip())
            end   = normalize_weekday(end.strip())
            if start in WEEKDAY_MAP and end in WEEKDAY_MAP:
                s, e = WEEKDAY_MAP[start], WEEKDAY_MAP[end]
                return list(range(s, e + 1)) if s <= e else list(range(s, 7)) + list(range(0, e + 1))
        except Exception:
            pass

    for p in re.split(r"[,\s]+", text):
        wd = normalize_weekday(p)
        if wd in WEEKDAY_MAP:
            results.append(WEEKDAY_MAP[wd])

    return list(set(results))


def extract_weekday_raw(text: str) -> str | None:
    text_lower = text.lower()

    range_pattern = re.compile(
        r"(thứ\s*[2-7]|thứ\s*(hai|ba|tư|năm|sáu|bảy)|chủ\s*nhật|cn)"
        r"\s*(đến|tới|-)\s*"
        r"(thứ\s*[2-7]|thứ\s*(hai|ba|tư|năm|sáu|bảy)|chủ\s*nhật|cn)",
        re.IGNORECASE,
    )
    m = range_pattern.search(text_lower)
    if m:
        return m.group(0)

    list_pattern = re.compile(
        r"(?:thứ\s*[2-7]|thứ\s*(?:hai|ba|tư|năm|sáu|bảy)|chủ\s*nhật|cn)"
        r"(?:\s*(?:,|và)\s*(?:thứ\s*[2-7]|thứ\s*(?:hai|ba|tư|năm|sáu|bảy)|chủ\s*nhật|cn))+",
        re.IGNORECASE,
    )
    m = list_pattern.search(text_lower)
    if m:
        return m.group(0)

    single_pattern = re.compile(
        r"thứ\s*[2-7]|thứ\s*(?:hai|ba|tư|năm|sáu|bảy)|chủ\s*nhật|cn",
        re.IGNORECASE,
    )
    m = single_pattern.search(text_lower)
    if m:
        return m.group(0)

    return None


def next_weekday(target_weekday: int) -> str:
    today = datetime.date.today()
    days_ahead = target_weekday - today.weekday()
    if days_ahead <= 0:
        days_ahead += 7
    return (today + datetime.timedelta(days=days_ahead)).strftime("%Y-%m-%d")


def weekday_next_week(target_weekday: int) -> str:
    today = datetime.date.today()
    next_monday = today - datetime.timedelta(days=today.weekday()) + datetime.timedelta(days=7)
    return (next_monday + datetime.timedelta(days=target_weekday)).strftime("%Y-%m-%d")


def weekday_this_week(target_weekday: int) -> str:
    today = datetime.date.today()
    days_ahead = target_weekday - today.weekday()
    if days_ahead < 0:
        days_ahead += 7
    return (today + datetime.timedelta(days=days_ahead)).strftime("%Y-%m-%d")

# ── Internal helpers ───────────────────────────────────────────────────────

def _get_service(user_id: str):
    token = load_user_token(user_id)

    if not token:
        from Service.google_auth import list_user_ids
        all_users = list_user_ids()
        if all_users:
            print(f"[CALENDAR] user_id='{user_id}' không có token, fallback → '{all_users[0]}'")
            token = load_user_token(all_users[0])
        if not token:
            raise Exception("Chưa có user nào connect Google Calendar")

    creds = Credentials(**token)

    if creds.expired and creds.refresh_token:
        creds.refresh(Request())
        save_user_token(user_id, creds_to_dict(creds))

    return build("calendar", "v3", credentials=creds)


def _now() -> datetime.datetime:
    return datetime.datetime.now(tz=TIMEZONE)


# ── Public read API ────────────────────────────────────────────────────────

def get_today_info() -> str:
    now = _now()
    weekday = WEEKDAY_VI[now.weekday()]
    return f"Hôm nay là {weekday}, ngày {now.strftime('%d/%m/%Y')}."


def get_events(
    user_id: str,
    days_offset: int = 0,
    days_ahead: int = 0,
    max_results: int = 10,
) -> list[dict]:
    service = _get_service(user_id)
    now     = _now()
    base    = now + datetime.timedelta(days=days_offset)
    start   = base.replace(hour=0, minute=0, second=0, microsecond=0)
    end     = (start + datetime.timedelta(days=days_ahead + 1)).replace(
                  hour=23, minute=59, second=59)

    result = service.events().list(
        calendarId   = GOOGLE_CALENDAR_ID,
        timeMin      = start.isoformat(),
        timeMax      = end.isoformat(),
        maxResults   = max_results,
        singleEvents = True,
        orderBy      = "startTime",
    ).execute()

    return result.get("items", [])


def format_events(events: list[dict]) -> str:
    if not events:
        return "Không có sự kiện nào."

    lines = []
    for e in events:
        title = e.get("summary", "(Không có tiêu đề)")
        start = e["start"].get("dateTime") or e["start"].get("date")
        try:
            dt       = datetime.datetime.fromisoformat(start).astimezone(TIMEZONE)
            weekday  = WEEKDAY_VI[dt.weekday()]
            time_str = dt.strftime(f"{weekday} %d/%m %H:%M")
        except Exception:
            time_str = start
        lines.append(f"• {time_str} — {title}")

    return "\n".join(lines)


def get_upcoming_reminders(user_id: str, minutes_before: int = 15) -> list[dict]:
    service = _get_service(user_id)
    now     = _now()
    buffer  = datetime.timedelta(seconds=REMINDER_CHECK_INTERVAL / 2)
    time_min = now - buffer
    time_max = now + datetime.timedelta(minutes=minutes_before) + buffer

    result = service.events().list(
        calendarId   = GOOGLE_CALENDAR_ID,
        timeMin      = time_min.isoformat(),
        timeMax      = time_max.isoformat(),
        singleEvents = True,
        orderBy      = "startTime",
    ).execute()

    target     = now + datetime.timedelta(minutes=minutes_before)
    candidates = []
    for e in result.get("items", []):
        start_str = e["start"].get("dateTime")
        if not start_str:
            continue
        try:
            event_start = datetime.datetime.fromisoformat(start_str).astimezone(TIMEZONE)
            if abs((event_start - target).total_seconds()) <= (REMINDER_CHECK_INTERVAL / 2):
                candidates.append(e)
        except Exception:
            continue

    return candidates


# ── Public write API ───────────────────────────────────────────────────────

def create_event(
    user_id: str,
    summary: str,
    start_dt: datetime.datetime,
    end_dt: datetime.datetime,
    description: str = "",
) -> dict:
    service = _get_service(user_id)

    event_body = {
        "summary": summary,
        "description": description,
        "start": {
            "dateTime": start_dt.isoformat(),
            "timeZone": "Asia/Ho_Chi_Minh",
        },
        "end": {
            "dateTime": end_dt.isoformat(),
            "timeZone": "Asia/Ho_Chi_Minh",
        },
    }

    created = service.events().insert(
        calendarId=GOOGLE_CALENDAR_ID,
        body=event_body,
    ).execute()

    print(f"[CALENDAR] Created event id={created.get('id')} summary={summary}")
    return created


def format_event_confirm(summary: str, start_dt: datetime.datetime, duration_minutes: int) -> str:
    weekday  = WEEKDAY_VI[start_dt.weekday()]
    date_str = start_dt.strftime(f"{weekday} ngày %d/%m/%Y")
    time_str = start_dt.strftime("%H:%M")
    return (
        f"Bạn muốn đặt lịch: '{summary}'\n"
        f"{date_str} lúc {time_str}, "
        f"thời lượng {duration_minutes} phút.\n"
        f"Xác nhận không?"
    )