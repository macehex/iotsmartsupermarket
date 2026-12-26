import os


class Settings:
    DATABASE_URL: str = os.getenv(
        "DATABASE_URL",
        "postgresql://supermarket:supermarket@db:5432/supermarket",
    )
    MQTT_HOST: str = os.getenv("MQTT_HOST", "broker.hivemq.com")
    MQTT_PORT: int = int(os.getenv("MQTT_PORT", "1883"))
    MQTT_TOPIC: str = os.getenv("MQTT_TOPIC", "20236043supermarket/#")
    MQTT_CLIENT_ID: str = os.getenv("MQTT_CLIENT_ID", "supermarket-backend")
    API_KEY: str = os.getenv("API_KEY", "")
    TZ: str = os.getenv("TZ", "UTC")


settings = Settings()
