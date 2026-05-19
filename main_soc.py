import threading
import time
import datetime
import pdfplumber
import re
from flask import Flask, request, jsonify, redirect, session, render_template
from flask_sock import Sock
from google_auth_oauthlib.flow import Flow
import uuid
from Model_expander.intent_classifier import (
    classify_intent,
    parse_light_command,
    normalize_text,
    need_calendar_user,
)
from Model_expander.llm import GroqLLM
from Model_expander.TTS_socket import start_render_async, get_chunk as get_chunk_for_session
from Service.on_off_light import (
    TuyaController,
    switch_device, switch_multiple, switch_all, DEVICES,
)
from Service.calendar_service import (
    get_events, format_events, get_upcoming_reminders, get_today_info,
    create_event, format_event_confirm,
)
from Service.google_auth import load_user_token, list_user_ids, creds_to_dict
from config.config import REMINDER_CHECK_INTERVAL, HTTP_HOST, HTTP_PORT, REMINDER_STAGES
import pytz
import struct
import os
import queue
from config.logger import log_http, log_ws, log_ask, log_bot, \
                          log_tuya, log_reminder, log_error,   \
                          log_filter, log_calendar, log_event
from werkzeug.utils import secure_filename
from Model_expander.database import (
    save_login_to_db,
    claim_device_key,
    is_device_key_used,
    DeviceKeyAlreadyUsed,
    release_device_key,
    check_device_key_valid_for_login,
    get_device_key_by_gmail,
    get_gmail_by_device_key,
    get_user_device_key_status,
)



TIMEZONE = pytz.timezone("Asia/Ho_Chi_Minh")

# ── App setup ──────────────────────────────────────────────────────────────
app = Flask(__name__)
app.json.ensure_ascii = False
app.secret_key = "168bd119578d746b8b3767be61e611546bee9e350a2b50be515bb1c0d203f87f"
bot  = GroqLLM()
tuya = TuyaController()
sock = Sock(app)
os.environ["OAUTHLIB_INSECURE_TRANSPORT"] = "1"
SCOPES = [
    "https://www.googleapis.com/auth/calendar",
    "https://www.googleapis.com/auth/userinfo.profile",
    "https://www.googleapis.com/auth/userinfo.email",
    "openid",
]
UPLOAD_FOLDER = os.path.join(os.path.dirname(os.path.abspath(__file__)), "uploads")
os.makedirs(UPLOAD_FOLDER, exist_ok=True)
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
_reminder_audio_queue = {}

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

def extract_text_from_pdf(path: str) -> str:
    pages = []
    with pdfplumber.open(path) as pdf:
        for page in pdf.pages:
            text = page.extract_text()
            if text:
                pages.append(text)
    return "\n".join(pages)

@app.before_request
def log_http_request():
    ip   = request.headers.get("X-Forwarded-For", request.remote_addr)
    path = request.path
    log_http(f"[HTTP] {ip} -> {path}")

# ── Light device number parser ─────────────────────────────────────────────
def _parse_device_numbers(text: str) -> list[int] | None:
    raw_numbers = re.findall(r"\b(\d+)\b", text)

    results = []

    for num_str in raw_numbers:
        num = int(num_str)

        # nếu tồn tại device thật
        if num in DEVICES:
            results.append(num)
            continue

        # nếu KHÔNG tồn tại → tách digit
        if len(num_str) > 1:
            digits = [int(d) for d in num_str]
            valid_digits = [d for d in digits if d in DEVICES]

            if valid_digits:
                results.extend(valid_digits)

    # remove duplicate + sort
    results = sorted(set(results))

    return results if results else None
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
def security_page():
    return render_template("device_key.html")


@app.post("/")
def security_submit():
    device_key = request.form.get("device_key", "").strip().upper()

    # 1. Kiểm tra key có tồn tại và claimed = yes không
    result = check_device_key_valid_for_login(device_key)

    if not result["ok"]:
        return render_template(
            "device_key.html",
            error=result["message"],
            device_key=device_key
        )

    # 2. Kiểm tra key đã gắn với Gmail khác trong user_ai chưa
    if is_device_key_used(device_key):
        return render_template(
            "device_key.html",
            error="Thiết bị này đã được sử dụng bởi tài khoản khác",
            device_key=device_key
        )

    # 3. Login theo mode nhập key mới
    session["login_mode"] = "new_key"
    session["pending_device_key"] = device_key

    print("DEVICE KEY:", device_key)

    return render_template("login.html")
@app.get("/app")
def app_page():
    return render_template("app.html")

