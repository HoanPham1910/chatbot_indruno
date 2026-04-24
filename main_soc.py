import threading
import time
import datetime
import re
from flask import Flask, request, jsonify, redirect, session
from flask_sock import Sock
from google_auth_oauthlib.flow import Flow
import uuid
from Model_expander.intent_classifier import classify_intent, parse_light_command
from Model_expander.llm import GroqLLM
from Model_expander.TTS_socket import start_render_async, get_chunk as get_chunk_for_session
from Service.on_off_light import TuyaController
from Service.calendar_service import (
    get_events, format_events, get_upcoming_reminders, get_today_info,
    create_event, format_event_confirm,
)
from Service.google_auth import load_user_token, save_user_token, list_user_ids, creds_to_dict
from config.config import REMINDER_CHECK_INTERVAL, HTTP_HOST, HTTP_PORT, REMINDER_STAGES
import pytz
import struct
import os
import queue
from config.logger import log_http, log_ws, log_ask, log_bot, \
                          log_tuya, log_reminder, log_error,   \
                          log_filter, log_calendar, log_event
TIMEZONE = pytz.timezone("Asia/Ho_Chi_Minh")

# ── App setup ──────────────────────────────────────────────────────────────
app = Flask(__name__)
app.json.ensure_ascii = False
app.secret_key = "168bd119578d746b8b3767be61e611546bee9e350a2b50be515bb1c0d203f87f"
bot  = GroqLLM()
tuya = TuyaController()
sock = Sock(app)
os.environ["OAUTHLIB_INSECURE_TRANSPORT"] = "1"
SCOPES = ["https://www.googleapis.com/auth/calendar"]

# ── State ──────────────────────────────────────────────────────────────────
_reminded      = {}
_reminder_lock = threading.Lock()

_pending_reminders = []

_pending_light = {}
_light_lock    = threading.Lock()

_pending_event = {}
_event_lock    = threading.Lock()

_last_stream_time = 0.0

_reminder_audio_ready = False
_reminder_audio_lock  = threading.Lock()
_reminder_session_id  = None

_ws_clients      = set()
_ws_clients_lock = threading.Lock()

_audio_sessions      = {}
_audio_sessions_lock = threading.Lock()

# device_id -> active cancel event
_device_stream_cancel = {}
_device_lock = threading.Lock()

# session -> device
_session_device = {}
CONFIRM_YES = {"có", "đúng", "ừ", "ok", "được", "yes", "bật đi", "tắt đi", "xác nhận", "đặt đi", "tạo đi"}
CONFIRM_NO  = {"không", "thôi", "no", "hủy", "cancel", "không cần"}
FRAME_SIZE  = 4096


@app.before_request
def log_http_request():
    ip   = request.headers.get("X-Forwarded-For", request.remote_addr)
    path = request.path
    log_http(f"[HTTP] {ip} -> {path}")


# ── Calendar read helpers ──────────────────────────────────────────────────
def _detect_calendar_intent(text: str) -> dict:
    t         = text.lower()
    date_info = get_today_info()

    is_tomorrow  = any(w in t for w in ["ngày mai", "mai ", "tomorrow"])
    is_next_week = any(w in t for w in ["tuần sau", "next week"])
    is_week      = any(w in t for w in ["tuần này", "tuần tới", "week"]) and not is_next_week
    is_calendar  = any(w in t for w in [
        "lịch", "sự kiện", "có gì", "làm gì", "kế hoạch",
        "họp", "meeting", "deadline", "nhắc", "schedule",
        "hôm nay", "ngày mai", "tuần",
    ])

    if not is_calendar and not is_next_week:
        return {"fetch": False, "date_info": date_info}

    if is_next_week:
        today       = datetime.date.today()
        days_offset = (7 - today.weekday()) % 7 or 7
        days_ahead  = 6
    elif is_tomorrow:
        days_offset, days_ahead = 1, 0
    else:
        days_offset, days_ahead = 0, (6 if is_week else 0)

    return {
        "fetch":        True,
        "days_offset":  days_offset,
        "days_ahead":   days_ahead,
        "date_info":    date_info,
        "is_next_week": is_next_week,
    }


