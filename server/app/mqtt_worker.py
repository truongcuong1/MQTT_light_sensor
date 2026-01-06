import paho.mqtt.client as mqtt
import json
from sqlalchemy.orm import Session

# --- SỬA LỖI Ở ĐÂY ---
# ĐÚNG: Import từ thư mục hiện tại (.)
from . import crud, database, schemas 
# ---------------------

# Cấu hình Broker
MQTT_BROKER = "127.0.0.1" 
MQTT_PORT = 1883
MQTT_TOPIC = "home/sensor/lux"

def on_connect(client, userdata, flags, rc):
    if rc == 0:
        print("✅ MQTT Connected Success!")
        client.subscribe(MQTT_TOPIC)
    else:
        print(f"⚠️ MQTT Connection Failed, code: {rc}")

# Hàm on_message xử lý:
    # Nó gọi schemas.SensorIn để kiểm tra gói tin có đúng định dạng không (Validate).
    # Nếu đúng, nó gọi hàm crud.create_reading(db, sensor_data)
def on_message(client, userdata, msg):
    try:
        payload = msg.payload.decode()
        print(f"📩 MQTT Msg: {payload}")
        
        # Parse JSON
        data_json = json.loads(payload)
        
        # Validate (xác thực) bằng Pydantic
        sensor_data = schemas.SensorIn(
            device_id=data_json.get('device_id', 'unknown'),
            lux=data_json.get('lux', 0.0)
        )
        
        # Lưu vào DB
        db: Session = database.SessionLocal()
        try:
            crud.create_reading(db, sensor_data)
            print("💾 Saved to DB successfully")
        finally:
            db.close()
            
    except Exception as e:
        print(f"❌ MQTT Error: {e}")

# Hàm khởi chạy
def start_mqtt():
    client = mqtt.Client()
    client.on_connect = on_connect
    client.on_message = on_message
    
    try:
        client.connect(MQTT_BROKER, MQTT_PORT, 60)
        client.loop_start() # vòng lặp lắng nghe
        print("🚀 MQTT Worker started in background...")
    except Exception as e:
        print(f"⚠️ Cannot connect to MQTT Broker: {e}")