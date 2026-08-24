import re
import datetime
import pytz

from Service.on_off_light import DEVICES
from Service.calendar_service import (
    get_events,
    format_events,
    get_today_info,
)

TIMEZONE = pytz.timezone("Asia/Ho_Chi_Minh")


def _parse_device_numbers(text: str) -> list[int] | None:
    raw_numbers = re.findall(r"\b(\d+)\b", text or "")

    results = []

    for num_str in raw_numbers:
        num = int(num_str)

        if num in DEVICES:
            results.append(num)
            continue

        if len(num_str) > 1:
            digits = [int(d) for d in num_str]
            valid_digits = [d for d in digits if d in DEVICES]

            if valid_digits:
                results.extend(valid_digits)

    results = sorted(set(results))

    return results if results else None


def _detect_calendar_intent(text: str) -> dict:
    t = (text or "").lower()
    date_info = get_today_info()

    is_tomorrow = any(w in t for w in ["ngày mai", "mai ", "tomorrow"])
    is_next_week = any(w in t for w in ["tuần sau", "next week"])
    is_week = any(w in t for w in ["tuần này", "tuần tới", "week"]) and not is_next_week

    is_calendar = any(w in t for w in [
        "lịch",
        "sự kiện",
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
        "tuần",
    ])

    if not is_calendar and not is_next_week:
        return {
            "fetch": False,
            "date_info": date_info,
        }

    if is_next_week:
        today = datetime.date.today()
        days_offset = (7 - today.weekday()) % 7 or 7
        days_ahead = 6

    elif is_tomorrow:
        days_offset = 1
        days_ahead = 0

    else:
        days_offset = 0
        days_ahead = 6 if is_week else 0

    return {
        "fetch": True,
        "days_offset": days_offset,
        "days_ahead": days_ahead,
        "date_info": date_info,
        "is_next_week": is_next_week,
    }


def _build_calendar_context(intent: dict, user_id: str) -> str:
    events = get_events(
        user_id,
        days_offset=intent["days_offset"],
        days_ahead=intent["days_ahead"],
    )

    if intent.get("is_next_week"):
        label = "TUẦN SAU"
    elif intent["days_offset"] == 1:
        label = "NGÀY MAI"
    elif intent["days_ahead"] >= 6:
        label = "TUẦN NÀY"
    else:
        label = "HÔM NAY"

    return (
        f"=== THÔNG TIN NGÀY GIỜ ===\n{intent['date_info']}\n\n"
        f"=== LỊCH {label} ===\n{format_events(events)}"
    )


def _build_start_end(
    event_data: dict,
    date_str: str
) -> tuple[datetime.datetime, datetime.datetime]:
    naive_dt = datetime.datetime.strptime(
        f"{date_str} {event_data['time']}",
        "%Y-%m-%d %H:%M"
    )

    start_dt = TIMEZONE.localize(naive_dt)
    end_dt = start_dt + datetime.timedelta(
        minutes=event_data["duration_minutes"]
    )

    return start_dt, end_dt


# Alias nếu file khác import không có dấu _
parse_device_numbers = _parse_device_numbers
detect_calendar_intent = _detect_calendar_intent
build_calendar_context = _build_calendar_context
build_start_end = _build_start_end
