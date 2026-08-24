import re
import time
import datetime

from flask import request, jsonify

import app_core as core

from config.logger import (
    log_ask,
    log_bot,
    log_error,
    log_filter,
    log_event,
)

from Model_expander.intent_classifier import (
    classify_intent,
    parse_light_command,
    normalize_text,
    is_smalltalk,
)

from Service.on_off_light import (
    switch_device,
    switch_multiple,
    switch_all,
    DEVICES,
)

from Service.calendar_service import (
    get_today_info,
    create_event,
    format_event_confirm,
)

from Model_expander.database import get_gmail_by_device_key

from Model_expander.database_documents import (
    device_has_ready_documents,
    build_document_context,
)

from services.audio_service import (
    decode_length_prefixed_opus_to_wav_bytes,
    transcribe_audio_bytes_with_groq,
    transcribe_audio_with_groq,
)

from services.calendar_helpers import (
    _parse_device_numbers,
    _detect_calendar_intent,
    _build_calendar_context,
    _build_start_end,
)

from services.response_service import _make_response


CONFIRM_YES = {
    "có",
    "đúng",
    "ừ",
    "ok",
    "được",
    "yes",
    "bật đi",
    "tắt đi",
    "xác nhận",
    "đặt đi",
    "tạo đi",
}

CONFIRM_NO = {
    "không",
    "thôi",
    "no",
    "hủy",
    "cancel",
    "không cần",
}


# =========================================================
# ASK TEXT
# =========================================================

@core.app.post("/ask")
def ask():
    data = request.get_json(silent=True) or {}

    question = (data.get("question") or "").strip()
    tts = data.get("tts", True)

    device_id = (
        data.get("device_id")
        or data.get("device_key")
        or "unknown_device"
    )

    device_id = str(device_id).strip().upper()

    return handle_text_question(
        question=question,
        tts=tts,
        device_id=device_id
    )


# =========================================================
# ASK AUDIO
# =========================================================

@core.app.post("/ask-audio")
def ask_audio():
    try:
        file = request.files.get("file")

        if not file:
            return jsonify({
                "success": False,
                "message": "Missing audio file"
            }), 400

        device_id = (
            request.form.get("device_id")
            or request.form.get("device_key")
            or request.headers.get("x-device-id")
            or request.headers.get("x-device-key")
            or "unknown_device"
        )

        device_id = str(device_id).strip().upper()

        tts_raw = request.form.get("tts", "true").lower()
        tts = tts_raw not in ["false", "0", "no"]

        fmt = request.form.get("format", "").strip()

        if fmt == "length_prefixed_opus":
            raw = file.read()

            sample_rate = int(request.form.get("sample_rate", "16000"))
            channels = int(request.form.get("channels", "1"))
            frame_ms = int(request.form.get("frame_ms", "60"))

            wav_bytes = decode_length_prefixed_opus_to_wav_bytes(
                raw,
                sample_rate=sample_rate,
                channels=channels,
                frame_ms=frame_ms,
            )

            transcript = transcribe_audio_bytes_with_groq(
                wav_bytes,
                filename="audio.wav",
                mime_type="audio/wav",
            )

        else:
            transcript = transcribe_audio_with_groq(file)

        if not transcript:
            return jsonify({
                "ignore": True,
                "message": "Empty transcript"
            })

        log_ask(f"[STT] device={device_id} | {transcript}")

        return handle_text_question(
            question=transcript,
            tts=tts,
            device_id=device_id,
        )

    except Exception as e:
        log_error(f"[ASK AUDIO ERROR] {e}")

        return jsonify({
            "success": False,
            "message": str(e)
        }), 500

# =========================================================
# HELPER
# =========================================================

def _is_personal_calendar_question(text: str) -> bool:
    t = (text or "").lower().strip()

    patterns = [
        r"\blịch\s+(của\s+)?(tôi|mình|em|anh|bạn)\b",
        r"\b(tôi|mình|em|anh)\s+có\s+(lịch|sự kiện|meeting|cuộc hẹn)\b",
        r"\b(hôm nay|ngày mai|tuần này|tuần sau|tuần tới)\s+(tôi|mình|em|anh)?\s*(có\s+)?(lịch|sự kiện|meeting|cuộc hẹn)\b",
        r"\b(có\s+)?(lịch|sự kiện|meeting|cuộc hẹn)\s+(gì|nào)\s+(hôm nay|ngày mai|tuần này|tuần sau|tuần tới)\b",
        r"\b(deadline|nhắc|reminder)\s+(của\s+)?(tôi|mình|em|anh)\b",
    ]

    return any(re.search(p, t) for p in patterns)


