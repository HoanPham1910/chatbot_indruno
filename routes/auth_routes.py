from flask import redirect, request, session, jsonify, render_template
from google_auth_oauthlib.flow import Flow

from app_core import app
from Service.google_auth import creds_to_dict
from Model_expander.database import (
    save_login_to_db,
    is_device_key_used,
    DeviceKeyAlreadyUsed,
    check_device_key_valid_for_login,
    get_user_device_key_status,
    get_device_key_by_gmail
)


SCOPES = [
    "https://www.googleapis.com/auth/calendar",
    "https://www.googleapis.com/auth/userinfo.profile",
    "https://www.googleapis.com/auth/userinfo.email",
    "openid",
]

REDIRECT_URI = "https://untapped-oxidation-expend.ngrok-free.dev/oauth2callback"


# =========================================================
# DEVICE KEY LOGIN PAGE
# =========================================================

@app.get("/")
def security_page():
    return render_template("device_key.html")


@app.post("/")
def security_submit():
    device_key = request.form.get("device_key", "").strip().upper()

    result = check_device_key_valid_for_login(device_key)

    if not result["ok"]:
        return render_template(
            "device_key.html",
            error=result["message"],
            device_key=device_key
        )

    if is_device_key_used(device_key):
        return render_template(
            "device_key.html",
            error="Thiết bị này đã được sử dụng bởi tài khoản khác",
            device_key=device_key
        )

    session["login_mode"] = "new_key"
    session["pending_device_key"] = device_key

    print("DEVICE KEY:", device_key)

    return render_template("login.html")


@app.get("/login-existing")
def login_existing():
    session["login_mode"] = "existing"
    session.pop("pending_device_key", None)

    return redirect("/login")


# =========================================================
# GOOGLE LOGIN
# =========================================================

@app.route("/login")
def login():
    flow = Flow.from_client_secrets_file(
        "Token/client_secret_web.json",
        scopes=SCOPES,
        redirect_uri=REDIRECT_URI,
    )

    auth_url, state = flow.authorization_url(
        access_type="offline",
        prompt="consent",
        include_granted_scopes="true",
    )

    session["state"] = state

    if hasattr(flow, "code_verifier") and flow.code_verifier:
        session["code_verifier"] = flow.code_verifier

    return redirect(auth_url)


@app.route("/oauth2callback")
def oauth2callback():
    flow = Flow.from_client_secrets_file(
        "Token/client_secret_web.json",
        scopes=SCOPES,
        state=session["state"],
        redirect_uri=REDIRECT_URI,
    )

    if "code_verifier" in session:
        flow.code_verifier = session["code_verifier"]

    from urllib.parse import urlparse, urlunparse

    parsed = urlparse(request.url)

    correct_url = urlunparse((
        "https",
        "untapped-oxidation-expend.ngrok-free.dev",
        parsed.path,
        parsed.params,
        parsed.query,
        parsed.fragment,
    ))

    flow.fetch_token(authorization_response=correct_url)
    creds = flow.credentials

    import requests as req

    userinfo = req.get(
        "https://www.googleapis.com/oauth2/v3/userinfo",
        headers={"Authorization": f"Bearer {creds.token}"}
    ).json()

    email = userinfo.get("email", "default")
    name = userinfo.get("name", email)
    picture = userinfo.get("picture", "")

    login_mode = session.get("login_mode", "new_key")
    device_key = session.get("pending_device_key")

    # =====================================================
    # MODE: LOGIN EXISTING
    # =====================================================
    if login_mode == "existing":
        user_status = get_user_device_key_status(email)

        if not user_status["exists"]:
            session.clear()

            return render_template(
                "device_key.html",
                error="Tài khoản không tồn tại. Vui lòng nhập Device Key để liên kết trước.",
                device_key=""
            )

        if not user_status["has_device_key"]:
            session.clear()

            return render_template(
                "device_key.html",
                error="Tài khoản này chưa có Device Key. Vui lòng nhập Device Key để liên kết thiết bị.",
                device_key=""
            )

        session["user_id"] = email
        session["user_name"] = name
        session["user_email"] = email
        session["user_picture"] = picture
        session["device_key"] = user_status["device_key"]

        return redirect("/app")

    # =====================================================
    # MODE: NEW DEVICE KEY
    # =====================================================
    if not device_key:
        session.clear()

        return render_template(
            "device_key.html",
            error="Bạn chưa nhập Device Key. Vui lòng nhập Device Key trước khi đăng nhập.",
            device_key=""
        )

    try:
        save_login_to_db(
            email=email,
            token_json=creds_to_dict(creds),
            device_key=device_key,
        )

    except DeviceKeyAlreadyUsed:
        session.pop("pending_device_key", None)

        return render_template(
            "device_key.html",
            error="Device Key này đã được sử dụng bởi tài khoản khác. Vui lòng nhập Device Key mới.",
            device_key=device_key
        )

    session["user_id"] = email
    session["user_name"] = name
    session["user_email"] = email
    session["user_picture"] = picture
    session["device_key"] = device_key

    return redirect("/app")


@app.get("/api/me")
def api_me():

    user_id = session.get("user_id")

    if not user_id:
        return jsonify({
            "logged_in": False
        })

    email = session.get("user_email", "")

    device_key = get_device_key_by_gmail(email)

    # đồng bộ lại session
    session["device_key"] = device_key or ""

    return jsonify({
        "logged_in": True,
        "user_id": user_id,
        "name": session.get("user_name", user_id),
        "email": email,
        "picture": session.get("user_picture", ""),
        "device_key": device_key or "",
    })