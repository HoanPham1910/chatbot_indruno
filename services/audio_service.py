import io
import wave
import struct
import requests
import opuslib

from config.config import GROQ_API_KEY_STT


def decode_length_prefixed_opus_to_wav_bytes(
    opus_bytes: bytes,
    sample_rate: int = 16000,
    channels: int = 1,
    frame_ms: int = 60
) -> bytes:
    """
    Decode format từ ESP32:
    [2 byte packet_len big-endian][opus packet]
    [2 byte packet_len big-endian][opus packet]
    ...
    rồi đóng lại thành WAV bytes để gửi Groq.
    """
    if not opus_bytes:
        raise RuntimeError("Empty Opus payload")

    decoder = opuslib.Decoder(sample_rate, channels)
    frame_samples = int(sample_rate * frame_ms / 1000)

    pcm_all = bytearray()
    pos = 0
    frame_count = 0

    while pos + 2 <= len(opus_bytes):
        packet_len = (opus_bytes[pos] << 8) | opus_bytes[pos + 1]
        pos += 2

        if packet_len <= 0:
            break

        if pos + packet_len > len(opus_bytes):
            break

        packet = opus_bytes[pos:pos + packet_len]
        pos += packet_len

        pcm = decoder.decode(packet, frame_samples)
        pcm_all.extend(pcm)
        frame_count += 1

    if frame_count == 0 or len(pcm_all) == 0:
        raise RuntimeError("No valid Opus frame decoded")

    wav_io = io.BytesIO()

    with wave.open(wav_io, "wb") as wf:
        wf.setnchannels(channels)
        wf.setsampwidth(2)
        wf.setframerate(sample_rate)
        wf.writeframes(bytes(pcm_all))

    return wav_io.getvalue()


def transcribe_audio_bytes_with_groq(
    audio_bytes: bytes,
    filename: str = "audio.wav",
    mime_type: str = "audio/wav"
) -> str:
    if not GROQ_API_KEY_STT:
        raise RuntimeError("Missing GROQ_API_KEY_STT")

    if not audio_bytes:
        raise RuntimeError("Empty audio bytes")

    files = {
        "file": (
            filename,
            audio_bytes,
            mime_type
        )
    }

    data = {
        "model": "whisper-large-v3-turbo",
        "language": "vi",
    }

    headers = {
        "Authorization": f"Bearer {GROQ_API_KEY_STT}"
    }

    res = requests.post(
        "https://api.groq.com/openai/v1/audio/transcriptions",
        headers=headers,
        files=files,
        data=data,
        timeout=30
    )

    if res.status_code != 200:
        raise RuntimeError(f"Groq STT failed {res.status_code}: {res.text}")

    js = res.json()
    return (js.get("text") or "").strip()


def transcribe_audio_with_groq(file_storage) -> str:
    """
    Fallback cho WAV/OGG/MP3 hợp lệ.
    Không dùng cho .lopus.
    """
    filename = file_storage.filename or "audio.wav"
    audio_bytes = file_storage.read()

    return transcribe_audio_bytes_with_groq(
        audio_bytes,
        filename=filename,
        mime_type=file_storage.mimetype or "audio/wav"
    )


def calc_chunk_duration(payload: bytes) -> float:
    FRAME_MS = 60
    i, count = 0, 0

    while i + 2 <= len(payload):
        frame_len = struct.unpack(">H", payload[i:i + 2])[0]

        if frame_len == 0 or i + 2 + frame_len > len(payload):
            break

        count += 1
        i += 2 + frame_len

    return count * FRAME_MS / 1000.0


# Alias để tương thích nếu file route đang import tên cũ
_calc_chunk_duration = calc_chunk_duration