def _build_calendar_context(intent: dict, user_id: str) -> str:
    events = get_events(
        user_id,
        days_offset=intent["days_offset"],
        days_ahead=intent["days_ahead"],
    )
    label = (
        "TUẦN SAU" if intent.get("is_next_week") else
        "NGÀY MAI" if intent["days_offset"] == 1 else
        "TUẦN NÀY" if intent["days_ahead"] >= 6 else
        "HÔM NAY"
    )
    return (
        f"=== THÔNG TIN NGÀY GIỜ ===\n{intent['date_info']}\n\n"
        f"=== LỊCH {label} ===\n{format_events(events)}"
    )


# ── Calendar create helpers ───────────────────────────────────────────────

def _build_start_end(event_data: dict, date_str: str) -> tuple[datetime.datetime, datetime.datetime]:
    naive_dt = datetime.datetime.strptime(f"{date_str} {event_data['time']}", "%Y-%m-%d %H:%M")
    start_dt = TIMEZONE.localize(naive_dt)
    end_dt   = start_dt + datetime.timedelta(minutes=event_data["duration_minutes"])
    return start_dt, end_dt

# ── Response builder ───────────────────────────────────────────────────────
def _make_response(answer: str, tts: bool, device_id=None):
    if not tts:
        return jsonify({"answer": answer, "ws_url": None})

    session_id = str(uuid.uuid4())

    with _device_lock:
        _session_device[session_id] = device_id

    total = start_render_async(answer, session_id)

    with _audio_sessions_lock:
        _audio_sessions[session_id] = total

    return jsonify({
        "answer":       answer,
        "ws_url":       f"/audio/ws/{session_id}",
        "total_chunks": total,
        "session_id":   session_id,
    })


def _calc_chunk_duration(payload: bytes) -> float:
    FRAME_MS = 60
    i, count = 0, 0
    while i + 2 <= len(payload):
        frame_len = struct.unpack(">H", payload[i:i+2])[0]
        if frame_len == 0 or i + 2 + frame_len > len(payload):
            break
        count += 1
        i += 2 + frame_len
    return count * FRAME_MS / 1000.0


# ── WebSocket ──────────────────────────────────────────────────────────────
@sock.route("/audio/ws/<session_id>")
def audio_ws(ws, session_id):
    device_id = request.args.get("device_id")

    if not device_id:
        device_id = _session_device.get(session_id, "unknown_device")

    with _ws_clients_lock:
        _ws_clients.add(device_id)
        log_ws(f"[WS CONNECT] device={device_id} session={session_id}")

    try:
        with _audio_sessions_lock:
            total = _audio_sessions.pop(session_id, 0)

        if not total:
            log_ws(f"[WS] {device_id} no audio for session {session_id}")
            return

        log_ws(f"[WS] Streaming {total} chunks to {device_id}")

        for i in range(1, total + 1):
            payload = get_chunk_for_session(session_id, i, timeout=10.0)
            if not payload:
                log_ws(f"[WS] Chunk {i} skipped")
                continue

            duration   = _calc_chunk_duration(payload)
            total_size = len(payload)
            sent       = 0

            while sent < total_size:
                part = payload[sent:sent + FRAME_SIZE]
                ws.send(part)
                sent += len(part)

            log_ws(f"[WS] -> chunk {i}/{total} split ({total_size} bytes)")
            if i < total:
                time.sleep(duration * 0.85)

    except Exception as e:
        log_error(f"[WS ERROR] {device_id}: {e}")
    finally:
        with _ws_clients_lock:
            _ws_clients.discard(device_id)
            log_ws(f"[WS DISCONNECT] {device_id}")


