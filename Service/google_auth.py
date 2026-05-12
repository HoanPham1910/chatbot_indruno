import json
import psycopg2
from google.oauth2.credentials import Credentials


def get_conn():
    return psycopg2.connect(
        host="127.0.0.1",
        port=5432,
        database="chatbot_db",
        user="chatbot_user",
        password="Indruino123"
    )


def load_user_token(user_id: str) -> dict | None:
    conn = get_conn()
    cursor = conn.cursor()

    cursor.execute("""
        SELECT gmail_token
        FROM user_ai
        WHERE gmail = %s
    """, (user_id,))

    row = cursor.fetchone()

    cursor.close()
    conn.close()

    if row:
        return row[0]

    return None


def list_user_ids() -> list[str]:
    conn = get_conn()
    cursor = conn.cursor()

    cursor.execute("SELECT gmail FROM user_ai")

    rows = cursor.fetchall()

    cursor.close()
    conn.close()

    return [r[0] for r in rows]


def creds_to_dict(creds: Credentials) -> dict:
    return {
        "token":         creds.token,
        "refresh_token": creds.refresh_token,
        "token_uri":     creds.token_uri,
        "client_id":     creds.client_id,
        "client_secret": creds.client_secret,
        "scopes":        creds.scopes,
    }