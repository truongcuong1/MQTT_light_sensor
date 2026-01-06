from fastapi import FastAPI, Depends, Request, HTTPException
from fastapi.responses import HTMLResponse, StreamingResponse
from fastapi.staticfiles import StaticFiles
from fastapi.templating import Jinja2Templates
from sqlalchemy.orm import Session
from dotenv import load_dotenv
import csv
import io
import os
import contextlib
from datetime import datetime

# Import các module nội bộ (Chỉ import 1 lần)
from . import models, database, crud, schemas, mqtt_worker

# Load biến môi trường
load_dotenv()

# Tạo bảng trong DB nếu chưa có
models.Base.metadata.create_all(bind=database.engine)

# Khởi tạo App (Dòng app = FastAPI(...)):
    # Nó tạo ra cái khung sườn của Web Server.
    # Nó đăng ký các đường dẫn API (@app.get, @app.post).
# --- LIFESPAN: QUẢN LÝ VÒNG ĐỜI SERVER ---
@contextlib.asynccontextmanager
# Đây là lúc mọi thứ thực sự bắt đầu hoạt động.
async def lifespan(app: FastAPI):
    # 1. Khởi động MQTT khi server bật
    mqtt_worker.start_mqtt()
    # Kể từ giây phút này, Nhánh MQTT chạy song song ở một luồng riêng
    yield
    # 2. Code chạy khi server tắt
    print("🛑 Server shutting down...")

app = FastAPI(title="Light Sensor System", lifespan=lifespan)

# Cấu hình folder chứa giao diện (HTML)
# Lưu ý: Đường dẫn này tính từ nơi bạn chạy lệnh python (thư mục server)
templates = Jinja2Templates(directory="app/templates") 

# Dependency lấy DB Session
# Mở kết nối vào database
def get_db():
    db = database.SessionLocal()
    try:
        yield db
    finally:
        db.close()

# --- CÁC API ENDPOINTS ---

@app.post("/api/sensor", status_code=201)
def receive_sensor(data: schemas.SensorIn, db: Session = Depends(get_db)):
    if data.lux < 0:
        raise HTTPException(status_code=400, detail="Lux cannot be negative")
    item = crud.create_reading(db, data)
    return {"status": "success", "id": item.id}

@app.get("/api/readings/recent", response_model=list[schemas.SensorOut])
def api_readings_recent(limit: int = 20, db: Session = Depends(get_db)):
    rows = crud.get_recent(db, limit=limit)
    return rows[::-1]

@app.get("/api/readings")
def api_readings_paginated(page: int = 1, limit: int = 20, db: Session = Depends(get_db)):
    skip = (page - 1) * limit
    data, total_count = crud.get_readings_paginated(db, skip=skip, limit=limit)
    
    return {
        "data": data,
        "total": total_count,
        "page": page,
        "limit": limit,
        "total_pages": (total_count + limit - 1) // limit
    }

@app.get("/api/export-csv")
def export_csv(start: str, end: str, db: Session = Depends(get_db)):
    try:
        start_date = datetime.strptime(start, "%Y-%m-%d")
        end_date = datetime.strptime(end + " 23:59:59", "%Y-%m-%d %H:%M:%S")
    except ValueError:
        return {"error": "Sai định dạng ngày. Hãy dùng YYYY-MM-DD"}

    readings = crud.get_readings_by_date_range(db, start_date, end_date)

    stream = io.StringIO()
    csv_writer = csv.writer(stream)
    csv_writer.writerow(["ID", "Thiet Bi (MAC)", "Do sang (Lux)", "Thoi gian"])
    
    for row in readings:
        csv_writer.writerow([row.id, row.device_id, row.lux, row.timestamp])
    
    stream.seek(0)
    response = StreamingResponse(iter([stream.getvalue()]), media_type="text/csv")
    response.headers["Content-Disposition"] = "attachment; filename=sensor_data.csv"
    return response

@app.get("/", response_class=HTMLResponse)
def dashboard(request: Request):
    return templates.TemplateResponse("index.html", {"request": request})