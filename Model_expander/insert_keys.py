import psycopg2
import random
import string

# Kết nối PostgreSQL
conn = psycopg2.connect(
    host="127.0.0.1",
    port=5432,
    database="chatbot_db",
    user="chatbot_user",
    password="Indruino123"
)

cursor = conn.cursor()

# Hàm tạo random key
def generate_key(length=12):
    chars = string.ascii_uppercase + string.digits
    return ''.join(random.choice(chars) for _ in range(length))

# Insert 100 keys
for _ in range(10):
    device_key = generate_key()

    cursor.execute(
        """
        INSERT INTO device_keys (device_key)
        VALUES (%s)
        ON CONFLICT DO NOTHING
        """,
        (device_key,)
    )

# Lưu thay đổi
conn.commit()

print("Inserted 10 random device keys successfully")

cursor.close()
conn.close()