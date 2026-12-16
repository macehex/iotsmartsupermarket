
CREATE TABLE IF NOT EXISTS price_change_logs (
    id BIGSERIAL PRIMARY KEY,
    product_name VARCHAR(100) NOT NULL,
    old_price NUMERIC(12,2) NOT NULL,
    new_price NUMERIC(12,2) NOT NULL,
    sender VARCHAR(100) NOT NULL,
    changed_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    mqtt_topic VARCHAR(255),
    command_id UUID UNIQUE
);

CREATE INDEX IF NOT EXISTS idx_product
ON price_change_logs(product_name);

CREATE INDEX IF NOT EXISTS idx_changed_at
ON price_change_logs(changed_at);

CREATE INDEX IF NOT EXISTS idx_sender
ON price_change_logs(sender);