# ── Routes ─────────────────────────────────────────────────────────────────
@app.get("/")
def health_check():
    return jsonify({"status": "ok", "message": "UTE Chatbot đang chạy"})


@app.post("/ask")
def ask():
    global _last_stream_time

    data = request.get_json(silent=True) or {}

    question = (data.get("question") or "").strip()
    tts      = data.get("tts", True)
    user_id  = data.get("user_id", "default")
    device_id = data.get("device_id", "unknown_device")


    # ── 1. BASIC SANITY CHECK ──────────────────────────────────────────────
    if not question:
        log_filter("[FILTER] empty question")
        return jsonify({"ignore": True})

    q = question.lower().strip()

    # ── 2. HALLUCINATION FILTER ────────────────────────────────────────────
    q_clean = re.sub(
        r"[^\w\sàáảãạăắằẳẵặâấầẩẫậèéẻẽẹêếềểễệ"
        r"ìíỉĩịòóỏõọôốồổỗộơớờởỡợ"
        r"ùúủũụưứừửữựỳýỷỹỵđ]",
        "",
        q.lower().strip(),
    )

    BLOCK_EXACT = {"cảm ơn", "thank you"}
    if q_clean in BLOCK_EXACT:
        return jsonify({"ignore": True})

    BLOCK_KEYWORDS = {"subscribe", "đăng ký", "theo dõi", "ghiền mì gõ"}
    if any(k in q_clean for k in BLOCK_KEYWORDS):
        return jsonify({"ignore": True})

    # ── 3. DEBOUNCE ────────────────────────────────────────────────────────
    now_ts = time.time()
    try:
        if now_ts - _last_stream_time < 0.7:
            return jsonify({"ignore": True})
    except Exception:
        pass
    _last_stream_time = now_ts

    # ── 4. USER FALLBACK ───────────────────────────────────────────────────
    if not user_id:
        users   = list_user_ids()
        user_id = users[0] if users else "default"

    log_ask(f"[ASK] user={user_id} | {question}")
    t = q

    # ══════════════════════════════════════════════════════════════════════
    #  5. PENDING CALENDAR EVENT CONFIRMATION  ←── NEW BLOCK (check first)
    # ══════════════════════════════════════════════════════════════════════
    with _event_lock:
        pending_event = dict(_pending_event)

    if pending_event:
        if any(w in t for w in CONFIRM_YES):
            with _event_lock:
                _pending_event.clear()
            try:
                weekdays = ["thứ 2","thứ 3","thứ 4","thứ 5","thứ 6","thứ 7","chủ nhật"]
                created_count = 0
                for date_str in pending_event["dates"]:
                    start_dt, end_dt = _build_start_end(pending_event, date_str)
                    create_event(user_id, summary=pending_event["title"],
                                 start_dt=start_dt, end_dt=end_dt)
                    created_count += 1

                if created_count == 1:
                    start_dt, _ = _build_start_end(pending_event, pending_event["dates"][0])
                    weekday = weekdays[start_dt.weekday()]
                    answer = (f"Đã đặt lịch '{pending_event['title']}' thành công! "
                              f"📅 {weekday} ngày {start_dt.strftime('%d/%m/%Y')} "
                              f"lúc {pending_event['time']}.")
                else:
                    answer = f"Đã đặt {created_count} lịch '{pending_event['title']}' thành công!"

            except Exception as e:
                log_error(f"[EVENT CREATE ERROR] {e}")
                answer = "Xin lỗi, mình không thể tạo sự kiện lúc này. Vui lòng thử lại."

        elif any(w in t for w in CONFIRM_NO):
            with _event_lock:
                _pending_event.clear()
            answer = "Đã hủy. Bạn cần mình giúp gì khác không?"

        else:
            start_dt, _ = _build_start_end(pending_event, pending_event["dates"][0])
            answer = format_event_confirm(
                pending_event["title"], start_dt, pending_event["duration_minutes"]
            )

        return _make_response(answer, tts, device_id)

    # ── 6. PENDING LIGHT CONFIRMATION ─────────────────────────────────────
    with _light_lock:
        pending = dict(_pending_light)

    if pending:
        if any(w in t for w in CONFIRM_YES):
            with _light_lock:
                _pending_light.clear()
            try:
                tuya.switch(pending["turn_on"])
                answer = f"Đã {'bật' if pending['turn_on'] else 'tắt'} đèn rồi nhé!"
            except Exception as e:
                log_error(f"[TUYA ERROR] {e}")
                answer = "Không kết nối được thiết bị."
        elif any(w in t for w in CONFIRM_NO):
            with _light_lock:
                _pending_light.clear()
            answer = "Mình đã hủy thao tác."
        else:
            state  = "bật" if pending["turn_on"] else "tắt"
            answer = f"Bạn có muốn {state} đèn không?"
        return _make_response(answer, tts)

    # ── 7. INTENT ROUTING ─────────────────────────────────────────────────
    intent_label = classify_intent(question)

    # ── 7a. Light control ─────────────────────────────────────────────────
    if intent_label == "on_off_den":
        turn_on = parse_light_command(question)
        with _light_lock:
            _pending_light["turn_on"] = turn_on
        answer = f"Bạn có muốn {'bật' if turn_on else 'tắt'} đèn không?"
        return _make_response(answer, tts)

    # ── 7b. Create calendar event  ←── NEW BRANCH ─────────────────────────
    if intent_label == "tao_lich":
        event_data = bot.parse_event(question, get_today_info())

        if event_data:
            with _event_lock:
                _pending_event.update(event_data)

            dates    = event_data["dates"]
            weekdays = ["thứ 2","thứ 3","thứ 4","thứ 5","thứ 6","thứ 7","chủ nhật"]

            if len(dates) == 1:
                start_dt, _ = _build_start_end(event_data, dates[0])
                date_label  = f"{weekdays[start_dt.weekday()]} ngày {start_dt.strftime('%d/%m/%Y')}"
            else:
                first = TIMEZONE.localize(datetime.datetime.strptime(f"{dates[0]} {event_data['time']}", "%Y-%m-%d %H:%M"))
                last  = TIMEZONE.localize(datetime.datetime.strptime(f"{dates[-1]} {event_data['time']}", "%Y-%m-%d %H:%M"))
                date_label = f"{weekdays[first.weekday()]} đến {weekdays[last.weekday()]} ({len(dates)} ngày)"

            answer = (
                f"Bạn muốn đặt lịch: '{event_data['title']}'\n"
                f"📅 {date_label} lúc {event_data['time']}, "
                f"thời lượng {event_data['duration_minutes']} phút. Xác nhận không?"
            )
        else:
            answer = "Mình chưa hiểu rõ lịch bạn muốn đặt. Bạn có thể nói rõ tên sự kiện, ngày và giờ không?"

        return _make_response(answer, tts)

    # ── 7c. Calendar query + LLM ───────────────────────────────────────────
    cal_intent = _detect_calendar_intent(question)

    try:
        if cal_intent["fetch"]:
            context = _build_calendar_context(cal_intent, user_id)
        else:
            context = f"=== THÔNG TIN NGÀY GIỜ ===\n{cal_intent['date_info']}"
    except Exception as e:
        log_error(f"[CALENDAR ERROR] {e}")
        context = f"=== THÔNG TIN NGÀY GIỜ ===\n{cal_intent['date_info']}"

    try:
        answer = bot.ask(question, context)
    except Exception as e:
        log_error(f"[LLM ERROR] {e}")
        answer = "Xin lỗi, mình đang gặp lỗi xử lý."

    log_bot(f"[BOT] {answer}")
    return _make_response(answer, tts)


