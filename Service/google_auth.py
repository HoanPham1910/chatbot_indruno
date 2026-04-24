import json
import os
from google.oauth2.credentials import Credentials

TOKEN_DIR = "tokens"


def _path(user_id: str) -> str:
    os.makedirs(TOKEN_DIR, exist_ok=True)
    return os.path.join(TOKEN_DIR, f"{user_id}.json")


def load_user_token(user_id: str) -> dict | None:
    p = _path(user_id)
    if not os.path.exists(p):
        return None
    with open(p) as f:
        return json.load(f)


def save_user_token(user_id: str, token_data: dict) -> None:
    with open(_path(user_id), "w") as f:
        json.dump(token_data, f, indent=2)


def list_user_ids() -> list[str]:
    if not os.path.isdir(TOKEN_DIR):
        return []
    return [fn[:-5] for fn in os.listdir(TOKEN_DIR) if fn.endswith(".json")]


def creds_to_dict(creds: Credentials) -> dict:
    return {
        "token":         creds.token,
        "refresh_token": creds.refresh_token,
        "token_uri":     creds.token_uri,
        "client_id":     creds.client_id,
        "client_secret": creds.client_secret,
        "scopes":        creds.scopes,
    }