import io
import re
import struct
import subprocess
import threading
import time
from gtts import gTTS

# ── Config ────────────────────────────────────────────────────────────────────
LANG          = "vi"
SPEED         = 1.25
OPUS_RATE     = 16000
OPUS_BITRATE  = "24k"
FRAME_MS      = 60
CHUNK_TIMEOUT = 30.0

# ── Per-session store ─────────────────────────────────────────────────────────
# {session_id: {"chunks": {idx: bytes}, "ready": {idx: bytes},
#               "next": int, "done": bool, "total": int}}
_sessions: dict[str, dict] = {}
_sessions_lock = threading.Lock()


# ── Audio helpers ─────────────────────────────────────────────────────────────
def _build_atempo(speed: float) -> str:
    filters, r = [], speed
    while r > 2.0:
        filters.append("atempo=2.0"); r /= 2.0
    while r < 0.5:
        filters.append("atempo=0.5"); r /= 0.5
    filters.append(f"atempo={r:.3f}")
    return ",".join(filters)


def _gtts_to_opus_payload(text: str) -> bytes | None:
    tts = gTTS(text=text, lang=LANG, slow=False)
    mp3 = io.BytesIO()
    tts.write_to_fp(mp3)
    mp3.seek(0)

    cmd = [
        "ffmpeg", "-y",
        "-f", "mp3", "-i", "pipe:0",
        "-filter:a", _build_atempo(SPEED),
        "-ar", str(OPUS_RATE), "-ac", "1",
        "-c:a", "libopus",
        "-b:a", OPUS_BITRATE,
        "-frame_duration", str(FRAME_MS),
        "-vbr", "off",
        "-f", "ogg", "pipe:1",
    ]
    result = subprocess.run(cmd, input=mp3.read(), capture_output=True)
    if result.returncode != 0:
        print(f"[TTS] FFmpeg error: {result.stderr.decode()[-200:]}")
        return None

    frames = _parse_ogg_opus(result.stdout)
    if not frames:
        return None

    payload = b""
    for frame in frames:
        payload += struct.pack(">H", len(frame)) + frame
    return payload


def _parse_ogg_opus(ogg_bytes: bytes) -> list[bytes]:
    frames, i, page_count = [], 0, 0

    while i < len(ogg_bytes) - 27:
        if ogg_bytes[i:i+4] != b"OggS":
            i += 1
            continue

        nseg = ogg_bytes[i + 26]
        if i + 27 + nseg > len(ogg_bytes):
            break

        seg_table   = list(ogg_bytes[i + 27 : i + 27 + nseg])
        data_offset = i + 27 + nseg
        packet      = b""

        for seg_len in seg_table:
            end = data_offset + seg_len
            if end > len(ogg_bytes):
                break
            packet     += ogg_bytes[data_offset:end]
            data_offset = end
            if seg_len < 255:
                page_count += 1
                if page_count > 2 and packet:
                    frames.append(packet)
                packet = b""

        i = data_offset

    return frames


def _split_sentences(text: str) -> list[str]:
    parts = re.split(r'(?<=[.!?,;:\n])\s+', text.strip())
    return [p.strip() for p in parts if p.strip()]


# ── Public API ────────────────────────────────────────────────────────────────
def start_render_async(text: str, session_id: str) -> int:
    """
    Start background TTS rendering for a specific session.
    Returns total chunk count.
    """
    sentences = _split_sentences(text)
    total     = len(sentences)

    session = {
        "chunks": {},
        "ready":  {},
        "next":   1,
        "done":   False,
        "total":  total,
        "lock":   threading.Lock(),
    }

    with _sessions_lock:
        _sessions[session_id] = session

    print(f"[TTS] Rendering {total} chunks (session={session_id})")

    def _worker():
        s    = session
        lock = s["lock"]

        for idx, sentence in enumerate(sentences, start=1):
            payload = _gtts_to_opus_payload(sentence)

            with lock:
                s["ready"][idx] = payload or b""

                # flush in-order
                while s["next"] in s["ready"]:
                    n    = s["next"]
                    data = s["ready"].pop(n)
                    if data:
                        s["chunks"][n] = data
                        print(f"[TTS] Released chunk {n} ({len(data)} bytes) (session={session_id})")
                    s["next"] += 1

        with lock:
            s["done"] = True
        print(f"[TTS] Done (session={session_id})")

        # auto-cleanup after 2 min in case WS never connected
        def _cleanup():
            time.sleep(120)
            with _sessions_lock:
                _sessions.pop(session_id, None)
            print(f"[TTS] Cleaned up session={session_id}")

        threading.Thread(target=_cleanup, daemon=True).start()

    threading.Thread(target=_worker, daemon=True).start()
    return total


def get_chunk(session_id: str, index: int, timeout: float = CHUNK_TIMEOUT) -> bytes | None:
    """
    Block until chunk `index` for the given session is ready.
    Returns the chunk bytes and removes it from the store.
    Returns None on timeout or if session does not exist.
    """
    deadline = time.time() + timeout

    while time.time() < deadline:
        with _sessions_lock:
            session = _sessions.get(session_id)

        if session is None:
            return None

        with session["lock"]:
            if index in session["chunks"]:
                data = session["chunks"].pop(index)
                # remove session once all chunks consumed
                if session["done"] and not session["chunks"]:
                    with _sessions_lock:
                        _sessions.pop(session_id, None)
                return data

            if session["done"] and index >= session["next"]:
                return None

        time.sleep(0.02)

    return None


def get_total(session_id: str) -> int:
    with _sessions_lock:
        s = _sessions.get(session_id)
    return s["total"] if s else 0
