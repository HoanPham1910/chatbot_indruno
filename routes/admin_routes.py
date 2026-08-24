import os
import uuid

from flask import request, jsonify, render_template, redirect, session
from werkzeug.utils import secure_filename

from app_core import app
from config.logger import log_error
from Model_expander.database_firmware import create_firmware_record
from services.firmware_service import publish_firmware_update
from Model_expander.database import check_device_key_valid_for_login

# =========================================================
# CONFIG FALLBACK
# =========================================================

UPLOAD_FOLDER = os.path.join(
    os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
    "uploads"
)

FIRMWARE_FOLDER = os.path.join(UPLOAD_FOLDER, "firmware")
os.makedirs(FIRMWARE_FOLDER, exist_ok=True)

ADMIN_PASSWORD = "1"
OTA_BASE_URL = "http://14.169.43.110:8019"


# =========================================================
# ADMIN PAGE
# =========================================================

@app.get("/admin")
def admin_page():
    if session.get("admin_ok") is not True:
        return render_template("admin_login.html")

    return render_template("admin_firmware.html")


@app.post("/admin/login")
def admin_login():
    password = request.form.get("password", "")

    if password != ADMIN_PASSWORD:
        return render_template(
            "admin_login.html",
            error="Sai mật khẩu"
        )

    session["admin_ok"] = True
    return redirect("/admin")


@app.get("/admin/logout")
def admin_logout():
    session.pop("admin_ok", None)
    return redirect("/admin")


# =========================================================
# ADMIN FIRMWARE UPLOAD
# =========================================================

@app.post("/api/admin/firmware/upload")
def api_admin_firmware_upload():
    if session.get("admin_ok") is not True:
        return jsonify({
            "success": False,
            "message": "Unauthorized"
        }), 401

    file = request.files.get("firmware")
    version = (request.form.get("version") or "").strip()
    note = (request.form.get("note") or "").strip()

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

    if not version:
        return jsonify({
            "success": False,
            "message": "Vui lòng nhập version"
        }), 400

    try:
        safe_name = secure_filename(original_name)
        firmware_name = f"{version}_{uuid.uuid4().hex[:8]}_{safe_name}"

        save_path = os.path.join(FIRMWARE_FOLDER, firmware_name)
        file.save(save_path)

        firmware_size = os.path.getsize(save_path)
        firmware_url = f"{OTA_BASE_URL}/firmware/files/{firmware_name}"

        firmware_id = create_firmware_record(
            device_key="GLOBAL",
            gmail="admin",
            version=version,
            original_name=original_name,
            filename=firmware_name,
            file_path=save_path,
            firmware_url=firmware_url,
            file_size=firmware_size,
            mqtt_topic="",
            status="uploaded",
        )

        return jsonify({
            "success": True,
            "message": "Admin upload firmware thành công",
            "firmware_id": firmware_id,
            "version": version,
            "note": note,
            "filename": firmware_name,
            "firmware_url": firmware_url,
            "size": firmware_size,
        })

    except Exception as e:
        log_error(f"[ADMIN FIRMWARE UPLOAD ERROR] {e}")

        return jsonify({
            "success": False,
            "message": str(e)
        }), 500
@app.post("/api/admin/firmware/upload-device")
def api_admin_firmware_upload_device():
    if session.get("admin_ok") is not True:
        return jsonify({
            "success": False,
            "message": "Unauthorized"
        }), 401

    file = request.files.get("firmware")
    device_key = (request.form.get("device_key") or "").strip().upper()

    if not device_key:
        return jsonify({
            "success": False,
            "message": "Vui lòng nhập mã thiết bị"
        }), 400

    result = check_device_key_valid_for_login(device_key)

    if not result["ok"]:
        return jsonify({
            "success": False,
            "message": result["message"]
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
        safe_device_key = secure_filename(device_key)
        device_folder = os.path.join(FIRMWARE_FOLDER, safe_device_key)
        os.makedirs(device_folder, exist_ok=True)

        safe_name = secure_filename(original_name)
        firmware_name = f"{uuid.uuid4().hex[:8]}_{safe_name}"

        save_path = os.path.join(device_folder, firmware_name)
        file.save(save_path)

        firmware_size = os.path.getsize(save_path)

        firmware_url = (
            f"{OTA_BASE_URL}/firmware/files/"
            f"{safe_device_key}/{firmware_name}"
        )

        topic, payload = publish_firmware_update(
            device_key=device_key,
            firmware_url=firmware_url
        )

        firmware_id = create_firmware_record(
            device_key=device_key,
            gmail="admin",
            version="manual_device_upload",
            original_name=original_name,
            filename=firmware_name,
            file_path=save_path,
            firmware_url=firmware_url,
            file_size=firmware_size,
            mqtt_topic=topic,
            status="published",
        )

        return jsonify({
            "success": True,
            "message": "Đã gửi lệnh OTA cho thiết bị",
            "firmware_id": firmware_id,
            "device_key": device_key,
            "filename": firmware_name,
            "firmware_url": firmware_url,
            "mqtt_topic": topic,
            "size": firmware_size,
        })

    except Exception as e:
        log_error(f"[ADMIN DEVICE FIRMWARE UPLOAD ERROR] {e}")

        return jsonify({
            "success": False,
            "message": str(e)
        }), 500
