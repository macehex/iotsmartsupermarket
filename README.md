# run guide
Bật docker desktop
Mở folder iot supermarket main trên vscode
Mở terminal của vscode, cd vào folder logging service
docker compose config
docker compose up -d --build
docker exec -it supermarket_db psql -U admin -d supermarket_db 

Trên MQTT
Topic: topic: 20236043supermarket/product/meats/chicken/price_changed
Nội dung:
{
  "event": "price_changed",
  "product": "chicken",
  "old_price": 5.99,
  "new_price": 4.79,
  "sender": "admin_01",
  "command_id": "550e8400-e29b-41d4-a716-446655440000"
}

-> docker sẽ lưu lại log của message này


# if using cli 
subscribe with logs
```
mqttx sub -h broker.emqx.io -p 1883 -t 'ENTER MAIN TOPIC/#' -v
```
```
mqttx pub -h broker.emqx.io -p 1883 -t 'ENTER TOPIC' -m  '{
      "event": "price_changed",
      "product": "chicken",
      "old_price": 5.99,
      "new_price": 4.79,
      "sender": "admin_01",
      "command_id": "550e8400-e29b-41d4-a716-446655440000"
    }'
  
```
# uninstall guide