@app.post("/ask")
def ask():
    global _last_stream_time

    data = request.get_json(silent=True) or {}

    question = (data.get("question") or "").strip()
    tts      = data.get("tts", True)

    device_id = (
        data.get("device_id")
        or data.get("device_key")
        or "unknown_device"
    )

    device_id = str(device_id).strip().upper()

    # Chỉ cần Gmail/user_id khi dùng chức năng Calendar
    user_id = None

    if need_calendar_user(question):
        user_id = get_gmail_by_device_key(device_id)

        if not user_id:
            return _make_response(
                "Bạn cần liên kết Gmail của bạn thông qua Website trước khi dùng tính năng đặt lịch thông qua GoogleCalendar",
                tts,
                device_id
            )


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

    BLOCK_KEYWORDS = {"subscribe", "đăng ký", "theo dõi", "ghiền mì gõ", "Hãy kể cho bác nghe kênh lalaschool Để không bỏ lỡ những video hấp dẫn"}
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

    log_ask(f"[ASK] user={user_id} | {question}")
    t = q

    # ══════════════════════════════════════════════════════════════════════
    #  5. PENDING CALENDAR EVENT CONFIRMATION  ←── NEW BLOCK (check first)
    # ══════════════════════════════════════════════════════════════════════
    with _event_lock:
        pending_event = _pending_event.get(device_id)

    if pending_event:
        if any(w in t for w in CONFIRM_YES):
            with _event_lock:
                _pending_event.pop(device_id, None)

            try:
                weekdays = ["thứ 2","thứ 3","thứ 4","thứ 5","thứ 6","thứ 7","chủ nhật"]
                created_count = 0

                event_user_id = pending_event.get("user_id") or user_id

                for date_str in pending_event["dates"]:
                    start_dt, end_dt = _build_start_end(pending_event, date_str)

                    create_event(
                        event_user_id,
                        summary=pending_event["title"],
                        start_dt=start_dt,
                        end_dt=end_dt
                    )

                    created_count += 1

                if created_count == 1:
                    start_dt, _ = _build_start_end(pending_event, pending_event["dates"][0])
                    weekday = weekdays[start_dt.weekday()]
                    answer = (
                        f"Đã đặt lịch '{pending_event['title']}' thành công! "
                        f"📅 {weekday} ngày {start_dt.strftime('%d/%m/%Y')} "
                        f"lúc {pending_event['time']}."
                    )
                else:
                    answer = f"Đã đặt {created_count} lịch '{pending_event['title']}' thành công!"

            except Exception as e:
                log_error(f"[EVENT CREATE ERROR] {e}")
                answer = "Xin lỗi, mình không thể tạo sự kiện lúc này. Vui lòng thử lại."

        elif any(w in t for w in CONFIRM_NO):
            with _event_lock:
                _pending_event.pop(device_id, None)

            answer = "Đã hủy. Bạn cần mình giúp gì khác không?"

        else:
            start_dt, _ = _build_start_end(pending_event, pending_event["dates"][0])
            answer = format_event_confirm(
                pending_event["title"],
                start_dt,
                pending_event["duration_minutes"]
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
                turn_on  = pending["turn_on"]
                devices = pending.get("devices")

                if not devices:
                    with _light_lock:
                        _pending_light.clear()
                    return _make_response(
                        "Mình chưa rõ bạn muốn điều khiển đèn nào.",
                        tts,
                        device_id
                    ) 

                if devices is None:
                    switch_all(tuya, turn_on)
                    target = "tất cả đèn"
                elif len(devices) == 1:

                    result = switch_device(tuya, devices[0], turn_on)

                    if result == "offline":
                        answer = (
                            "Hiện tại đèn đang bị mất tín hiệu, "
                            "xin vui lòng bạn chờ trong giây lát hoặc sang vị trí khác ngồi nha."
                        )
                    else:
                        target = f"đèn số {devices[0]}"
                        answer = f"Đã {'bật' if turn_on else 'tắt'} {target} rồi nhé!"
                else:
                    switch_multiple(tuya, devices, turn_on)
                    target = f"đèn số {', '.join(map(str, devices))}"

                answer = f"Đã {'bật' if turn_on else 'tắt'} {target} rồi nhé!"
            except Exception as e:
                log_error(f"[TUYA ERROR] {e}")
                answer = "Không kết nối được thiết bị."

        elif any(w in t for w in CONFIRM_NO):
            with _light_lock:
                _pending_light.clear()
            answer = "Mình đã hủy thao tác."

        else:
            turn_on  = pending["turn_on"]
            devices  = pending.get("devices")
            if devices is None:
                return _make_response(
                    "Bạn muốn bật đèn số mấy?",
                    tts
                )
            elif len(devices) == 1:
                target = f"đèn số {devices[0]}"
            else:
                target = f"đèn số {', '.join(map(str, devices))}"
            answer = f"Bạn có muốn {'bật' if turn_on else 'tắt'} {target} không?"

        return _make_response(answer, tts)

    # ── 7. INTENT ROUTING ─────────────────────────────────────────────────
    intent_label = classify_intent(question)
    need_calendar = need_calendar_user(question)
    # ── 7a. Light control ─────────────────────────────────────────────────
    if intent_label == "on_off_den":


        turn_on      = parse_light_command(question)
        normalized_q = normalize_text(question)
        devices      = _parse_device_numbers(normalized_q)

     
        if devices is None:
            # Kiểm tra có số trong câu không
            raw_numbers = re.findall(r"\b(\d+)\b", normalized_q)
            if raw_numbers:
                # Có số nhưng không tồn tại trong hệ thống
                answer = f"Đèn số {', '.join(raw_numbers)} không tồn tại trong hệ thống. Các đèn hiện có từ số {min(DEVICES)} đến {max(DEVICES)}."
            else:
                answer = "Bạn muốn bật đèn số mấy?"
            return _make_response(answer, tts, device_id)

        with _light_lock:
            _pending_light.clear()
            _pending_light.update({
                "turn_on": turn_on,
                "devices": devices
            })

        if len(devices) == 1:
            target = f"đèn số {devices[0]}"
        else:
            target = f"đèn số {', '.join(map(str, devices))}"

        answer = f"Bạn có muốn {'bật' if turn_on else 'tắt'} {target} không?"
        return _make_response(answer, tts, device_id)
    # ── 7b. Create calendar event  ←── NEW BRANCH ─────────────────────────
    if intent_label == "tao_lich":
        event_data = bot.parse_event(question, get_today_info())

        if event_data:
            event_data["user_id"] = user_id
            event_data["device_id"] = device_id

            with _event_lock:
                _pending_event[device_id] = event_data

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
    device_id = (
        request.args.get("device_id")
        or request.args.get("device_key")
        or request.headers.get("x-device-id")
        or request.headers.get("x-device-key")
        or ""
    ).strip().upper()

    if not device_id:
        return jsonify({
            "has_audio": False,
            "message": "missing device_id"
        })

    with _reminder_audio_lock:
        queue = _reminder_audio_queue.get(device_id, [])

        if not queue:
            return jsonify({
                "has_audio": False
            })

        item = queue.pop(0)

        if not queue:
            _reminder_audio_queue.pop(device_id, None)

    session_id = item["session_id"]

    return jsonify({
        "has_audio": True,
        "session_id": session_id,
        "ws_url": f"/audio/ws/{session_id}?device_id={device_id}",
        "total_chunks": item["total_chunks"],
        "message": item.get("message", "")
    })


def _user_folder(user_id: str) -> str:
    """Tạo folder riêng cho từng user."""
    # Dùng email làm tên folder, thay @ và . cho an toàn
    safe_id = user_id.replace("@", "_at_").replace(".", "_")
    folder  = os.path.join(UPLOAD_FOLDER, safe_id)
    os.makedirs(folder, exist_ok=True)
    return folder


@app.post("/api/upload")
def api_upload():
    files   = request.files.getlist("files")
    user_id = request.headers.get("x-user-email", session.get("user_id", "default"))

    if not files:
        return jsonify({"success": False, "message": "Không có file"}), 400

    user_folder = _user_folder(user_id)   # ← folder riêng
    all_created, all_failed = [], []

    for file in files:
        filename  = secure_filename(file.filename)
        save_path = os.path.join(user_folder, filename)   # ← lưu vào folder user
        file.save(save_path)

        try:
            raw_text = extract_text_from_pdf(save_path)
        except Exception as e:
            all_failed.append({"file": filename, "reason": str(e)})
            continue

        if not raw_text.strip():
            all_failed.append({"file": filename, "reason": "File trống"})
            continue

        try:
            events = bot.parse_events_from_text(raw_text, get_today_info())
        except Exception as e:
            all_failed.append({"file": filename, "reason": f"Parse lỗi: {e}"})
            continue

        for ev in events:
            try:
                for date_str in ev["dates"]:
                    naive = datetime.datetime.strptime(
                        f"{date_str} {ev['time']}", "%Y-%m-%d %H:%M"
                    )
                    start = TIMEZONE.localize(naive)
                    end   = start + datetime.timedelta(minutes=ev["duration_minutes"])
                    create_event(user_id, summary=ev["title"], start_dt=start, end_dt=end)
                    all_created.append({
                        "title": ev["title"],
                        "date":  date_str,
                        "time":  ev["time"],
                    })
            except Exception as e:
                log_error(f"[UPLOAD AUTO] {ev.get('title')}: {e}")
                all_failed.append({"file": filename, "reason": ev.get("title", "?")})

    return jsonify({"success": True, "created": len(all_created),
                    "failed": len(all_failed), "events": all_created})


@app.get("/api/files")
def api_files():
    user_id     = request.headers.get("x-user-email", session.get("user_id", "default"))
    user_folder = _user_folder(user_id)   # ← chỉ đọc folder của user này

    files = []
    for fname in os.listdir(user_folder):
        path = os.path.join(user_folder, fname)
        if os.path.isfile(path):
            files.append({
                "filename":     fname,
                "originalName": fname,
                "size":         os.path.getsize(path),
                "uploadedAt":   os.path.getmtime(path) * 1000,
            })
    return jsonify({"success": True, "files": files})


@app.delete("/api/files/<filename>")
def api_delete_file(filename):
    user_id     = request.headers.get("x-user-email", session.get("user_id", "default"))
    user_folder = _user_folder(user_id)   # ← chỉ xóa trong folder của user này
    path        = os.path.join(user_folder, secure_filename(filename))
    if os.path.exists(path):
        os.remove(path)
    return jsonify({"success": True})

@app.post("/api/ocr-preview")
def api_ocr_preview():
    file = request.files.get("file")
    if not file:
        return jsonify({"success": False, "message": "Không có file"}), 400

    filename  = secure_filename(file.filename)
    save_path = os.path.join(UPLOAD_FOLDER, filename)
    file.save(save_path)

    # Đọc text từ PDF
    raw_text = extract_text_from_pdf(save_path)
    if not raw_text.strip():
        return jsonify({"success": False, "message": "Không đọc được nội dung"}), 422

    # LLM parse ra list events
    events = bot.parse_events_from_text(raw_text, get_today_info())

    return jsonify({"success": True, "events": events})


@app.post("/api/ocr-confirm")
def api_ocr_confirm():
    data    = request.get_json(silent=True) or {}
    user_id = data.get("user_id", "default")
    events  = data.get("events", [])

    created, failed = [], []

    for ev in events:
        try:
            for date_str in ev["dates"]:
                naive = datetime.datetime.strptime(
                    f"{date_str} {ev['time']}", "%Y-%m-%d %H:%M"
                )
                start = TIMEZONE.localize(naive)
                end   = start + datetime.timedelta(minutes=ev["duration_minutes"])
                create_event(user_id, summary=ev["title"], start_dt=start, end_dt=end)
                created.append(ev["title"])
        except Exception as e:
            log_error(f"[OCR CONFIRM] {ev.get('title')}: {e}")
            failed.append(ev.get("title", "?"))

    return jsonify({"success": True, "created": len(created), "failed": failed})

@app.get("/device/key/claim")
def api_claim_device_key():
    key = claim_device_key()

    if not key:
        return jsonify({
            "success": False,
            "message": "No device key available"
        }), 404

    return jsonify({
        "success": True,
        "device_key": key
    })

@app.post("/device/key/release")
def api_release_device_key():
    data = request.get_json(silent=True) or {}

    device_key = (data.get("device_key") or "").strip().upper()

    if not device_key:
        return jsonify({
            "success": False,
            "message": "Missing device_key"
        }), 400

    ok = release_device_key(device_key)

    if not ok:
        return jsonify({
            "success": False,
            "message": "Device key not found"
        }), 404

    return jsonify({
        "success": True,
        "message": "Device key released",
        "device_key": device_key
    })
# ── OAuth ──────────────────────────────────────────────────────────────────
@app.get("/login-existing")
def login_existing():

    session["login_mode"] = "existing"
    session.pop("pending_device_key", None)

    return redirect("/login")
@app.route("/login")
def login():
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

    session["state"] = state

    if hasattr(flow, "code_verifier") and flow.code_verifier:
        session["code_verifier"] = flow.code_verifier

    return redirect(auth_url)


@app.route("/oauth2callback")
def oauth2callback():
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
        parsed.path,
        parsed.params,
        parsed.query,
        parsed.fragment,
    ))

    flow.fetch_token(authorization_response=correct_url)
    creds = flow.credentials

    import requests as req

    userinfo = req.get(
        "https://www.googleapis.com/oauth2/v3/userinfo",
        headers={"Authorization": f"Bearer {creds.token}"}
    ).json()

    email = userinfo.get("email", "default")
    name = userinfo.get("name", email)
    picture = userinfo.get("picture", "")

    login_mode = session.get("login_mode", "new_key")
    device_key = session.get("pending_device_key")

    # =========================================================
    # MODE 1: Người dùng bấm "Đã có Device Key"
    # =========================================================
    if login_mode == "existing":
        user_status = get_user_device_key_status(email)

        if not user_status["exists"]:
            session.clear()

            return render_template(
                "device_key.html",
                error="Tài khoản không tồn tại. Vui lòng nhập Device Key để liên kết trước.",
                device_key=""
            )

        if not user_status["has_device_key"]:
            session.clear()

            return render_template(
                "device_key.html",
                error="Tài khoản này chưa có Device Key. Vui lòng nhập Device Key để liên kết thiết bị.",
                device_key=""
            )

        session["user_id"] = email
        session["user_name"] = name
        session["user_email"] = email
        session["user_picture"] = picture
        session["device_key"] = user_status["device_key"]

        return redirect("/app")

    # =========================================================
    # MODE 2: Người dùng nhập Device Key mới
    # =========================================================
    if not device_key:
        session.clear()

        return render_template(
            "device_key.html",
            error="Bạn chưa nhập Device Key. Vui lòng nhập Device Key trước khi đăng nhập.",
            device_key=""
        )

    try:
        save_login_to_db(
            email=email,
            token_json=creds_to_dict(creds),
            device_key=device_key,
        )

    except DeviceKeyAlreadyUsed:
        session.pop("pending_device_key", None)

        return render_template(
            "device_key.html",
            error="Device Key này đã được sử dụng bởi tài khoản khác. Vui lòng nhập Device Key mới.",
            device_key=device_key
        )

    session["user_id"] = email
    session["user_name"] = name
    session["user_email"] = email
    session["user_picture"] = picture
    session["device_key"] = device_key

    return redirect("/app")
