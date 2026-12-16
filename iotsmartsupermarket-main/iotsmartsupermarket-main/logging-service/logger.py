
import os
import json
import time
import uuid
import logging

import psycopg2
import paho.mqtt.client as mqtt


logging.basicConfig(
    level=logging.INFO,
    format="%(asctime)s [%(levelname)s] %(message)s"
)

# Database configuration
DB_CONFIG = {
    "host": os.getenv("DB_HOST", "localhost"),
    "port": int(os.getenv("DB_PORT", 5432)),
    "dbname": os.getenv("DB_NAME", "supermarket_db"),
    "user": os.getenv("DB_USER", "admin"),
    "password": os.getenv("DB_PASSWORD", "")
}

# MQTT configuration
MQTT_HOST = os.getenv("MQTT_HOST", "broker.hivemq.com")
MQTT_PORT = int(os.getenv("MQTT_PORT", 1883))
MQTT_TOPIC = os.getenv(
    "MQTT_TOPIC",
    "20236043supermarket/product/+/+/price_changed"
)


def connect_database():
    while True:
        try:
            conn = psycopg2.connect(**DB_CONFIG)
            conn.autocommit = False
            logging.info("Connected to PostgreSQL")
            return conn
        except psycopg2.Error as e:
            logging.error("Database connection failed: %s", e)
            time.sleep(5)


db = connect_database()


def on_connect(client, userdata, flags, reason_code, properties):
    if reason_code == 0:
        logging.info("Connected to MQTT broker")
        client.subscribe(MQTT_TOPIC)
        logging.info("Subscribed: %s", MQTT_TOPIC)
    else:
        logging.error("MQTT connection failed: %s", reason_code)


def on_message(client, userdata, msg):
    global db

    try:
        data = json.loads(msg.payload.decode("utf-8"))

        # Validate event
        if data.get("event") != "price_changed":
            return

        product = data["product"]
        old_price = float(data["old_price"])
        new_price = float(data["new_price"])
        sender = data["sender"]

        if not product or not sender:
            raise ValueError("Missing product or sender")

        if old_price < 0 or new_price < 0:
            raise ValueError("Invalid price")

        command_id = data.get("command_id")
        if command_id:
            command_id = str(uuid.UUID(command_id))

        cursor = db.cursor()

        cursor.execute("""
            INSERT INTO price_change_logs (
                product_name,
                old_price,
                new_price,
                sender,
                mqtt_topic,
                command_id
            )
            VALUES (%s, %s, %s, %s, %s, %s)
            ON CONFLICT (command_id) DO NOTHING
        """, (
            product,
            old_price,
            new_price,
            sender,
            msg.topic,
            command_id
        ))

        db.commit()
        cursor.close()

        logging.info(
            "Price changed: %s | %.2f -> %.2f | sender=%s",
            product, old_price, new_price, sender
        )

    except (ValueError, KeyError, json.JSONDecodeError) as e:
        logging.error("Invalid MQTT event: %s", e)

    except psycopg2.Error as e:
        db.rollback()
        logging.error("Database insert failed: %s", e)


client = mqtt.Client(
    mqtt.CallbackAPIVersion.VERSION2,
    client_id="supermarket_price_logger"
)

client.on_connect = on_connect
client.on_message = on_message

client.reconnect_delay_set(min_delay=1, max_delay=30)

client.connect(MQTT_HOST, MQTT_PORT, 60)
client.loop_forever()
