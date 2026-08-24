import uuid
from flask import jsonify

from app_core import (
    _device_lock,
    _session_device,
    _audio_sessions_lock,
    _audio_sessions,
)
from Model_expander.TTS_socket import start_render_async


def _make_response(answer: str, tts: bool, device_id=None, extra: dict | None = None):
    if not tts:
        payload = {
            "answer": answer,
            "ws_url": None
        }

        if extra:
            payload.update(extra)

        return jsonify(payload)

    session_id = str(uuid.uuid4())

    with _device_lock:
        _session_device[session_id] = device_id

    total = start_render_async(answer, session_id)

    with _audio_sessions_lock:
        _audio_sessions[session_id] = total

    payload = {
        "answer": answer,
        "ws_url": f"/audio/ws/{session_id}",
        "total_chunks": total,
        "session_id": session_id,
    }

    if extra:
        payload.update(extra)

    return jsonify(payload)


# Alias nếu route import tên không có dấu _
make_response = _make_response

def _calc_chunk_duration(payload: bytes) -> float:
    import struct

    FRAME_MS = 60
    i, count = 0, 0

    while i + 2 <= len(payload):
        frame_len = struct.unpack(">H", payload[i:i + 2])[0]

        if frame_len == 0 or i + 2 + frame_len > len(payload):
            break

        count += 1
        i += 2 + frame_len

    return count * FRAME_MS / 1000.0


calc_chunk_duration = _calc_chunk_duration
