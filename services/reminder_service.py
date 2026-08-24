import time
import uuid
import threading

from app_core import (
    _reminder_lock,
    _reminded,
    _audio_sessions_lock,
    _audio_sessions,
    _reminder_audio_lock,
    _reminder_audio_queue,
)

from config.config import REMINDER_CHECK_INTERVAL, REMINDER_STAGES
from config.logger import log_reminder, log_error

from Model_expander.TTS_socket import start_render_async
from Service.calendar_service import get_upcoming_reminders
from Service.google_auth import list_user_ids
from Model_expander.database import get_device_key_by_gmail


def _reminder_loop():
    log_reminder(f"[REMINDER] Loop started — interval={REMINDER_CHECK_INTERVAL}s")

    while True:
        try:
            user_ids = list_user_ids()
            log_reminder(f"[REMINDER DEBUG] user_ids={user_ids}")  # ADD

            for uid in list_user_ids():
                try:
                    device_key = get_device_key_by_gmail(uid)
                    log_reminder(f"[REMINDER DEBUG] uid={uid} device_key={device_key}")  # ADD
                    if not device_key:
                        continue

                    for minutes_before, template in REMINDER_STAGES:
                        events = get_upcoming_reminders(
                            uid,
                            minutes_before=minutes_before
                        )
                        log_reminder(f"[REMINDER DEBUG] uid={uid} -{minutes_before}m events={[e.get('summary') for e in events]}")
                        for event in events:
                            eid = event.get("id")
                            title = event.get("summary", "(Không có tiêu đề)")
                            reminder_key = f"{uid}:{eid}:{minutes_before}"

                            with _reminder_lock:
                                if reminder_key in _reminded:
                                    continue

                                _reminded[reminder_key] = True

                            raw_msg = template.format(title=title)
                            session_id = str(uuid.uuid4())

                            log_reminder(
                                f"[REMINDER] CREATE device={device_key} "
                                f"-{minutes_before}m | {raw_msg}"
                            )

                            total = start_render_async(raw_msg, session_id)

                            with _audio_sessions_lock:
                                _audio_sessions[session_id] = total

                            with _reminder_audio_lock:
                                if device_key not in _reminder_audio_queue:
                                    _reminder_audio_queue[device_key] = []

                                _reminder_audio_queue[device_key].append({
                                    "session_id": session_id,
                                    "total_chunks": total,
                                    "message": raw_msg,
                                    "user_id": uid,
                                    "event_id": eid,
                                    "minutes_before": minutes_before,
                                })

                            log_reminder(
                                f"[REMINDER] QUEUED device={device_key} "
                                f"session={session_id} total={total}"
                            )

                except Exception as e:
                    log_error(f"[REMINDER] user={uid} error: {e}")

        except Exception as e:
            log_error(f"[REMINDER] loop error: {e}")

        time.sleep(REMINDER_CHECK_INTERVAL)


def start_reminder_thread():
    t = threading.Thread(
        target=_reminder_loop,
        daemon=True
    )
    t.start()

    log_reminder("[REMINDER] Thread started")
