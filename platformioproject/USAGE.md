# Usage Guide — Supermarket IoT Project

This project has two parts:

1. **ESP32 node firmware** (`src/`, `include/`) — reads sensors, drives two LCD1602 displays, publishes MQTT status, accepts MQTT commands, and reports to ThingSpeak.
2. **Cloud backend** (`server/`) — FastAPI service that subscribes to the existing MQTT broker and stores data in PostgreSQL, plus a REST API.

Default device type is `DEV_COMBO`:

- Thermostat logic (DHT22 + relay) running together with price-tag logic
- **LCD1 (I2C `0x27`)** — temperature / setpoint
- **LCD2 (I2C `0x3F`)** — product price tag
- Existing MQTT config (`broker.hivemq.com`, `20236043supermarket/#`) is unchanged

---

## 1. Wiring (ESP32 DevKit V1)

| Component | Pin / wire | ESP32 pin |
|---|---|---|
| **LCD 1 — temperature** (I2C `0x27`) | GND | GND |
| | VCC | VIN / 5V |
| | SDA | **D18** |
| | SCL | **D19** |
| **LCD 2 — price tag** (I2C `0x3F`) | GND | GND |
| | VCC | VIN / 5V |
| | SDA | **D18** (shared with LCD1) |
| | SCL | **D19** (shared with LCD1) |
| **DHT22** | VCC / + | 3V3 |
| | DATA / out / SDA | **D13** |
| | GND / - | GND |
| **Relay module** | VCC | VIN / 5V |
| | GND | GND |
| | IN | **D25** |
| **Reset button** | one side | **D27** |
| | other side | GND |
| **Status LED** | ESP32 D26 → 330Ω → LED anode | **D26** |
| | LED cathode | GND |
| **Relay indicator LED** (demo) | Relay COM → 3V3 | |
| | Relay NO → 330Ω → LED anode | |
| | LED cathode | GND |

### Physical wiring notes

- Both LCDs share the same two I2C wires (`SDA=D18`, `SCL=D19`) in parallel. They must have **different I2C addresses** if you use both at the same time (`DEV_COMBO`).
  - The firmware scans the I2C bus at boot and auto-detects the LCD address, so either the common `0x27` (PCF8574) or `0x3F` (PCF8574A) works for a single-LCD node like `DEV_PRICE_TAG`.
  - It prefers `LCD_TEMP_ADDR` (`0x27`) for the temperature LCD and `LCD_PRICE_ADDR` (`0x3F`) for the price LCD defined in `include/device_config.h`. If only one of those is present, it is used automatically.
  - For `DEV_COMBO` with two LCDs, make sure the backpacks have different addresses — change the A0/A1/A2 solder jumpers on one backpack (or set `LCD_TEMP_ADDR` / `LCD_PRICE_ADDR` to match). Two displays on the same address cannot both work on one bus.
  - Check the Serial Monitor at boot: it prints `[i2c] found device @ 0x..` and `[lcd] price display @ 0x..`. No `[i2c] found` lines means wiring/power is the problem, not the address.
- **5V caution:** many LCD I2C backpacks pull SDA/SCL up to 5V, but ESP32 GPIOs are 3.3V-only. Power the backpacks from 3.3V if they work reliably, or use a bidirectional level shifter for D18/D19.
- DHT22 bare sensor: add a **10kΩ pull-up** from DATA to 3V3. Many DHT22 modules already include it.
- Relay: firmware uses **active HIGH** (`D25 HIGH` = compressor ON). Use a 3.3V-compatible relay module if possible; some 5V relay boards do not trigger reliably from 3.3V logic.
- Do not switch mains voltage unless qualified. For a demo, use a low-voltage LED/load as in `diagram.json`.
- All GNDs must be connected together.
- The Wokwi `diagram.json` already matches this wiring (two LCD1602s on D18/D19, addresses `0x27` and `0x3F`).

---

## 2. Select device type

Edit `include/device_config.h`:

```c
#define DEVICE_TYPE  DEV_COMBO
```

Options:

- `DEV_COMBO` — thermostat + price tag on two LCDs (default)
- `DEV_PRICE_TAG` — price tag only, shown on the price LCD (auto-detected; prefers `0x3F`, falls back to `0x27`)
- `DEV_FRIDGE` — fridge thermostat, shown on the temp LCD (auto-detected; prefers `0x27`)
- `DEV_FREEZER` — freezer thermostat, shown on the temp LCD (auto-detected; prefers `0x27`)
- `DEV_LIGHT` — light control node

For combo mode, choose the product with `PRODUCT_TYPE`:

```c
#define PRODUCT_TYPE PROD_CHICKEN   // PROD_BEEF, PROD_BELLPEPPER, PROD_CARROTS
```

---

## 3. Build, upload, and run

Build with PlatformIO:

```bash
pio run
```

Upload to a physical ESP32:

```bash
pio run -t upload --upload-port /dev/ttyUSB0
pio device monitor -b 115200
```

For Wokwi, run the simulator using `wokwi.toml` and the built firmware in `.pio/build/esp32doit-devkit-v1/`.

### Physical hardware WiFi

Wokwi uses an open guest network. For a real board, change the WiFi settings in `src/main.cpp`:

```c
#define WIFI_SSID      "YOUR_HOTSPOT_NAME"
#define WIFI_PASS      "YOUR_PASSWORD"
#define WIFI_CHANNEL   6
```

Without WiFi, the LCDs and thermostat can still run, but MQTT/ThingSpeak will not work.

The ESP32 needs outbound internet access to reach `broker.hivemq.com` and ThingSpeak.

---

## 4. LCD display behavior

### Temperature LCD (`0x27`)

```text
Temp:  25.0 C
Set:  4.0 COOL
```

- `Set:` shows the current setpoint and compressor state: `COOL` when ON, `IDLE` when OFF.
- The firmware reads **ambient** temperature from the DHT22 and simulates the fridge temperature using the thermostat/cooling model (`COOLING_STEP_C`, `WARMING_FACTOR`, `HYST_C`).

### Price LCD (`0x3F`)

Normal:

```text
CHICKEN     $5.99
```

After a discount:

```text
CHICKEN     $4.79
was $5.99
```

### Indicators and button

- **Button (D27)** — resets the price to its base price.
- **Status LED (D26)** — lit when MQTT is connected (combo/price-tag modes).
- **Relay / indicator LED** — shows compressor ON/OFF.

---

## 5. MQTT commands

Broker: `broker.hivemq.com:1883`  
Root topic: `20236043supermarket`

### Price commands

Topic for the chicken tag:

```text
20236043supermarket/product/meats/chicken/cmd
```

Payloads:

```text
price -20%
price +5%
price set 12.50
reset
```

Also accepted: `-20%`, `chicken -50%`, `meat -20%`.  
Percentages always apply to the **base price** (they do not stack).

### Thermostat commands

Topic for the fridge:

```text
20236043supermarket/appliances/fridges/fridge01/cmd
```

Payload:

```text
setpoint 3.5
```

### Ancestor topics

Each node subscribes to its own `/cmd` topic and all ancestors. For example the chicken tag listens to:

```text
20236043supermarket/product/meats/chicken/cmd
20236043supermarket/product/meats/cmd
20236043supermarket/product/cmd
20236043supermarket/cmd
```

On `DEV_COMBO`:

- `/product/...` messages go to price logic
- `/appliances/...` messages go to thermostat logic
- root `20236043supermarket/cmd` messages are routed by payload: `setpoint ...` → thermostat, otherwise price

### Example with `mosquitto_pub`

```bash
mosquitto_pub -h broker.hivemq.com \
  -t 20236043supermarket/product/meats/chicken/cmd \
  -m "price -20%"
```

---

## 6. Cloud backend (GCP server)

Current deployed server details:

- **Project:** `my-hanoi-data-project`
- **Instance:** `my-free-server-supermarket`
- **Zone:** `us-central1-a`
- **App path on server:** `~/supermarket/server`
- **Ports:** API `127.0.0.1:8000`, PostgreSQL `127.0.0.1:5432` (not exposed publicly)

