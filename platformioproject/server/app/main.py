import logging
from contextlib import asynccontextmanager

from fastapi import FastAPI, Header, HTTPException, Query, Request
from pydantic import BaseModel

from app.config import settings
from app.db import close_pool, db_cursor, init_pool, init_schema
from app.ingest import MqttIngestor

logging.basicConfig(
    level=logging.INFO,
    format="%(asctime)s %(levelname)s %(name)s: %(message)s",
)
log = logging.getLogger("supermarket")


@asynccontextmanager
async def lifespan(app: FastAPI):
    log.info("Starting supermarket backend")
    init_pool()
    init_schema()
    ingestor = MqttIngestor()
    ingestor.start()
    app.state.ingestor = ingestor
    yield
    ingestor.stop()
    close_pool()
    log.info("Stopped supermarket backend")


app = FastAPI(
    title="Supermarket API",
    description="MQTT-to-PostgreSQL ingestor and REST API for the esp32 supermarket nodes",
    version="1.0.0",
    lifespan=lifespan,
)


class CommandRequest(BaseModel):
    topic: str
    payload: str


def require_api_key(x_api_key: str | None) -> None:
    expected = settings.API_KEY
    if expected and x_api_key != expected:
        raise HTTPException(status_code=401, detail="Invalid or missing X-API-Key")


@app.get("/health")
def health(request: Request):
    with db_cursor() as cur:
        cur.execute("SELECT 1 AS ok")
    ingestor: MqttIngestor = request.app.state.ingestor
    return {
        "status": "ok",
        "mqtt_connected": ingestor.is_connected(),
        "mqtt_host": settings.MQTT_HOST,
        "mqtt_topic": settings.MQTT_TOPIC,
    }


@app.get("/api/devices")
def list_devices():
    with db_cursor() as cur:
        cur.execute(
            """
            SELECT id, name, device_type, topic, online, last_seen, last_payload
            FROM devices
            ORDER BY name
            """
        )
        return cur.fetchall()


@app.get("/api/products")
def list_products():
    with db_cursor() as cur:
        cur.execute(
            """
            SELECT id, name, current_price_cents, updated_at
            FROM products
            ORDER BY name
            """
        )
        return cur.fetchall()


@app.get("/api/temperatures/latest")
def latest_temperatures():
    with db_cursor() as cur:
        cur.execute(
            """
            SELECT
              d.id AS device_id,
              d.name,
              d.device_type,
              d.online,
              d.last_seen,
              t.temp_c,
              t.setpoint_c,
              t.compressor,
              t.recorded_at
            FROM devices d
            LEFT JOIN LATERAL (
              SELECT temp_c, setpoint_c, compressor, recorded_at
              FROM temperature_readings r
              WHERE r.device_id = d.id
              ORDER BY recorded_at DESC
              LIMIT 1
            ) t ON TRUE
            WHERE d.device_type IN ('fridge', 'freezer')
            ORDER BY d.name
            """
        )
        return cur.fetchall()


@app.get("/api/temperatures/history")
def temperature_history(
    device: str | None = None,
    limit: int = Query(default=100, ge=1, le=1000),
):
    with db_cursor() as cur:
        if device:
            cur.execute(
                """
                SELECT
                  r.id, d.name AS device, r.temp_c, r.setpoint_c,
                  r.compressor, r.recorded_at
                FROM temperature_readings r
                JOIN devices d ON d.id = r.device_id
                WHERE d.name = %s
                ORDER BY r.recorded_at DESC
                LIMIT %s
                """,
                (device, limit),
            )
        else:
            cur.execute(
                """
                SELECT
                  r.id, d.name AS device, r.temp_c, r.setpoint_c,
                  r.compressor, r.recorded_at
                FROM temperature_readings r
                JOIN devices d ON d.id = r.device_id
                ORDER BY r.recorded_at DESC
                LIMIT %s
                """,
                (limit,),
            )
        return cur.fetchall()


@app.get("/api/prices/history")
def price_history(
    device: str | None = None,
    limit: int = Query(default=100, ge=1, le=1000),
):
    with db_cursor() as cur:
        if device:
            cur.execute(
                """
                SELECT
                  h.id, d.name AS device, h.price_cents, h.recorded_at
                FROM price_history h
                JOIN devices d ON d.id = h.device_id
                WHERE d.name = %s
                ORDER BY h.recorded_at DESC
                LIMIT %s
                """,
                (device, limit),
            )
        else:
            cur.execute(
                """
                SELECT
                  h.id, d.name AS device, h.price_cents, h.recorded_at
                FROM price_history h
                JOIN devices d ON d.id = h.device_id
                ORDER BY h.recorded_at DESC
                LIMIT %s
                """,
                (limit,),
            )
        return cur.fetchall()


@app.post("/api/commands")
def send_command(
    req: CommandRequest,
    request: Request,
    x_api_key: str | None = Header(default=None),
):
    require_api_key(x_api_key)
    ingestor: MqttIngestor = request.app.state.ingestor
    try:
        ingestor.publish(req.topic, req.payload)
    except RuntimeError as exc:
        raise HTTPException(status_code=503, detail=str(exc))
    with db_cursor(commit=True) as cur:
        cur.execute(
            "INSERT INTO commands (topic, payload) VALUES (%s, %s) RETURNING id, created_at",
            (req.topic, req.payload),
        )
        row = cur.fetchone()
    return {
        "published": True,
        "id": row["id"],
        "topic": req.topic,
        "payload": req.payload,
        "created_at": row["created_at"],
    }


@app.get("/api/commands")
def list_commands(limit: int = Query(default=50, ge=1, le=500)):
    with db_cursor() as cur:
        cur.execute(
            """
            SELECT id, topic, payload, created_at
            FROM commands
            ORDER BY created_at DESC
            LIMIT %s
            """,
            (limit,),
        )
        return cur.fetchall()
