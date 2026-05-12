
import time
import hmac
import hashlib
import requests
import json

# ===== CONFIG =====
CLIENT_ID = "avscr3e833g3svp9e5xe"
SECRET = "ac010ce2046747d88b9f8ad7e8df81ea"
DEVICE_ID = "ebd5fe3bb68aa5d87a7yus"

BASE_URL = "https://openapi.tuyaus.com"


class TuyaController:

    def __init__(self):
        self.access_token = None
        self.token_expire = 0

    # =========================
    # SIGN TOKEN REQUEST
    # =========================
    def _sign_token(self, t):
        sign = hmac.new(
            SECRET.encode(),
            (CLIENT_ID + t).encode(),
            hashlib.sha256
        ).hexdigest().upper()
        return sign

    # =========================
    # GET NEW TOKEN
    # =========================
    def get_token(self):

        path = "/v1.0/token?grant_type=1"
        method = "GET"
        body = ""

        t = str(int(time.time() * 1000))

        body_hash = hashlib.sha256(body.encode()).hexdigest()

        string_to_sign = (
            method + "\n" +
            body_hash + "\n\n" +
            path
        )

        sign_str = CLIENT_ID + t + string_to_sign

        sign = hmac.new(
            SECRET.encode(),
            sign_str.encode(),
            hashlib.sha256
        ).hexdigest().upper()

        headers = {
            "client_id": CLIENT_ID,
            "sign": sign,
            "t": t,
            "sign_method": "HMAC-SHA256"
        }

        url = BASE_URL + path

        r = requests.get(url, headers=headers).json()

        print("TOKEN RESPONSE:", r)

        if not r["success"]:
            raise Exception(r)

        self.access_token = r["result"]["access_token"]
        self.token_expire = time.time() + r["result"]["expire_time"] - 60

        print("Token OK")

    # =========================
    # CHECK TOKEN
    # =========================
    def ensure_token(self):
        if time.time() > self.token_expire:
            self.get_token()

    # =========================
    # SIGN API REQUEST
    # =========================
    def _sign_request(self, method, path, body):

        self.ensure_token()

        t = str(int(time.time() * 1000))

        body_hash = hashlib.sha256(body.encode()).hexdigest()

        string_to_sign = method + "\n" + body_hash + "\n\n" + path

        sign_str = CLIENT_ID + self.access_token + t + string_to_sign

        sign = hmac.new(
            SECRET.encode(),
            sign_str.encode(),
            hashlib.sha256
        ).hexdigest().upper()

        return sign, t

    # =========================
    # SWITCH DEVICE (CODE GỐC)
    # =========================
    def switch(self, on=True):

        path = f"/v1.0/devices/{DEVICE_ID}/commands"

        body = json.dumps({
            "commands": [
                {"code": "switch_1", "value": on}
            ]
        })

        sign, t = self._sign_request("POST", path, body)

        headers = {
            "client_id": CLIENT_ID,
            "access_token": self.access_token,
            "sign": sign,
            "t": t,
            "sign_method": "HMAC-SHA256",
            "Content-Type": "application/json"
        }

        r = requests.post(BASE_URL + path,
                          headers=headers,
                          data=body)

        print(r.json())


# =====================================================
# ================= ADD PHẦN MỚI ======================
# =====================================================

# =====================================================
# ================= ADD PHẦN MULTI DEVICE =============
# =====================================================