The backend subscribes to the existing MQTT stream and writes messages to PostgreSQL. ESP32 firmware does not need to change. ThingSpeak continues to work as before.

### Server management

SSH:

```bash
gcloud compute ssh my-free-server-supermarket \
  --zone=us-central1-a --project=my-hanoi-data-project
```

Useful commands on the server:

```bash
cd ~/supermarket/server
docker compose ps
docker compose logs -f api
docker compose restart api
docker compose up -d --build
docker compose down
```

Health check:

```bash
curl http://127.0.0.1:8000/health
```

Expected includes `"status":"ok"` and `"mqtt_connected":true`.

### Credentials

Credentials are stored on the server at `~/supermarket/server/.env` and are not committed to git. View them with:

```bash
gcloud compute ssh my-free-server-supermarket \
  --zone=us-central1-a --project=my-hanoi-data-project \
  --command="grep -E 'POSTGRES_PASSWORD|API_KEY' ~/supermarket/server/.env"
```

### Access from your laptop (SSH tunnels)

```bash
gcloud compute ssh my-free-server-supermarket \
  --zone=us-central1-a --project=my-hanoi-data-project \
  -- -L 8000:127.0.0.1:8000 -L 5432:127.0.0.1:5432
```

Keep this session open while using the API or database locally.

- Swagger UI: <http://localhost:8000/docs>
- API base: <http://localhost:8000>

### API endpoints

| Method | Endpoint | Purpose |
|---|---|---|
| GET | `/health` | DB + MQTT status |
| GET | `/api/devices` | All nodes, online state, last payload |
| GET | `/api/products` | Latest price per product |
| GET | `/api/temperatures/latest` | Latest fridge/freezer readings |
| GET | `/api/temperatures/history?device=fridge01&limit=100` | Temperature history |
| GET | `/api/prices/history?device=chicken&limit=100` | Price history |
| POST | `/api/commands` | Publish an MQTT command |
| GET | `/api/commands` | Command log |

### Send a command through the API

```bash
API_KEY="$(grep ^API_KEY= server/.env | cut -d= -f2-)"

curl -X POST http://localhost:8000/api/commands \
  -H "Content-Type: application/json" \
  -H "X-API-Key: $API_KEY" \
  -d '{"topic":"20236043supermarket/product/meats/chicken/cmd","payload":"price -20%"}'
```

If `API_KEY` is empty, the `X-API-Key` header is not required.

### Query PostgreSQL

```bash
psql -h 127.0.0.1 -p 5432 -U supermarket -d supermarket
```

Useful queries:

```sql
SELECT name, device_type, online, last_seen, last_payload FROM devices;
SELECT * FROM products;
SELECT * FROM price_history ORDER BY recorded_at DESC LIMIT 10;
SELECT * FROM temperature_readings ORDER BY recorded_at DESC LIMIT 10;
```

### Database tables

- `devices` — every node seen on MQTT, online/offline state, last JSON payload
- `products` — latest price per product
- `price_history` — recorded whenever a price changes
- `temperature_readings` — recorded when fridge/freezer temperature, setpoint, or compressor state changes
- `commands` — commands sent through the API

### Backup

```bash
cd ~/supermarket/server
docker compose exec db pg_dump -U supermarket supermarket > backup.sql
```

---

## 7. End-to-end test

1. Start the ESP32 / Wokwi simulation.
2. Check serial monitor: WiFi connected, MQTT subscribed, temperature logs.
3. Open LCDs:
   - temp LCD shows temperature/setpoint
   - price LCD shows `CHICKEN $5.99`
4. Publish `price -20%` by MQTT or API.
5. LCD2 shows discounted price and `was $5.99`.
6. Open SSH tunnel and check:
   - <http://localhost:8000/api/products>
   - <http://localhost:8000/api/prices/history?device=chicken>
   - <http://localhost:8000/api/temperatures/latest>
