from flask import request, jsonify

from app_core import app
from config.logger import log_http, log_error

from Model_expander.database import (
    claim_device_key,
    release_device_key,
)

device_commands = {}
@app.get("/device/key/claim")
def api_claim_device_key():
    try:
        device_key = claim_device_key()

        if not device_key:
            return jsonify({
                "success": False,
                "message": "Không còn device key trống",
                "device_key": None,
                "key": None,
            }), 404

        log_http(f"[DEVICE KEY] CLAIM device_key={device_key}")

        return jsonify({
            "success": True,
            "device_key": device_key,
            "key": device_key,
        })

    except Exception as e:
        log_error(f"[DEVICE KEY CLAIM ERROR] {e}")

        return jsonify({
            "success": False,
            "message": str(e),
        }), 500


@app.get("/device/key/release")
def api_release_device_key_get():
    device_key = (
        request.args.get("device_key")
        or request.args.get("key")
        or ""
    ).strip().upper()

    if not device_key:
        return jsonify({
            "success": False,
            "message": "missing device_key",
        }), 400

    try:
        ok = release_device_key(device_key)

        log_http(f"[DEVICE KEY] RELEASE device_key={device_key} ok={ok}")

        return jsonify({
            "success": ok,
            "device_key": device_key,
        })

    except Exception as e:
        log_error(f"[DEVICE KEY RELEASE ERROR] {e}")

        return jsonify({
            "success": False,
            "message": str(e),
        }), 500


@app.post("/device/key/release")
def api_release_device_key_post():
    data = request.get_json(silent=True) or {}

    device_key = (
        data.get("device_key")
        or data.get("key")
        or request.form.get("device_key")
        or request.form.get("key")
        or ""
    ).strip().upper()

    if not device_key:
        return jsonify({
            "success": False,
            "message": "missing device_key",
        }), 400

    try:
        ok = release_device_key(device_key)

        log_http(f"[DEVICE KEY] RELEASE device_key={device_key} ok={ok}")

        return jsonify({
            "success": ok,
            "device_key": device_key,
        })

    except Exception as e:
        log_error(f"[DEVICE KEY RELEASE ERROR] {e}")

        return jsonify({
            "success": False,
            "message": str(e),
        }), 500
@app.post("/device/unlink")
def api_unlink_device():

    data = request.get_json()

    device_key = data["device_key"]

    device_commands[device_key] = "q"

    return jsonify({
        "success": True
    })

@app.get("/device/cmd")
def get_device_cmd():

    device_key = request.args.get("device_key", "")

    cmd = device_commands.get(device_key, "")

    if cmd:
        device_commands.pop(device_key, None)

    return jsonify({
        "cmd": cmd
    })