# ── Reminder endpoints ─────────────────────────────────────────────────────
@app.get("/reminders")
def get_reminders():
    with _reminder_lock:
        reminders = list(_pending_reminders)
        _pending_reminders.clear()
    return jsonify({"reminders": reminders})


@app.get("/reminder/check")
def reminder_check():
    global _reminder_audio_ready, _reminder_session_id
    with _reminder_audio_lock:
        ready      = _reminder_audio_ready
        session_id = _reminder_session_id
        _reminder_audio_ready = False
        _reminder_session_id  = None

    if ready and session_id:
        return jsonify({
            "has_audio":    True,
            "session_id":   session_id,
            "ws_url":       f"/audio/ws/{session_id}",
            "total_chunks": _audio_sessions.get(session_id, 0),
        })
    return jsonify({"has_audio": False})


# ── OAuth ──────────────────────────────────────────────────────────────────
@app.route("/login")
def login():
    user_id = request.args.get("user_id", "default")
    flow = Flow.from_client_secrets_file(
        "Token/client_secret_web.json",
        scopes=SCOPES,
        redirect_uri="https://untapped-oxidation-expend.ngrok-free.dev/oauth2callback",
    )
    auth_url, state = flow.authorization_url(
        access_type="offline",
        prompt="consent",
        include_granted_scopes="true",
    )
    session["state"]   = state
    session["user_id"] = user_id
    if hasattr(flow, "code_verifier") and flow.code_verifier:
        session["code_verifier"] = flow.code_verifier
    return redirect(auth_url)


