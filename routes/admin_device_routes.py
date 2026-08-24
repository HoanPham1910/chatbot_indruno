from flask import render_template
from flask import jsonify
from flask import session

from app_core import app
from Model_expander.database import get_db_connection
from datetime import datetime, timedelta
# =========================================================
# PAGE
# =========================================================

@app.get("/admin/device")
def admin_device_page():

    if session.get("admin_ok") is not True:
        return render_template("admin_login.html")

    return render_template("admin_device.html")


# =========================================================
# DEVICE API
# =========================================================

@app.get("/api/admin/devices")
def api_admin_get_devices():

    if session.get("admin_ok") is not True:
        return jsonify({
            "success": False,
            "message": "Unauthorized"
        }), 401

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute("""
            SELECT
                dk.device_key,
                dk.gmail,
                dk.device_name,
                dk.last_seen,
                dk.firmware_version
            FROM device_keys dk
            WHERE dk.claimed = 'yes'
        """)

        rows = cur.fetchall()

        devices = [] 
        now = datetime.utcnow()

        for device_key, gmail, device_name, last_seen, firmware_version in rows:

            online = False

            if last_seen:
                online = (now - last_seen) < timedelta(seconds=60)

            devices.append({
                "device_key": device_key,
                "device_name": device_name or "Chatbot",
                "email": gmail or "",
                "firmware_version": firmware_version or "—",   # ← lấy từ DB
                "online": online,
                "last_seen": str(last_seen) if last_seen else "—"
            })
        return jsonify({
            "success": True,
            "devices": devices
        })

    finally:
        if cur:
            cur.close()

        if conn:
            conn.close()