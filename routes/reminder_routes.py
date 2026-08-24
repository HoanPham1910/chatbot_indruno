from app_core import *
from flask import request, jsonify


@app.before_request
def log_http_request():
    path = request.path

    # Bỏ log polling reminder cho terminal sạch
    if path == "/reminder/check":
        return

    ip = request.headers.get("X-Forwarded-For", request.remote_addr)
    log_http(f"[HTTP] {ip} -> {path}")


@app.get("/reminders")
def get_reminders():
    with _reminder_lock:
        reminders = list(_pending_reminders)
        _pending_reminders.clear()

    return jsonify({
        "reminders": reminders
    })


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

    log_reminder(
        f"[REMINDER CHECK] SEND AUDIO device={device_id} "
        f"session={session_id} total={item['total_chunks']}"
    )

    return jsonify({
        "has_audio": True,
        "session_id": session_id,
        "ws_url": f"/audio/ws/{session_id}?device_id={device_id}",
        "total_chunks": item["total_chunks"],
        "message": item.get("message", "")
    })
