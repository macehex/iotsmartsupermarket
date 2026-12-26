# Supermarket backend (FastAPI + PostgreSQL + MQTT ingest)

The ESP32 firmware stays unchanged: it keeps publishing to `broker.hivemq.com`.
This service subscribes to `20236043supermarket/#`, parses the existing JSON
status messages, and stores them in PostgreSQL. It also exposes a REST API.

## What gets stored

- `devices`: every node seen on MQTT, online/offline state, last payload
- `products`: latest price for each price-tag product
- `price_history`: inserted when a product's price changes
- `temperature_readings`: inserted when fridge/freezer temperature or state changes
- `commands`: commands sent through the API

## Deploy on the GCP server

Connect to the VM:

```bash
gcloud compute ssh my-free-server-supermarket \
  --zone=<zone> --project=<gcp_project_id> --tunnel-through-iap
```

Install Docker + Compose plugin (Ubuntu/Debian):

```bash
sudo apt update
sudo apt install -y docker.io docker-compose-v2 git
sudo systemctl enable --now docker
sudo usermod -aG docker "$USER"
newgrp docker
```

Add swap (recommended for the 1 GB free-tier e2-micro):

```bash
sudo fallocate -l 1G /swapfile
sudo chmod 600 /swapfile
sudo mkswap /swapfile
sudo swapon /swapfile
echo '/swapfile none swap sw 0 0' | sudo tee -a /etc/fstab
```

Get the project onto the VM (choose one):

```bash
# Option 1: clone your git repo
git clone <your_repo_url> supermarket
# Option 2: copy only the server folder from your laptop
# gcloud compute scp --recurse server <user>@my-free-server-supermarket:~/supermarket \
#   --zone=<zone> --project=<gcp_project_id> --tunnel-through-iap
```

Configure and start:

```bash
cd supermarket/server
cp .env.example .env
nano .env        # set a strong POSTGRES_PASSWORD (URL-safe chars) and optionally API_KEY
docker compose up -d --build
docker compose ps
docker compose logs -f api
```

Check health inside the VM:

```bash
curl http://127.0.0.1:8000/health
```

Expected: `{"status":"ok","mqtt_connected":true,...}`.

## Open API / DB from your laptop (SSH tunnels)

```bash
gcloud compute ssh my-free-server-supermarket \
  --zone=<zone> --project=<gcp_project_id> --tunnel-through-iap \
  -- -L 8000:127.0.0.1:8000 -L 5432:127.0.0.1:5432
```

While that session is open:

- Swagger UI: http://localhost:8000/docs
- API: http://localhost:8000/api/devices
- psql:

```bash
psql -h 127.0.0.1 -p 5432 -U supermarket -d supermarket
```

Ports 5432 and 8000 are bound to `127.0.0.1` on the VM and are not exposed publicly.

## Useful API endpoints

| Method | Path | Purpose |
| --- | --- | --- |
| GET | `/health` | DB + MQTT status |
| GET | `/api/devices` | All nodes and their latest payload/online state |
| GET | `/api/products` | Latest price per product |
| GET | `/api/temperatures/latest` | Latest fridge/freezer reading |
| GET | `/api/temperatures/history?device=fridge01&limit=100` | Temperature history |
| GET | `/api/prices/history?device=chicken&limit=100` | Price history |
| POST | `/api/commands` | Publish an MQTT command (optional `X-API-Key` header) |
| GET | `/api/commands` | Command log |

Example command through the API:

```bash
curl -X POST http://localhost:8000/api/commands \
  -H "Content-Type: application/json" \
  -H "X-API-Key: <your_api_key_if_set>" \
  -d '{"topic":"20236043supermarket/product/meats/chicken/cmd","payload":"price -20%"}'
```

## Quick SQL checks

```sql
SELECT name, device_type, online, last_seen, last_payload FROM devices;
SELECT * FROM products;
SELECT * FROM price_history ORDER BY recorded_at DESC LIMIT 10;
SELECT * FROM temperature_readings ORDER BY recorded_at DESC LIMIT 10;
```

## Notes

- ESP32 firmware is not changed; MQTT broker/topics and ThingSpeak still work.
- Stop and remove containers: `docker compose down` (data stays in `pgdata` volume).
- Backup: `docker compose exec db pg_dump -U supermarket supermarket > backup.sql`.
