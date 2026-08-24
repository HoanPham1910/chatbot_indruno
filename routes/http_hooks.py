from app_core import *
from services.firmware_service import publish_firmware_update
from services.session_service import _current_user_email, _current_device_key
from Model_expander.database import get_db_connection
@app.get("/firmware/files/<path:filename>")
def serve_firmware_file(filename):
    return send_from_directory(
        FIRMWARE_FOLDER,
        filename,
        as_attachment=False
    )
@app.post("/api/firmware/upload")
def api_firmware_upload():
    file = request.files.get("firmware")
    version = (request.form.get("version") or "").strip()
    gmail = _current_user_email()
    device_key = _current_device_key()

    if not device_key:
        return jsonify({
            "success": False,
            "message": "Không tìm thấy device_key"
        }), 400

    if not file:
        return jsonify({
            "success": False,
            "message": "Không có file firmware"
        }), 400

    original_name = file.filename or ""

    if not original_name.lower().endswith(".bin"):
        return jsonify({
            "success": False,
            "message": "Chỉ cho phép upload file .bin"
        }), 400

    try:
        safe_device_key = secure_filename(device_key.upper())

        device_folder = os.path.join(FIRMWARE_FOLDER, safe_device_key)
        os.makedirs(device_folder, exist_ok=True)

        safe_name = secure_filename(original_name)

        if version:
            firmware_name = f"{version}_{uuid.uuid4().hex[:8]}_{safe_name}"
        else:
            firmware_name = f"{uuid.uuid4().hex[:8]}_{safe_name}"

        save_path = os.path.join(device_folder, firmware_name)
        file.save(save_path)

        firmware_size = os.path.getsize(save_path)

        firmware_url = (
            f"{OTA_BASE_URL}/firmware/files/"
            f"{safe_device_key}/{firmware_name}"
        )

        topic = f"esp32/update/{device_key}"

        firmware_id = create_firmware_record(
            device_key=device_key,
            gmail=gmail,
            version=version,
            original_name=original_name,
            filename=firmware_name,
            file_path=save_path,
            firmware_url=firmware_url,
            file_size=firmware_size,
            mqtt_topic=topic,
            status="uploaded",
        )

        topic, payload = publish_firmware_update(
            device_key=device_key,
            firmware_url=firmware_url
        )

        mark_firmware_published(firmware_id)

        log_event(
            f"[FIRMWARE OTA] id={firmware_id} device={device_key} "
            f"version={version} size={firmware_size} topic={topic}"
        )

        return jsonify({
            "success": True,
            "message": "Upload firmware thành công và đã gửi lệnh OTA",
            "firmware_id": firmware_id,
            "device_key": device_key,
            "version": version,
            "firmware_url": firmware_url,
            "mqtt_topic": topic,
        })

    except Exception as e:
        log_error(f"[FIRMWARE UPLOAD ERROR] {e}")

        return jsonify({
            "success": False,
            "message": str(e)
        }), 500
@app.get("/api/firmware/versions")
def api_firmware_versions():
    try:
        versions = list_global_firmware()

        return jsonify({
            "success": True,
            "versions": versions
        })

    except Exception as e:
        log_error(f"[FIRMWARE VERSIONS ERROR] {e}")

        return jsonify({
            "success": False,
            "message": str(e),
            "versions": []
        }), 500
@app.post("/api/firmware/send-ota")
def api_firmware_send_ota():
    data = request.get_json(silent=True) or {}

    device_key = _current_device_key()
    firmware_id = data.get("firmware_id")

    if not device_key:
        return jsonify({
            "success": False,
            "message": "Không tìm thấy device_key"
        }), 400

    if not firmware_id:
        return jsonify({
            "success": False,
            "message": "Chưa chọn firmware"
        }), 400

    try:
        firmware = get_firmware_by_id(int(firmware_id))
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute("""
            UPDATE device_keys
            SET pending_firmware = %s
            WHERE device_key = %s
        """,
        (
            firmware["version"],
            device_key
        ))

        conn.commit()
        cur.close()
        conn.close()
        if not firmware:
            return jsonify({
                "success": False,
                "message": "Firmware không tồn tại"
            }), 404

        topic, payload = publish_firmware_update(
            device_key=device_key,
            firmware_url=firmware["firmware_url"]
        )
        with _ota_status_lock:
            _ota_status[device_key] = {
                "device_key": device_key,
                "status": "sent",
                "progress": 0,
                "message": "Đã gửi lệnh OTA",
                "updated_at": time.time(),
            }
        return jsonify({
            "success": True,
            "message": "Đã gửi lệnh OTA",
            "device_key": device_key,
            "firmware_id": firmware_id,
            "version": firmware["version"],
            "mqtt_topic": topic,
            "firmware_url": payload,
        })

    except Exception as e:
        log_error(f"[SEND OTA ERROR] {e}")

        return jsonify({
            "success": False,
            "message": str(e)
        }), 500

@app.post("/api/firmware/status")
def api_firmware_status_update():

    data = request.get_json(silent=True) or {}

    device_key = (
        data.get("device_key")
        or request.headers.get("x-device-key")
        or ""
    )

    device_key = str(device_key).strip().upper()

    if not device_key:
        return jsonify({
            "success": False,
            "message": "Missing device_key"
        }), 400

    status = data.get("status", "unknown")
    progress = int(data.get("progress", 0))
    message = data.get("message", "")

    # OTA thành công
    if status == "success":

        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute("""
            UPDATE device_keys
            SET firmware_version = pending_firmware
            WHERE device_key = %s
        """, (device_key,))

        conn.commit()

        cur.close()
        conn.close()

    progress = max(0, min(progress, 100))

    item = {
        "device_key": device_key,
        "status": status,
        "progress": progress,
        "message": message,
        "updated_at": time.time(),
    }

    with _ota_status_lock:
        _ota_status[device_key] = item

    log_event(
        f"[OTA STATUS] device={device_key} "
        f"status={status} progress={progress} msg={message}"
    )

    return jsonify({
        "success": True,
        "data": item
    })

@app.get("/api/firmware/status")
def api_firmware_status_get():
    device_key = _current_device_key()

    if not device_key:
        device_key = request.args.get("device_key", "")

    device_key = str(device_key).strip().upper()

    if not device_key:
        return jsonify({
            "success": False,
            "message": "Missing device_key"
        }), 400

    with _ota_status_lock:
        item = _ota_status.get(device_key)

    if not item:
        return jsonify({
            "success": True,
            "data": {
                "device_key": device_key,
                "status": "idle",
                "progress": 0,
                "message": ""
            }
        })

    return jsonify({
        "success": True,
        "data": item
    })

@app.post("/api/device/heartbeat")
def device_heartbeat():

    data = request.get_json()
    device_key = data.get("device_key")

    conn = get_db_connection()
    cur = conn.cursor()

    cur.execute("""
        UPDATE device_keys
        SET last_seen = NOW()
        WHERE device_key = %s
    """, (device_key,))

    conn.commit()
    cur.close()
    conn.close()

    return jsonify({"success": True})