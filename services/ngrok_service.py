import time
import subprocess
import requests

NGROK_PROCESS = None

def start_ngrok(port):
    global NGROK_PROCESS

    try:
        NGROK_PROCESS = subprocess.Popen(
            ["ngrok", "http", str(port)]
        )

        time.sleep(5)

        res = requests.get(
            "http://127.0.0.1:4040/api/tunnels",
            timeout=5
        )

        data = res.json()

        for tunnel in data.get("tunnels", []):
            public_url = tunnel.get("public_url", "")

            if public_url.startswith("https://"):
                print("[NGROK] Public URL:", public_url)
                return public_url

    except Exception as e:
        print("[NGROK ERROR]", e)

    return None
