import uuid
import paho.mqtt.client as mqtt
import time
EMQX_HOST = "14.169.43.110"
EMQX_PORT = 1883


def publish_firmware_update(device_key: str, firmware_url: str):
    device_key = (device_key or "").strip().upper()

    topic = f"esp32/update/{device_key}"
    payload = firmware_url

    client = mqtt.Client(client_id=f"flask-ota-{uuid.uuid4().hex[:8]}")
    client.connect(EMQX_HOST, EMQX_PORT, keepalive=60)
    client.loop_start() 
    time.sleep(0.5)    
    result = client.publish(
        topic,
        payload,
        qos=1,
        retain=False
    )

    result.wait_for_publish()
    client.disconnect()

    return topic, payload
