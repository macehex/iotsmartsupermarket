The PostgreSQL password is stored only in ~/supermarket/server/.env on the server. View credentials with:
gcloud compute ssh my-free-server-supermarket --zone=us-central1-a --project=my-hanoi-data-project \
  --command="grep -E 'POSTGRES_PASSWORD|API_KEY' ~/supermarket/server/.env"

Access from your laptop
gcloud compute ssh my-free-server-supermarket \
  --zone=us-central1-a --project=my-hanoi-data-project \
  -- -L 8000:127.0.0.1:8000 -L 5432:127.0.0.1:5432
Then open:
-Swagger: http://localhost:8000/docs
-Devices: http://localhost:8000/api/devices
-PostgreSQL: psql -h 127.0.0.1 -p 5432 -U supermarket -d supermarket
