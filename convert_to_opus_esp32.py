#!/usr/bin/env python3
"""
Convert PCM -> Raw Opus frames cho ESP32
Dùng ffmpeg (đã có sẵn) + parse Ogg container bằng Python thuần.
KHÔNG cần opuslib hay bất kỳ thư viện ngoài nào.

Output format: [uint16_le frame_size][opus_data] lặp lại
ESP32 đọc: 2 byte size -> đọc frame -> opus_decode -> i2s_write

Cách dùng:
    python convert_to_opus_esp32.py
    python convert_to_opus_esp32.py <đường_dẫn_thư_mục_voice>
"""

import struct
import sys
import os
import subprocess
import tempfile

# ─── Cấu hình ────────────────────────────────────────────────────────────────
SAMPLE_RATE  = 16000   # Hz — phải khớp i2s_set_clk() trên ESP32
CHANNELS     = 1       # Mono
BITRATE      = 16      # kbps — đủ chất lượng cho voice
FRAME_MS     = 60      # ms/frame: 20 | 40 | 60
# ─────────────────────────────────────────────────────────────────────────────


def find_ffmpeg():
    """Tìm ffmpeg trong PATH"""
    for cmd in ["ffmpeg", "ffmpeg.exe"]:
        try:
            r = subprocess.run([cmd, "-version"],
                               capture_output=True, timeout=5)
            if r.returncode == 0:
                return cmd
        except FileNotFoundError:
            continue
    return None


def pcm_to_ogg_opus(ffmpeg, input_pcm, output_ogg):
    """Dùng ffmpeg encode PCM -> Ogg Opus"""
    cmd = [
        ffmpeg, "-y",
        "-f", "s16le",
        "-ar", str(SAMPLE_RATE),
        "-ac", str(CHANNELS),
        "-i", input_pcm,
        "-c:a", "libopus",
        "-ar", "16000",
        "-ac", "1",
        "-b:a", f"{BITRATE}k",
        "-frame_duration", str(FRAME_MS),
        "-vbr", "off",
        output_ogg
    ]
    result = subprocess.run(cmd, capture_output=True)
    if result.returncode != 0:
        print(f"[ERROR] ffmpeg thất bại:\n{result.stderr.decode(errors='replace')}")
        return False
    return True


def parse_ogg_opus_frames(data: bytes) -> list[bytes]:
    """
    Parse Ogg container, trả về list raw Opus frames.
    Bỏ qua OpusHead và OpusTags (header pages).
    """
    frames = []
    pos = 0

    while pos + 27 <= len(data):
        if data[pos:pos+4] != b'OggS':
            # Tìm OggS tiếp theo
            next_ogg = data.find(b'OggS', pos + 1)
            if next_ogg == -1:
                break
            pos = next_ogg
            continue

        if pos + 27 > len(data):
            break

        page_segments = data[pos + 26]

        if pos + 27 + page_segments > len(data):
            break

        seg_table = data[pos + 27: pos + 27 + page_segments]
        header_size = 27 + page_segments

        # Tính kích thước từng packet (Ogg lacing)
        packets = []
        current = 0
        for seg in seg_table:
            current += seg
            if seg < 255:
                packets.append(current)
                current = 0
        if current > 0:
            packets.append(current)

        pkt_pos = pos + header_size
        for pkt_size in packets:
            pkt = data[pkt_pos: pkt_pos + pkt_size]
            pkt_pos += pkt_size

            # Bỏ qua Opus header pages
            if pkt[:8] in (b'OpusHead', b'OpusTags'):
                continue

            if len(pkt) > 0:
                frames.append(pkt)

        pos += header_size + sum(seg_table)

    return frames


def write_raw_opus(frames: list[bytes], output_path: str) -> int:
    """Ghi raw frames với 2-byte size header, trả về tổng bytes"""
    total = 0
    with open(output_path, 'wb') as f:
        for frame in frames:
            f.write(struct.pack('<H', len(frame)))
            f.write(frame)
            total += 2 + len(frame)
    return total


def convert_file(ffmpeg: str, input_path: str, output_path: str) -> bool:
    input_size = os.path.getsize(input_path)
    duration_s = input_size / (SAMPLE_RATE * 2)

    print(f"\n{'─'*55}")
    print(f"[IN]  {os.path.basename(input_path)}  ({input_size/1024:.1f} KB | {duration_s:.2f}s)")

    with tempfile.NamedTemporaryFile(suffix='.ogg', delete=False) as tmp:
        tmp_ogg = tmp.name

    try:
        # Bước 1: PCM -> Ogg Opus qua ffmpeg
        if not pcm_to_ogg_opus(ffmpeg, input_path, tmp_ogg):
            return False

        # Bước 2: Parse Ogg -> raw frames
        with open(tmp_ogg, 'rb') as f:
            ogg_data = f.read()

        frames = parse_ogg_opus_frames(ogg_data)

        if not frames:
            print("[ERROR] Không parse được frame nào từ Ogg")
            return False

        # Bước 3: Ghi raw opus file
        output_size = write_raw_opus(frames, output_path)

        ratio = (1 - output_size / input_size) * 100
        avg_frame = output_size / len(frames) if frames else 0

        print(f"[OUT] {os.path.basename(output_path)}  ({output_size/1024:.1f} KB)")
        print(f"      Giảm {ratio:.1f}%  |  {len(frames)} frames  |  avg {avg_frame:.0f} bytes/frame")
        return True

    finally:
        try:
            os.unlink(tmp_ogg)
        except Exception:
            pass


def main():
    # Xác định thư mục voice
    if len(sys.argv) >= 2:
        voice_dir = sys.argv[1]
    else:
        script_dir = os.path.dirname(os.path.abspath(__file__))
        voice_dir  = os.path.join(script_dir, "data", "voice")

    if not os.path.isdir(voice_dir):
        print(f"[ERROR] Không tìm thấy thư mục: {voice_dir}")
        print(f"        Dùng: python {sys.argv[0]} <đường_dẫn_thư_mục_voice>")
        sys.exit(1)

    # Kiểm tra ffmpeg
    ffmpeg = find_ffmpeg()
    if not ffmpeg:
        print("[ERROR] Không tìm thấy ffmpeg trong PATH")
        print("        Cài: winget install Gyan.FFmpeg  rồi mở terminal mới")
        sys.exit(1)

    print(f"ffmpeg   : {ffmpeg}")
    print(f"Thư mục  : {voice_dir}")
    print(f"Cấu hình : {SAMPLE_RATE}Hz | mono | {FRAME_MS}ms/frame | {BITRATE}kbps | VBR off")

    pcm_files = sorted(f for f in os.listdir(voice_dir) if f.lower().endswith('.pcm'))

    if not pcm_files:
        print("[WARN] Không có file .pcm nào trong thư mục này.")
        sys.exit(0)

    success = 0
    for fname in pcm_files:
        input_path  = os.path.join(voice_dir, fname)
        output_name = os.path.splitext(fname)[0] + '.opus'
        output_path = os.path.join(voice_dir, output_name)
        if convert_file(ffmpeg, input_path, output_path):
            success += 1

    print(f"\n{'═'*55}")
    print(f"Hoàn tất : {success}/{len(pcm_files)} file convert thành công")
    print(f"Vị trí   : {voice_dir}")
    print(f"Upload   : pio run --target uploadfs")


if __name__ == '__main__':
    main()