def _get_pending_event(device_id):
    with core._event_lock:
        return core._pending_event.get(device_id)


def _pop_pending_event(device_id):
    with core._event_lock:
        return core._pending_event.pop(device_id, None)


def _set_pending_event(device_id, event_data):
    with core._event_lock:
        core._pending_event[device_id] = event_data


def _get_pending_light():
    with core._light_lock:
        return dict(core._pending_light)


def _clear_pending_light():
    with core._light_lock:
        core._pending_light.clear()


def _set_pending_light(turn_on, devices):
    with core._light_lock:
        core._pending_light.clear()
        core._pending_light.update({
            "turn_on": turn_on,
            "devices": devices,
        })


# =========================================================
# MAIN LOGIC
# =========================================================

def handle_text_question(question: str, tts=True, device_id="unknown_device"):
    question = (question or "").strip()
    device_id = str(device_id or "unknown_device").strip().upper()

    # -----------------------------------------------------
    # 1. Basic filter
    # -----------------------------------------------------
    if not question:
        log_filter("[FILTER] empty question")
        return jsonify({"ignore": True})

    q = question.lower().strip()

    q_clean = re.sub(
        r"[^\w\sàáảãạăắằẳẵặâấầẩẫậèéẻẽẹêếềểễệ"
        r"ìíỉĩịòóỏõọôốồổỗộơớờởỡợ"
        r"ùúủũụưứừửữựỳýỷỹỵđ]",
        "",
        q.lower().strip(),
    )

    block_exact = {"cảm ơn", "thank you"}

    if q_clean in block_exact:
        return jsonify({"ignore": True})

    block_keywords = {
        "subscribe",
        "đăng ký",
        "theo dõi",
        "ghiền mì gõ",
        "hãy kể cho bác nghe kênh lalaschool để không bỏ lỡ những video hấp dẫn",
    }

    if any(k in q_clean for k in block_keywords):
        return jsonify({"ignore": True})

    now_ts = time.time()

    try:
        if now_ts - core._last_stream_time < 0.7:
            return jsonify({"ignore": True})
    except Exception:
        pass

    core._last_stream_time = now_ts

    log_ask(f"[ASK] device={device_id} | {question}")

    t = q

    # -----------------------------------------------------
    # 2. Pending calendar event confirmation
    # -----------------------------------------------------
    pending_event = _get_pending_event(device_id)

    if pending_event:
        if any(w in t for w in CONFIRM_YES):
            _pop_pending_event(device_id)

            try:
                weekdays = [
                    "thứ 2",
                    "thứ 3",
                    "thứ 4",
                    "thứ 5",
                    "thứ 6",
                    "thứ 7",
                    "chủ nhật",
                ]

                created_count = 0
                event_user_id = (
                    pending_event.get("user_id")
                    or get_gmail_by_device_key(device_id)
                )

                if not event_user_id:
                    return _make_response(
                        "Bạn cần liên kết Gmail trước khi tạo lịch.",
                        tts,
                        device_id,
                        extra={
                            "calendar_link_required": True,
                            "device_key": device_id,
                            "display_line1": "Liên kết Gmail",
                            "display_line2": "Device Key:",
                            "display_line3": device_id,
                        }
                    )

                for date_str in pending_event["dates"]:
                    start_dt, end_dt = _build_start_end(
                        pending_event,
                        date_str
                    )

                    create_event(
                        event_user_id,
                        summary=pending_event["title"],
                        start_dt=start_dt,
                        end_dt=end_dt,
                    )

                    created_count += 1

                if created_count == 1:
                    start_dt, _ = _build_start_end(
                        pending_event,
                        pending_event["dates"][0]
                    )

                    weekday = weekdays[start_dt.weekday()]

                    answer = (
                        f"Đã đặt lịch '{pending_event['title']}' thành công! "
                        f"📅 {weekday} ngày {start_dt.strftime('%d/%m/%Y')} "
                        f"lúc {pending_event['time']}."
                    )

                else:
                    answer = (
                        f"Đã đặt {created_count} lịch "
                        f"'{pending_event['title']}' thành công!"
                    )

            except Exception as e:
                log_error(f"[EVENT CREATE ERROR] {e}")
                answer = "Xin lỗi, mình không thể tạo sự kiện lúc này. Vui lòng thử lại."

        elif any(w in t for w in CONFIRM_NO):
            _pop_pending_event(device_id)
            answer = "Đã hủy. Bạn cần mình giúp gì khác không?"

        else:
            start_dt, _ = _build_start_end(
                pending_event,
                pending_event["dates"][0]
            )

            answer = format_event_confirm(
                pending_event["title"],
                start_dt,
                pending_event["duration_minutes"],
            )

        return _make_response(answer, tts, device_id)

    # -----------------------------------------------------
    # 3. Pending light confirmation
    # -----------------------------------------------------
    pending_light = _get_pending_light()

    if pending_light:
        if any(w in t for w in CONFIRM_YES):
            _clear_pending_light()

            try:
                turn_on = pending_light["turn_on"]
                devices = pending_light.get("devices")

                if not devices:
                    return _make_response(
                        "Mình chưa rõ bạn muốn điều khiển đèn nào.",
                        tts,
                        device_id,
                    )

                if devices is None:
                    switch_all(core.tuya, turn_on)
                    target = "tất cả đèn"
                    answer = f"Đã {'bật' if turn_on else 'tắt'} {target} rồi nhé!"

                elif len(devices) == 1:
                    result = switch_device(core.tuya, devices[0], turn_on)

                    if result == "offline":
                        answer = (
                            "Hiện tại đèn đang bị mất tín hiệu, "
                            "bạn chờ một chút hoặc thử lại sau nhé."
                        )
                    else:
                        target = f"đèn số {devices[0]}"
                        answer = f"Đã {'bật' if turn_on else 'tắt'} {target} rồi nhé!"

                else:
                    switch_multiple(core.tuya, devices, turn_on)
                    target = f"đèn số {', '.join(map(str, devices))}"
                    answer = f"Đã {'bật' if turn_on else 'tắt'} {target} rồi nhé!"

            except Exception as e:
                log_error(f"[TUYA ERROR] {e}")
                answer = "Không kết nối được thiết bị."

        elif any(w in t for w in CONFIRM_NO):
            _clear_pending_light()
            answer = "Mình đã hủy thao tác."

        else:
            turn_on = pending_light["turn_on"]
            devices = pending_light.get("devices")

            if devices is None:
                return _make_response(
                    "Bạn muốn bật đèn số mấy?",
                    tts,
                    device_id,
                )

            if len(devices) == 1:
                target = f"đèn số {devices[0]}"
            else:
                target = f"đèn số {', '.join(map(str, devices))}"

            answer = f"Bạn có muốn {'bật' if turn_on else 'tắt'} {target} không?"

        return _make_response(answer, tts, device_id)

    # -----------------------------------------------------
    # 4. Intent routing
    # -----------------------------------------------------
    intent_label = classify_intent(question)

    # -----------------------------------------------------
    # 4a. Light control
    # -----------------------------------------------------
    if intent_label == "on_off_den":
        turn_on = parse_light_command(question)
        normalized_q = normalize_text(question)
        devices = _parse_device_numbers(normalized_q)

        if turn_on is None:
            return _make_response(
                "Bạn muốn bật hay tắt đèn?",
                tts,
                device_id,
            )

        if devices is None:
            raw_numbers = re.findall(r"\b(\d+)\b", normalized_q)

            if raw_numbers:
                answer = (
                    f"Đèn số {', '.join(raw_numbers)} không tồn tại trong hệ thống. "
                    f"Các đèn hiện có từ số {min(DEVICES)} đến {max(DEVICES)}."
                )
            else:
                answer = "Bạn muốn bật đèn số mấy?"

            return _make_response(answer, tts, device_id)

        _set_pending_light(turn_on, devices)

        if len(devices) == 1:
            target = f"đèn số {devices[0]}"
        else:
            target = f"đèn số {', '.join(map(str, devices))}"

        answer = f"Bạn có muốn {'bật' if turn_on else 'tắt'} {target} không?"
        return _make_response(answer, tts, device_id)

    # -----------------------------------------------------
    # 4b. Create calendar event
    # -----------------------------------------------------
    if intent_label == "tao_lich":
        user_id = get_gmail_by_device_key(device_id)

        if not user_id:
            answer = (
                "Bạn cần liên kết Gmail của bạn thông qua Website trước khi dùng "
                "tính năng đặt lịch thông qua Google Calendar."
            )

            return _make_response(
                answer,
                tts,
                device_id,
                extra={
                    "calendar_link_required": True,
                    "device_key": device_id,
                    "display_line1": "Liên kết Gmail",
                    "display_line2": "Device Key:",
                    "display_line3": device_id,
                }
            )

        event_data = core.bot.parse_event(question, get_today_info())

        if event_data:
            event_data["user_id"] = user_id
            event_data["device_id"] = device_id

            _set_pending_event(device_id, event_data)

            dates = event_data["dates"]
            weekdays = [
                "thứ 2",
                "thứ 3",
                "thứ 4",
                "thứ 5",
                "thứ 6",
                "thứ 7",
                "chủ nhật",
            ]

            if len(dates) == 1:
                start_dt, _ = _build_start_end(event_data, dates[0])
                date_label = (
                    f"{weekdays[start_dt.weekday()]} "
                    f"ngày {start_dt.strftime('%d/%m/%Y')}"
                )

            else:
                first = datetime.datetime.strptime(
                    f"{dates[0]} {event_data['time']}",
                    "%Y-%m-%d %H:%M",
                )

                last = datetime.datetime.strptime(
                    f"{dates[-1]} {event_data['time']}",
                    "%Y-%m-%d %H:%M",
                )

                date_label = (
                    f"{weekdays[first.weekday()]} đến "
                    f"{weekdays[last.weekday()]} ({len(dates)} ngày)"
                )

            answer = (
                f"Bạn muốn đặt lịch: '{event_data['title']}'\n"
                f"📅 {date_label} lúc {event_data['time']}, "
                f"thời lượng {event_data['duration_minutes']} phút. Xác nhận không?"
            )

        else:
            answer = (
                "Mình chưa hiểu rõ lịch bạn muốn đặt. "
                "Bạn có thể nói rõ tên sự kiện, ngày và giờ không?"
            )

        return _make_response(answer, tts, device_id)

    # -----------------------------------------------------
    # 4c. Uploaded document QA
    # -----------------------------------------------------
    personal_calendar_question = _is_personal_calendar_question(question)

    if (
        intent_label == "giao_tiep"
        and not personal_calendar_question
        and not is_smalltalk(question)
        and device_has_ready_documents(device_id)
    ):
        try:
            doc_context, sources = build_document_context(
                device_key=device_id,
                question=question,
                limit=3,
                include_neighbors=True,
            )

            # THÊM KIỂM TRA: chỉ dùng document context nếu tìm được nội dung liên quan
            if doc_context and len(doc_context.strip()) > 100:  # có nội dung thật sự
                source_info = []
                for s in sources[:5]:
                    source_info.append(
                        f"{s.get('original_name') or s.get('filename')}|page={s.get('page_number')}"
                    )

                log_event(
                    f"[DOCUMENT QA HIT] device={device_id} "
                    f"question={question} sources={source_info}"
                )

                answer = core.bot.ask(
                    question,
                    context=doc_context + """

    HƯỚNG DẪN TRẢ LỜI:
    - Trả lời tự nhiên như một trợ lý đang biết thông tin đó.
    - Không nói "trong tài liệu", "theo file", "PDF ghi rằng", trừ khi người dùng hỏi nguồn.
    - Nếu dữ liệu có thông tin phù hợp, trả lời thẳng vào câu hỏi.
    - Không bịa thêm thông tin ngoài dữ liệu được cung cấp.
    - Câu trả lời nên ngắn gọn, dễ nghe khi phát bằng giọng nói.
    """
                )

                return _make_response(
                    answer,
                    tts,
                    device_id,
                    extra={
                        "document_mode": True,
                        "document_sources": sources,
                    }
                )

            else:
                # Không có document liên quan → bỏ qua, xuống 4d trả lời tự nhiên
                log_event(
                    f"[DOCUMENT QA MISS] device={device_id} question={question}"
                )

        except Exception as e:
            log_error(f"[DOCUMENT QA ERROR] {e}")


    # -----------------------------------------------------
    # 4d. Calendar query + normal LLM
    # -----------------------------------------------------
    cal_intent = _detect_calendar_intent(question)

    try:
        if cal_intent["fetch"]:
            user_id = get_gmail_by_device_key(device_id)

            if not user_id:
                answer = (
                    "Bạn cần liên kết Gmail của bạn thông qua Website trước khi dùng "
                    "tính năng xem lịch Google Calendar."
                )

                return _make_response(
                    answer,
                    tts,
                    device_id,
                    extra={
                        "calendar_link_required": True,
                        "device_key": device_id,
                        "display_line1": "Liên kết Gmail",
                        "display_line2": "Device Key:",
                        "display_line3": device_id,
                    }
                )

            context = _build_calendar_context(cal_intent, user_id)

        else:
            context = (
                f"=== THÔNG TIN NGÀY GIỜ ===\n"
                f"{cal_intent['date_info']}"
            )

    except Exception as e:
        log_error(f"[CALENDAR ERROR] {e}")
        context = f"=== THÔNG TIN NGÀY GIỜ ===\n{get_today_info()}"

    try:
        answer = core.bot.ask(question, context)

    except Exception as e:
        log_error(f"[LLM ERROR] {e}")
        answer = "Xin lỗi, mình đang gặp lỗi xử lý."

    log_bot(f"[BOT] {answer}")
    return _make_response(answer, tts, device_id)
