import json
import psycopg2
from psycopg2.errors import UniqueViolation


DB_CONFIG = {
    "host": "127.0.0.1",
    "port": 5432,
    "database": "chatbot_db",
    "user": "chatbot_user",
    "password": "Indruino123"
}


class DeviceKeyAlreadyUsed(Exception):
    pass


def get_db_connection():
    conn = psycopg2.connect(**DB_CONFIG)
    conn.set_client_encoding("UTF8")
    return conn

def is_device_key_used(device_key):
    """
    Kiểm tra device_key đã được gán cho Gmail nào trong bảng user_ai chưa.
    """
    if not device_key:
        return False

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute("""
            SELECT gmail
            FROM user_ai
            WHERE device_key = %s
            LIMIT 1
        """, (device_key,))

        row = cur.fetchone()

        return row is not None

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()


def save_login_to_db(email, token_json, device_key=None):
    """
    Lưu Gmail token + device_key vào user_ai.
    Nếu device_key đã thuộc Gmail khác thì báo lỗi DeviceKeyAlreadyUsed.
    """

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        # Nếu có device_key thì kiểm tra nó đã thuộc Gmail khác chưa
        if device_key:
            cur.execute("""
                SELECT gmail
                FROM user_ai
                WHERE device_key = %s
                LIMIT 1
            """, (device_key,))

            row = cur.fetchone()

            if row:
                existing_gmail = row[0]

                # Nếu device_key đã thuộc Gmail khác thì không cho dùng
                if existing_gmail != email:
                    raise DeviceKeyAlreadyUsed(
                        f"Device Key '{device_key}' đã được sử dụng bởi tài khoản khác."
                    )

        token_json_str = json.dumps(token_json)

        cur.execute("""
            INSERT INTO user_ai (
                gmail,
                gmail_token,
                device_key,
                status
            )
            VALUES (
                %s,
                %s::jsonb,
                %s,
                CASE
                    WHEN %s IS NOT NULL
                         AND %s::jsonb IS NOT NULL
                         AND %s IS NOT NULL
                    THEN 'yes'
                    ELSE 'no'
                END
            )
            ON CONFLICT (gmail)
            DO UPDATE SET
                gmail_token = EXCLUDED.gmail_token,
                device_key = EXCLUDED.device_key,
                status = CASE
                    WHEN EXCLUDED.gmail IS NOT NULL
                         AND EXCLUDED.gmail_token IS NOT NULL
                         AND EXCLUDED.device_key IS NOT NULL
                    THEN 'yes'
                    ELSE 'no'
                END
        """, (
            email,
            token_json_str,
            device_key,

            email,
            token_json_str,
            device_key,
        ))

        # Cập nhật bảng device_keys nếu có device_key
        if device_key:
            cur.execute("""
                UPDATE device_keys
                SET gmail = %s,
                    claimed = 'yes'
                WHERE device_key = %s
            """, (
                email,
                device_key
            ))

        conn.commit()

    except DeviceKeyAlreadyUsed:
        if conn:
            conn.rollback()
        raise

    except UniqueViolation as e:
        if conn:
            conn.rollback()

        constraint_name = getattr(e.diag, "constraint_name", "")

        if constraint_name == "user_ai_device_key_key":
            raise DeviceKeyAlreadyUsed(
                f"Device Key '{device_key}' đã được sử dụng."
            )

        raise

    except Exception:
        if conn:
            conn.rollback()
        raise

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()


def claim_device_key():
    """
    ESP gọi API /device/key/claim để lấy 1 key chưa claimed.
    Sau khi lấy thì đánh dấu claimed = 'yes'.
    """

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute("""
            SELECT device_key
            FROM device_keys
            WHERE claimed = 'no'
            ORDER BY device_key
            LIMIT 1
        """)

        row = cur.fetchone()

        if not row:
            return None

        device_key = row[0]

        cur.execute("""
            UPDATE device_keys
            SET claimed = 'yes'
            WHERE device_key = %s
        """, (device_key,))

        conn.commit()

        return device_key

    except Exception:
        if conn:
            conn.rollback()
        raise

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()

def claim_device_key():
    """
    ESP lấy 1 key chưa được gắn Gmail.
    Không đổi claimed ở đây.
    """

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute("""
            SELECT device_key
            FROM device_keys
            WHERE gmail IS NULL
            ORDER BY device_key
            LIMIT 1
        """)

        row = cur.fetchone()

        if not row:
            return None

        device_key = row[0]

        conn.commit()

        return device_key

    except Exception:
        if conn:
            conn.rollback()
        raise

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()

def check_device_key_valid_for_login(device_key):
    if not device_key:
        return {
            "ok": False,
            "message": "Vui lòng nhập Device Key."
        }

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute("""
            SELECT gmail
            FROM device_keys
            WHERE device_key = %s
            LIMIT 1
        """, (device_key,))

        row = cur.fetchone()

        if not row:
            return {
                "ok": False,
                "message": "Device Key không tồn tại. Vui lòng kiểm tra lại key trên thiết bị."
            }

        gmail = row[0]

        return {
            "ok": True,
            "message": "Device Key hợp lệ.",
            "gmail": gmail
        }

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()

def get_device_key_by_gmail(email):
    """
    Lấy device_key đang gắn với Gmail trong bảng user_ai.
    """

    if not email:
        return None

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute("""
            SELECT device_key
            FROM user_ai
            WHERE gmail = %s
              AND device_key IS NOT NULL
              AND status = 'yes'
            LIMIT 1
        """, (email,))

        row = cur.fetchone()

        if not row:
            return None

        return row[0]

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()
def get_gmail_by_device_key(device_key):
    

    """
    Lấy Gmail đang gắn với device_key.
    Dùng cho ESP32: ESP gửi device_key, server tự tìm Gmail tương ứng.
    """

    if not device_key:
        return None

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute("""
            SELECT gmail
            FROM user_ai
            WHERE device_key = %s
              AND gmail IS NOT NULL
              AND status = 'yes'
            LIMIT 1
        """, (device_key,))

        row = cur.fetchone()

        if not row:
            return None

        return row[0]

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()
def get_user_device_key_status(email):
    """
    Kiểm tra Gmail đã tồn tại và đã có device_key chưa.

    Return:
    - exists: Gmail có trong user_ai chưa
    - has_device_key: Gmail đã có device_key chưa
    - device_key: key hiện tại nếu có
    """

    if not email:
        return {
            "exists": False,
            "has_device_key": False,
            "device_key": None
        }

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute("""
            SELECT gmail, device_key, status
            FROM user_ai
            WHERE gmail = %s
            LIMIT 1
        """, (email,))

        row = cur.fetchone()

        if not row:
            return {
                "exists": False,
                "has_device_key": False,
                "device_key": None
            }

        gmail, device_key, status = row

        return {
            "exists": True,
            "has_device_key": bool(device_key),
            "device_key": device_key,
            "status": status
        }

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()

def release_device_key(device_key):

    conn = get_db_connection()
    cur = conn.cursor()

    try:

        cur.execute("""
            UPDATE device_keys
            SET
                gmail = NULL,
                claimed = 'no'
            WHERE device_key = %s
        """, (device_key,))

        cur.execute("""
            UPDATE user_ai
            SET
                device_key = NULL,
                status = 'no'
            WHERE device_key = %s
        """, (device_key,))

        conn.commit()

        return True

    except Exception:
        conn.rollback()
        raise

    finally:
        cur.close()
        conn.close()