DEVICES = {

    4: {"id": "eb760e2df000d1f332svff"},
    5: {"id": "ebf257aed429b60caec5ww"},
    6: {"id": "eb1f9c2f44e5e8ad33tt8w"},
    7: {"id": "eb5944d0dacb1b8ad47d3u"},
    8: {"id": "ebfa8d4ed468a31ee3gsgg"},

    10: {"id": "eb7f5523c64dfac634xyoy"},
    11: {"id": "ebd03c713410e315bchavk"},
    12: {"id": "eba382ae89bbcb5ba3k7jh"},

    13: {"id": "ebc6d01c385d2e4ae0jfje"},
    14: {"id": "eba21e860f8dfb655dyp6p"},

    16: {"id": "ebf74978dbab3c8e57lbak"},
    17: {"id": "ebc6f5cf8cd8f66c42qnsj"},
    18: {"id": "eb7be71e488ddf755esoma"},
    19: {"id": "eb98c2c1b8ebeebbb1spv1"},
    20: {"id": "eb62ea94908ee88fa0qimw"},
    21: {"id": "eb0583c35d5182106bskn4"},
    22: {"id": "eba2c15d6cb92b50816q7g"},
    23: {"id": "eb23b87ae76f84a019k7eo"},
    24: {"id": "eb9fcae7cc38b1a7a5wm1d"},
    25: {"id": "eb1c7fc2bb6649d3a9rzpz"},
    26: {"id": "eb824c625df4cb7b4fwll6"},
    27: {"id": "eb85efad38a5e7c75dz8cf"},
    28: {"id": "ebeeae4ca47f608d688pzo"},

    31: {"id": "eb136657dd5dc98dacphz3"},
    32: {"id": "eb73587db7618d0adeqxp1"},
    33: {"id": "ebd5fe3bb68aa5d87a7yus"},
    34: {"id": "eb0eab2b1427a99a7ahcbu"},
    35: {"id": "eb8bd29d94055dc0862t75"},
    36: {"id": "eb0b81ae3907f9225ejan8"},
    37: {"id": "eb9f65e9f32d463737jawj"},
    38: {"id": "ebef8ef29991fac768mit3"},
    39: {"id": "ebaac04011c7dfe3eeh4lp"},
    40: {"id": "eb023a1d84209ddbd4qsqv"},
    41: {"id": "eb8b06c43bfbcac3fb5lzg"},
    42: {"id": "eb44153f16c3515117lgr6"},
    43: {"id": "eb5c57707249162bc6ffcp"},
    44: {"id": "eb6c285c9eba95820bmxrq"},
    45: {"id": "ebc86bc556791158a7hhoa"},
    46: {"id": "eb4be9ac84554fda2a0arl"},
    47: {"id": "eb86ff41791bf79e46shra"},
    48: {"id": "eb0c86152cd8df3de7ubca"},
    49: {"id": "eb9b526dfca17c3a121uzp"},
    50: {"id": "eba917835fb24ca31cem43"},
    51: {"id": "ebdd170a0efc524e06hqnb"},
    52: {"id": "ebebc88ad62ec06e65pgak"},
    53: {"id": "eb7b9cf737b097db5bkwgi"},
    54: {"id": "eb79b6c016908f5d7c2kaa"},
    55: {"id": "ebc32211c4250124d7e16z"},
    56: {"id": "ebb3348725fe5abd00frpr"},
    57: {"id": "eb922dd408e8ce04fcs74a"},
    58: {"id": "eb4b98e2789e0dfd550y7e"},
    59: {"id": "eb46a457b01a600528fxfq"},
    60: {"id": "eb156c71109e31e7757kw9"},
    61: {"id": "ebb71502de7ec7d628c4px"},
    62: {"id": "eb12fbf98fc4d8eb91cfsv"},
    63: {"id": "eb3c64268d8702b26ayjgw"},
    64: {"id": "ebe564a2af6b940bb4kjih"},
    65: {"id": "ebf29d7a0b5dc50193cij1"},
    66: {"id": "eb2884b4fe3368291cfqqa"},
    67: {"id": "ebe9ed032391967b66t988"},
    68: {"id": "eb95bc97440b9d669d9fn6"},
    69: {"id": "eb4ea84fbff813a4ecfbf3"},
    70: {"id": "eb04aaca9bf68a043ey8ti"}
}

# =========================
# SWITCH 1 DEVICE  (có retry)
# =========================
def switch_device(controller, device_number, on=True, retries=3, retry_delay=1.0):

    if device_number not in DEVICES:
        print(f"❌ Device {device_number} không tồn tại")
        return "not_found"

    device_id = DEVICES[device_number]["id"]
    path = f"/v1.0/devices/{device_id}/commands"

    body = json.dumps({
        "commands": [
            {"code": "switch_1", "value": on}
        ]
    })

    for attempt in range(1, retries + 1):
        try:
            sign, t = controller._sign_request("POST", path, body)

            headers = {
                "client_id": CLIENT_ID,
                "access_token": controller.access_token,
                "sign": sign,
                "t": t,
                "sign_method": "HMAC-SHA256",
                "Content-Type": "application/json"
            }

            r = requests.post(BASE_URL + path,
                              headers=headers,
                              data=body)

            resp = r.json()


            if resp.get("msg") == "device is offline":
                print(f" Device {device_number} OFFLINE")
                return "offline"

            if resp.get("success"):
                return "ok"

            print(resp)

        except Exception as e:
            print(e)

        time.sleep(retry_delay)

    return "error"
# =========================
# SWITCH MANY DEVICES
# =========================
def switch_multiple(controller, device_list, on=True):
    results = {}
    for dev in device_list:
        results[dev] = switch_device(controller, dev, on)
    return results


# =========================
# SWITCH ALL DEVICES
# =========================
def switch_all(controller, on=True):
    results = {}
    for dev in DEVICES.keys():
        results[dev] = switch_device(controller, dev, on)
    return results