@app.route("/oauth2callback")
def oauth2callback():
    user_id = session.get("user_id", "default")
    flow = Flow.from_client_secrets_file(
        "Token/client_secret_web.json",
        scopes=SCOPES,
        state=session["state"],
        redirect_uri="https://untapped-oxidation-expend.ngrok-free.dev/oauth2callback",
    )
    if "code_verifier" in session:
        flow.code_verifier = session["code_verifier"]

    from urllib.parse import urlparse, urlunparse
    parsed = urlparse(request.url)
    correct_url = urlunparse((
        "https",
        "untapped-oxidation-expend.ngrok-free.dev",
        parsed.path, parsed.params, parsed.query, parsed.fragment,
    ))
    flow.fetch_token(authorization_response=correct_url)
    creds = flow.credentials
    save_user_token(user_id, creds_to_dict(creds))
    return f"Google Calendar connected for user <b>{user_id}</b>"


# ── Reminder background loop ───────────────────────────────────────────────
def _reminder_loop():
    log_reminder(f"[REMINDER] Loop started — interval={REMINDER_CHECK_INTERVAL}s")
    while True:
        for uid in list_user_ids():
            try:
                for minutes_before, template in REMINDER_STAGES:
                    for event in get_upcoming_reminders(uid, minutes_before=minutes_before):
                        eid   = event.get("id")
                        title = event.get("summary", "(Không có tiêu đề)")

                        already = _reminded.get(eid, set())
                        if minutes_before in already:
                            continue

                        raw_msg    = template.format(title=title)
                        session_id = str(uuid.uuid4())
                        total      = start_render_async(raw_msg, session_id)

                        with _audio_sessions_lock:
                            _audio_sessions[session_id] = total

                        global _reminder_audio_ready, _reminder_session_id
                        with _reminder_audio_lock:
                            _reminder_audio_ready = True
                            _reminder_session_id  = session_id

                        already.add(minutes_before)
                        _reminded[eid] = already
                        log_reminder(f"[REMINDER] user={uid} | -{minutes_before}m | {raw_msg}")

            except Exception as e:
                log_reminder(f"[REMINDER] user={uid} error: {e}")

        time.sleep(REMINDER_CHECK_INTERVAL)


if __name__ == "__main__":
    threading.Thread(target=_reminder_loop, daemon=True).start()
    app.run(host=HTTP_HOST, port=HTTP_PORT, debug=False, threaded=True, use_reloader=False)