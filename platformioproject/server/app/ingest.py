import json
import logging
import queue
import threading
import uuid

import paho.mqtt.client as mqtt

from app.config import settings
from app.db import db_cursor

log = logging.getLogger(__name__)


def parse_topic(topic: str):
    """Return (device_name, device_type) from a status topic suffix /status."""
    if not topic.endswith("/status"):
        return None
    base = topic[: -len("/status")]
    parts = base.split("/")
    if not parts:
        return None
    name = parts[-1]
    if "/product/" in base:
        device_type = "price_tag"
    elif "/fridges/" in base:
        device_type = "fridge"
    elif "/freezers/" in base:
        device_type = "freezer"
    elif "/lights/" in base:
        device_type = "light"
    else:
        device_type = "unknown"
    return name, device_type


class MqttIngestor:
    def __init__(self) -> None:
        client_id = f"{settings.MQTT_CLIENT_ID}-{uuid.uuid4().hex[:8]}"
        self.client = mqtt.Client(client_id=client_id, clean_session=True)
        self.client.on_connect = self._on_connect
        self.client.on_disconnect = self._on_disconnect
        self.client.on_message = self._on_message
        self.queue: queue.Queue = queue.Queue(maxsize=1000)
        self._connected = threading.Event()
        self._stop = threading.Event()
        self._worker = threading.Thread(
            target=self._process_loop,
            name="mqtt-db-worker",
            daemon=True,
        )

    def start(self) -> None:
        self._worker.start()
        self.client.connect_async(settings.MQTT_HOST, settings.MQTT_PORT, 60)
        self.client.loop_start()
        log.info(
            "MQTT ingestor connecting to %s:%d topic=%s",
            settings.MQTT_HOST,
            settings.MQTT_PORT,
            settings.MQTT_TOPIC,
        )

    def stop(self) -> None:
        self._stop.set()
        self.client.loop_stop()
        try:
            self.client.disconnect()
        except Exception:
            pass

    def is_connected(self) -> bool:
        return self._connected.is_set()

    def publish(self, topic: str, payload: str) -> None:
        if not self._connected.is_set():
            raise RuntimeError("MQTT broker is not connected")
        info = self.client.publish(topic, payload, qos=0, retain=False)
        if info.rc != mqtt.MQTT_ERR_SUCCESS:
            raise RuntimeError(f"MQTT publish failed (rc={info.rc})")

    def _on_connect(self, client, userdata, flags, rc):
        if rc == 0:
            self._connected.set()
            client.subscribe(settings.MQTT_TOPIC)
            log.info("MQTT connected, subscribed to %s", settings.MQTT_TOPIC)
        else:
            self._connected.clear()
            log.warning("MQTT connect failed, rc=%s", rc)

    def _on_disconnect(self, client, userdata, rc):
        self._connected.clear()
        if rc != 0:
            log.warning("MQTT disconnected, rc=%s (will auto-reconnect)", rc)

    def _on_message(self, client, userdata, msg):
        try:
            self.queue.put_nowait((msg.topic, msg.payload))
        except queue.Full:
            log.warning("MQTT queue full, dropping message on %s", msg.topic)

    def _process_loop(self) -> None:
        while not self._stop.is_set():
            try:
                topic, raw = self.queue.get(timeout=0.5)
            except queue.Empty:
                continue
            try:
                self._handle_message(topic, raw)
            except Exception:
                log.exception("Failed to process MQTT message on %s", topic)
            finally:
                self.queue.task_done()

    def _handle_message(self, topic: str, raw: bytes) -> None:
        parsed = parse_topic(topic)
        if parsed is None:
            return
        name, device_type = parsed
        try:
            payload = json.loads(raw.decode("utf-8"))
        except Exception:
            log.warning("Ignoring non-JSON message on %s: %r", topic, raw[:100])
            return
        if not isinstance(payload, dict):
            return

        online = bool(payload.get("online", True))

        with db_cursor(commit=True) as cur:
            cur.execute(
                """
                INSERT INTO devices (name, device_type, topic, online, last_seen, last_payload)
                VALUES (%s, %s, %s, %s, now(), %s::jsonb)
                ON CONFLICT (topic) DO UPDATE SET
                  name = EXCLUDED.name,
                  device_type = EXCLUDED.device_type,
                  online = EXCLUDED.online,
                  last_seen = now(),
                  last_payload = EXCLUDED.last_payload
                RETURNING id
                """,
                (name, device_type, topic, online, json.dumps(payload)),
            )
            device_id = cur.fetchone()["id"]

            if device_type == "price_tag" and "price_usd" in payload:
                price_cents = int(round(float(payload["price_usd"]) * 100))
                cur.execute(
                    "SELECT current_price_cents FROM products WHERE name = %s",
                    (name,),
                )
                row = cur.fetchone()
                old_price = row["current_price_cents"] if row else None
                if old_price != price_cents:
                    cur.execute(
                        """
                        INSERT INTO price_history (device_id, price_cents)
                        VALUES (%s, %s)
                        """,
                        (device_id, price_cents),
                    )
                cur.execute(
                    """
                    INSERT INTO products (name, current_price_cents, updated_at)
                    VALUES (%s, %s, now())
                    ON CONFLICT (name) DO UPDATE SET
                      current_price_cents = EXCLUDED.current_price_cents,
                      updated_at = now()
                    """,
                    (name, price_cents),
                )

            if device_type in ("fridge", "freezer") and "temp_c" in payload:
                temp_c = float(payload["temp_c"])
                setpoint_c = payload.get("setpoint_c")
                setpoint_c = None if setpoint_c is None else float(setpoint_c)
                compressor = payload.get("compressor")
                if compressor is not None:
                    compressor = bool(compressor)

                cur.execute(
                    """
                    SELECT temp_c, setpoint_c, compressor
                    FROM temperature_readings
                    WHERE device_id = %s
                    ORDER BY recorded_at DESC
                    LIMIT 1
                    """,
                    (device_id,),
                )
                last = cur.fetchone()
                changed = (
                    last is None
                    or abs(last["temp_c"] - temp_c) >= 0.05
                    or last["setpoint_c"] != setpoint_c
                    or last["compressor"] != compressor
                )
                if changed:
                    cur.execute(
                        """
                        INSERT INTO temperature_readings
                          (device_id, temp_c, setpoint_c, compressor)
                        VALUES (%s, %s, %s, %s)
                        """,
                        (device_id, temp_c, setpoint_c, compressor),
                    )
