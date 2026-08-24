from Model_expander.database import get_db_connection


def create_firmware_record(
    device_key: str,
    gmail: str,
    version: str,
    original_name: str,
    filename: str,
    file_path: str,
    firmware_url: str,
    file_size: int,
    mqtt_topic: str,
    status: str = "uploaded",
):
    sql = """
        INSERT INTO firmware_versions (
            device_key,
            gmail,
            version,
            original_name,
            filename,
            file_path,
            firmware_url,
            file_size,
            mqtt_topic,
            status
        )
        VALUES (%s, %s, %s, %s, %s, %s, %s, %s, %s, %s)
        RETURNING id;
    """

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute(sql, (
            device_key,
            gmail,
            version,
            original_name,
            filename,
            file_path,
            firmware_url,
            file_size,
            mqtt_topic,
            status,
        ))

        firmware_id = cur.fetchone()[0]
        conn.commit()

        return firmware_id

    except Exception:
        if conn:
            conn.rollback()
        raise

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()


def mark_firmware_published(firmware_id: int):
    sql = """
        UPDATE firmware_versions
        SET
            status = 'published',
            published_at = CURRENT_TIMESTAMP,
            updated_at = CURRENT_TIMESTAMP
        WHERE id = %s;
    """

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute(sql, (firmware_id,))
        conn.commit()

    except Exception:
        if conn:
            conn.rollback()
        raise

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()


def list_firmware_by_device(device_key: str, limit: int = 20):
    sql = """
        SELECT
            id,
            device_key,
            gmail,
            version,
            original_name,
            filename,
            file_path,
            firmware_url,
            file_size,
            mqtt_topic,
            status,
            uploaded_at,
            published_at,
            updated_at
        FROM firmware_versions
        WHERE device_key = %s
        ORDER BY uploaded_at DESC
        LIMIT %s;
    """

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute(sql, (device_key, limit))
        rows = cur.fetchall()

        result = []

        for r in rows:
            result.append({
                "id": r[0],
                "device_key": r[1],
                "gmail": r[2],
                "version": r[3],
                "original_name": r[4],
                "filename": r[5],
                "file_path": r[6],
                "firmware_url": r[7],
                "file_size": r[8],
                "mqtt_topic": r[9],
                "status": r[10],
                "uploaded_at": r[11],
                "published_at": r[12],
                "updated_at": r[13],
            })

        return result

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()

def list_firmware_versions_by_device(device_key: str, limit: int = 30):
    sql = """
        SELECT
            id,
            version,
            original_name,
            filename,
            firmware_url,
            file_size,
            status,
            uploaded_at,
            published_at
        FROM firmware_versions
        WHERE device_key = %s
        ORDER BY uploaded_at DESC
        LIMIT %s;
    """

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute(sql, (device_key, limit))
        rows = cur.fetchall()

        result = []

        for r in rows:
            result.append({
                "id": r[0],
                "version": r[1],
                "original_name": r[2],
                "filename": r[3],
                "firmware_url": r[4],
                "file_size": r[5],
                "status": r[6],
                "uploaded_at": r[7].isoformat() if r[7] else None,
                "published_at": r[8].isoformat() if r[8] else None,
            })

        return result

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()

def list_global_firmware(limit: int = 50):
    sql = """
        SELECT
            id,
            version,
            original_name,
            filename,
            firmware_url,
            file_size,
            status,
            uploaded_at
        FROM firmware_versions
        WHERE device_key = 'GLOBAL'
        ORDER BY uploaded_at DESC
        LIMIT %s;
    """

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute(sql, (limit,))
        rows = cur.fetchall()

        result = []

        for r in rows:
            result.append({
                "id": r[0],
                "version": r[1],
                "original_name": r[2],
                "filename": r[3],
                "firmware_url": r[4],
                "file_size": r[5],
                "status": r[6],
                "uploaded_at": r[7].isoformat() if r[7] else None,
            })

        return result

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()

def get_firmware_by_id(firmware_id: int):
    sql = """
        SELECT
            id,
            version,
            original_name,
            filename,
            firmware_url,
            file_size,
            status
        FROM firmware_versions
        WHERE id = %s
        LIMIT 1;
    """

    conn = None
    cur = None

    try:
        conn = get_db_connection()
        cur = conn.cursor()

        cur.execute(sql, (firmware_id,))
        row = cur.fetchone()

        if not row:
            return None

        return {
            "id": row[0],
            "version": row[1],
            "original_name": row[2],
            "filename": row[3],
            "firmware_url": row[4],
            "file_size": row[5],
            "status": row[6],
        }

    finally:
        if cur:
            cur.close()
        if conn:
            conn.close()