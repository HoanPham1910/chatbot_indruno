import os
import uuid
from flask import session, request
from werkzeug.utils import secure_filename

UPLOAD_FOLDER = os.path.join(
    os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
    "uploads"
)

os.makedirs(UPLOAD_FOLDER, exist_ok=True)


def _safe_email_id(email: str) -> str:
    email = (email or "default").strip()
    return email.replace("@", "_at_").replace(".", "_")


def _calendar_folder(user_id: str) -> str:
    folder = os.path.join(
        UPLOAD_FOLDER,
        "calendar",
        _safe_email_id(user_id)
    )
    os.makedirs(folder, exist_ok=True)
    return folder


def _device_documents_folder(device_key: str) -> str:
    safe_key = secure_filename((device_key or "unknown_device").upper())

    folder = os.path.join(
        UPLOAD_FOLDER,
        "documents",
        "devices",
        safe_key
    )

    os.makedirs(folder, exist_ok=True)
    return folder


def _unique_safe_filename(original_name: str) -> str:
    safe = secure_filename(original_name or "upload_file")
    stem, ext = os.path.splitext(safe)
    return f"{stem}_{uuid.uuid4().hex[:8]}{ext}"


def _current_user_email() -> str:
    return (
        session.get("user_email")
        or session.get("user_id")
        or request.headers.get("x-user-email")
        or "default"
    )


def _current_device_key() -> str | None:
    key = (
        session.get("device_key")
        or request.headers.get("x-device-key")
        or request.headers.get("x-device-id")
        or request.form.get("device_key")
        or request.form.get("device_id")
    )

    if not key:
        return None

    return str(key).strip().upper()


# Alias để file khác import kiểu không có dấu _
current_user_email = _current_user_email
current_device_key = _current_device_key
calendar_folder = _calendar_folder
device_documents_folder = _device_documents_folder
unique_safe_filename = _unique_safe_filename
