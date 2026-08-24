import os
import datetime

from flask import request, jsonify, session
from werkzeug.utils import secure_filename

from app_core import app, bot, TIMEZONE
from config.logger import log_error
from services.document_service import extract_text_from_pdf
from services.session_service import (
    _current_user_email,
    _calendar_folder,
    _unique_safe_filename,
)

from Service.calendar_service import (
    get_today_info,
    create_event,
)


# =========================================================
# CALENDAR UPLOAD
# =========================================================

@app.post("/api/calendar/upload")
def api_calendar_upload():
    files = request.files.getlist("files")
    user_id = _current_user_email()

    if not files:
        return jsonify({
            "success": False,
            "message": "Không có file"
        }), 400

    user_folder = _calendar_folder(user_id)

    all_created = []
    all_failed = []

    for file in files:
        original_name = file.filename or "upload.pdf"
        filename = _unique_safe_filename(original_name)
        save_path = os.path.join(user_folder, filename)

        file.save(save_path)

        try:
            raw_text = extract_text_from_pdf(save_path)

        except Exception as e:
            all_failed.append({
                "file": original_name,
                "reason": str(e)
            })
            continue

        if not raw_text.strip():
            all_failed.append({
                "file": original_name,
                "reason": "File trống hoặc không đọc được text"
            })
            continue

        try:
            events = bot.parse_events_from_text(
                raw_text,
                get_today_info()
            )

        except Exception as e:
            all_failed.append({
                "file": original_name,
                "reason": f"Parse lỗi: {e}"
            })
            continue

        for ev in events:
            try:
                for date_str in ev["dates"]:
                    naive = datetime.datetime.strptime(
                        f"{date_str} {ev['time']}",
                        "%Y-%m-%d %H:%M"
                    )

                    start = TIMEZONE.localize(naive)
                    end = start + datetime.timedelta(
                        minutes=ev["duration_minutes"]
                    )

                    create_event(
                        user_id,
                        summary=ev["title"],
                        start_dt=start,
                        end_dt=end
                    )

                    all_created.append({
                        "title": ev["title"],
                        "date": date_str,
                        "time": ev["time"],
                    })

            except Exception as e:
                log_error(f"[UPLOAD CALENDAR] {ev.get('title')}: {e}")

                all_failed.append({
                    "file": original_name,
                    "reason": ev.get("title", "?")
                })

    return jsonify({
        "success": True,
        "created": len(all_created),
        "failed": len(all_failed),
        "events": all_created,
        "failed_items": all_failed,
    })


@app.get("/api/calendar/files")
def api_calendar_files():
    user_id = _current_user_email()
    user_folder = _calendar_folder(user_id)

    files = []

    for fname in os.listdir(user_folder):
        path = os.path.join(user_folder, fname)

        if os.path.isfile(path):
            files.append({
                "filename": fname,
                "originalName": fname,
                "size": os.path.getsize(path),
                "uploadedAt": os.path.getmtime(path) * 1000,
            })

    files.sort(
        key=lambda x: x["uploadedAt"],
        reverse=True
    )

    return jsonify({
        "success": True,
        "files": files,
    })


@app.delete("/api/calendar/files/<filename>")
def api_calendar_delete_file(filename):
    user_id = _current_user_email()
    user_folder = _calendar_folder(user_id)

    path = os.path.join(
        user_folder,
        secure_filename(filename)
    )

    if os.path.exists(path):
        os.remove(path)

    return jsonify({
        "success": True
    })


# =========================================================
# OCR PREVIEW / CONFIRM
# =========================================================

@app.post("/api/ocr-preview")
def api_ocr_preview():
    file = request.files.get("file")

    if not file:
        return jsonify({
            "success": False,
            "message": "Không có file"
        }), 400

    filename = secure_filename(file.filename)
    save_path = os.path.join(
        os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
        "uploads",
        filename
    )

    file.save(save_path)

    raw_text = extract_text_from_pdf(save_path)

    if not raw_text.strip():
        return jsonify({
            "success": False,
            "message": "Không đọc được nội dung"
        }), 422

    events = bot.parse_events_from_text(
        raw_text,
        get_today_info()
    )

    return jsonify({
        "success": True,
        "events": events
    })


@app.post("/api/ocr-confirm")
def api_ocr_confirm():
    data = request.get_json(silent=True) or {}

    user_id = data.get("user_id", "default")
    events = data.get("events", [])

    created = []
    failed = []

    for ev in events:
        try:
            for date_str in ev["dates"]:
                naive = datetime.datetime.strptime(
                    f"{date_str} {ev['time']}",
                    "%Y-%m-%d %H:%M"
                )

                start = TIMEZONE.localize(naive)
                end = start + datetime.timedelta(
                    minutes=ev["duration_minutes"]
                )

                create_event(
                    user_id,
                    summary=ev["title"],
                    start_dt=start,
                    end_dt=end
                )

                created.append(ev["title"])

        except Exception as e:
            log_error(f"[OCR CONFIRM] {ev.get('title')}: {e}")
            failed.append(ev.get("title", "?"))

    return jsonify({
        "success": True,
        "created": len(created),
        "failed": failed
    })


# =========================================================
# LOGOUT
# =========================================================

@app.get("/logout")
def logout():
    session.clear()
    return "/"
