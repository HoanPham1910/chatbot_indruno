from app_core import app
from config.config import HTTP_HOST, HTTP_PORT
from services.ngrok_service import start_ngrok
from services.reminder_service import start_reminder_thread
from services.http_service import NoReminderCheckLogHandler

# Import route modules để Flask đăng ký các endpoint.
import routes.http_hooks
import routes.audio_ws_routes
import routes.web_routes
# import routes.firmware_routes
import routes.ask_routes
import routes.reminder_routes
import routes.calendar_routes
import routes.document_routes
import routes.auth_routes
import routes.admin_routes
import routes.device_key_routes
import routes.admin_device_routes
if __name__ == "__main__":
    public_url = start_ngrok(HTTP_PORT)

    if public_url:
        print("[OAUTH] Redirect URI:", f"{public_url}/oauth2callback")
    else:
        print("[WARNING] Không lấy được URL ngrok")

    start_reminder_thread()

    app.run(
        host=HTTP_HOST,
        port=HTTP_PORT,
        debug=False,
        threaded=True,
        use_reloader=False,
        request_handler=NoReminderCheckLogHandler,
    )