@app.get("/api/me")
def api_me():
    user_id = session.get("user_id")
    if not user_id:
        return jsonify({"logged_in": False})
    return jsonify({
        "logged_in": True,
        "user_id":   user_id,
        "name":      session.get("user_name", user_id),
        "email":     session.get("user_email", ""),
        "picture":   session.get("user_picture", ""),
    })

@app.get("/logout")
def logout():
    session.clear()
    return redirect("/")
# ── Reminder background loop ───────────────────────────────────────────────
def _reminder_loop():
    log_reminder(f"[REMINDER] Loop started — interval={REMINDER_CHECK_INTERVAL}s")

    while True:
        for uid in list_user_ids():
            try:
                device_key = get_device_key_by_gmail(uid)

                if not device_key:
                    log_reminder(f"[REMINDER] user={uid} has no device_key, skip")
                    continue

                for minutes_before, template in REMINDER_STAGES:
                    for event in get_upcoming_reminders(uid, minutes_before=minutes_before):
                        eid = event.get("id")
                        title = event.get("summary", "(Không có tiêu đề)")

                        reminder_key = f"{uid}:{eid}:{minutes_before}"

                        with _reminder_lock:
                            if reminder_key in _reminded:
                                continue

                            _reminded[reminder_key] = True

                        raw_msg = template.format(title=title)

                        session_id = str(uuid.uuid4())

                        total = start_render_async(raw_msg, session_id)

                        with _audio_sessions_lock:
                            _audio_sessions[session_id] = total

                        with _reminder_audio_lock:
                            if device_key not in _reminder_audio_queue:
                                _reminder_audio_queue[device_key] = []

                            _reminder_audio_queue[device_key].append({
                                "session_id": session_id,
                                "total_chunks": total,
                                "message": raw_msg,
                                "user_id": uid,
                                "event_id": eid,
                                "minutes_before": minutes_before,
                            })

                        log_reminder(
                            f"[REMINDER] user={uid} device={device_key} | "
                            f"-{minutes_before}m | {raw_msg}"
                        )

            except Exception as e:
                log_reminder(f"[REMINDER] user={uid} error: {e}")

        time.sleep(REMINDER_CHECK_INTERVAL)


if __name__ == "__main__":
    threading.Thread(target=_reminder_loop, daemon=True).start()
    app.run(host=HTTP_HOST, port=HTTP_PORT, debug=False, threaded=True, use_reloader=False)