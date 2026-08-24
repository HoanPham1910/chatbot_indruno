import threading
import time
import datetime
import pdfplumber
import re
import subprocess
import requests
from flask import Flask, request, jsonify, redirect, session, render_template
from flask_sock import Sock
from google_auth_oauthlib.flow import Flow
import uuid
from Model_expander.intent_classifier import (
    classify_intent,
    parse_light_command,
    normalize_text,
    need_calendar_user,
    is_smalltalk,
)
from Model_expander.llm import GroqLLM
from Model_expander.TTS_socket import start_render_async, get_chunk as get_chunk_for_session
from Service.on_off_light import (
    TuyaController,
    switch_device, switch_multiple, switch_all, DEVICES,
)
from Model_expander.database_documents import (
    create_document,
    update_document_status,
    insert_document_chunks_bulk,
    list_documents_by_device,
    delete_document,
    build_document_context,
    device_has_ready_documents,
)
from Service.calendar_service import (
    get_events, format_events, get_upcoming_reminders, get_today_info,
    create_event, format_event_confirm,
)
from Service.google_auth import load_user_token, list_user_ids, creds_to_dict
from config.config import REMINDER_CHECK_INTERVAL, HTTP_HOST, HTTP_PORT, REMINDER_STAGES
import pytz
import struct
import os
import queue
from config.logger import log_http, log_ws, log_ask, log_bot, \
                          log_tuya, log_reminder, log_error,   \
                          log_filter, log_calendar, log_event
from werkzeug.utils import secure_filename
from Model_expander.database import (
    save_login_to_db,
    claim_device_key,
    is_device_key_used,
    DeviceKeyAlreadyUsed,
    release_device_key,
    check_device_key_valid_for_login,
    get_device_key_by_gmail,
    get_gmail_by_device_key,
    get_user_device_key_status,
)

from config.config import GROQ_API_KEY_STT
import io
import wave
import opuslib
import sys
import pytesseract
from pdf2image import convert_from_path
from PIL import Image, ImageOps, ImageFilter

from werkzeug.serving import WSGIRequestHandler
import paho.mqtt.client as mqtt
from flask import send_from_directory
from Model_expander.database_firmware import (
    create_firmware_record,
    mark_firmware_published,
    list_global_firmware,
    get_firmware_by_id,
)
try:
    sys.stdout.reconfigure(encoding="utf-8")
    sys.stderr.reconfigure(encoding="utf-8")
except Exception:
    pass

TIMEZONE = pytz.timezone("Asia/Ho_Chi_Minh")

# ── App setup ──────────────────────────────────────────────────────────────
app = Flask(__name__)
app.config['MAX_CONTENT_LENGTH'] = 10 * 1024 * 1024
app.json.ensure_ascii = False
app.secret_key = "168bd119578d746b8b3767be61e611546bee9e350a2b50be515bb1c0d203f87f"
bot  = GroqLLM()
tuya = TuyaController()
sock = Sock(app)

os.environ["OAUTHLIB_INSECURE_TRANSPORT"] = "1"
SCOPES = [
    "https://www.googleapis.com/auth/calendar",
    "https://www.googleapis.com/auth/userinfo.profile",
    "https://www.googleapis.com/auth/userinfo.email",
    "openid",
]
UPLOAD_FOLDER = os.path.join(os.path.dirname(os.path.abspath(__file__)), "uploads")
os.makedirs(UPLOAD_FOLDER, exist_ok=True)

# ── Firmware OTA setup ─────────────────────────────────────────────────────
FIRMWARE_FOLDER = os.path.join(UPLOAD_FOLDER, "firmware")
os.makedirs(FIRMWARE_FOLDER, exist_ok=True)

EMQX_HOST = "192.168.1.39"
EMQX_PORT = 1883
ADMIN_PASSWORD = "Indruino@2026"
OTA_BASE_URL = "http://192.168.1.39:8019"
# ── State ──────────────────────────────────────────────────────────────────
_reminded      = {}
_reminder_lock = threading.Lock()

_pending_reminders = []

_pending_light = {}
_light_lock    = threading.Lock()

_pending_event = {}
_event_lock    = threading.Lock()

_last_stream_time = 0.0

_reminder_audio_ready = False
_reminder_audio_lock  = threading.Lock()
_reminder_session_id  = None
_reminder_audio_queue = {}

_ws_clients      = set()
_ws_clients_lock = threading.Lock()

_audio_sessions      = {}
_audio_sessions_lock = threading.Lock()

# device_id -> active cancel event
_device_stream_cancel = {}
_device_lock = threading.Lock()

_ota_status = {}
_ota_status_lock = threading.Lock()
# session -> device
_session_device = {}
CONFIRM_YES = {"có", "đúng", "ừ", "ok", "được", "yes", "bật đi", "tắt đi", "xác nhận", "đặt đi", "tạo đi"}
CONFIRM_NO  = {"không", "thôi", "no", "hủy", "cancel", "không cần"}
FRAME_SIZE  = 4096
PUBLIC_BASE_URL = None
NGROK_PROCESS = None

# Cho phép các module dùng: from app_core import * (kể cả biến _lock/_state)
__all__ = [name for name in globals() if not name.startswith("__")]
