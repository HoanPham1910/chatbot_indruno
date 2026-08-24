import time

from flask import request

from app_core import (
    sock,
    _ws_clients_lock,
    _ws_clients,
    _audio_sessions_lock,
    _audio_sessions,
    _session_device,
)

from config.logger import log_ws, log_error
from Model_expander.TTS_socket import get_chunk as get_chunk_for_session
from services.audio_service import calc_chunk_duration


FRAME_SIZE = 4096


# =========================================================
# AUDIO WEBSOCKET STREAM
# =========================================================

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
            payload = get_chunk_for_session(
                session_id,
                i,
                timeout=10.0
            )

            if not payload:
                log_ws(f"[WS] Chunk {i} skipped")
                continue

            duration = calc_chunk_duration(payload)

            total_size = len(payload)
            sent = 0

            while sent < total_size:
                part = payload[sent:sent + FRAME_SIZE]
                ws.send(part)
                sent += len(part)

            log_ws(
                f"[WS] -> chunk {i}/{total} split ({total_size} bytes)"
            )

            if i < total:
                time.sleep(duration * 0.85)

    except Exception as e:
        log_error(f"[WS ERROR] {device_id}: {e}")

    finally:
        with _ws_clients_lock:
            _ws_clients.discard(device_id)
            log_ws(f"[WS DISCONNECT] {device_id}")
