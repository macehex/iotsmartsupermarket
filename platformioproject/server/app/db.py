import logging
import time
from contextlib import contextmanager
from pathlib import Path

import psycopg2
from psycopg2 import pool
from psycopg2.extras import RealDictCursor

from app.config import settings

log = logging.getLogger(__name__)

_pool = None
SCHEMA_PATH = Path("/app/schema.sql")


def init_pool(retries: int = 30, delay: float = 2.0) -> None:
    global _pool
    if _pool is not None:
        return
    for attempt in range(1, retries + 1):
        try:
            _pool = pool.ThreadedConnectionPool(
                minconn=1,
                maxconn=10,
                dsn=settings.DATABASE_URL,
            )
            log.info("Connected to PostgreSQL")
            return
        except psycopg2.OperationalError as exc:
            log.warning(
                "PostgreSQL not ready (attempt %d/%d): %s",
                attempt,
                retries,
                exc,
            )
            time.sleep(delay)
    raise RuntimeError("Could not connect to PostgreSQL")


def init_schema() -> None:
    sql = SCHEMA_PATH.read_text(encoding="utf-8")
    with db_cursor(commit=True) as cur:
        cur.execute(sql)
    log.info("Database schema ensured")


@contextmanager
def db_cursor(commit: bool = False):
    if _pool is None:
        raise RuntimeError("Database pool is not initialized")
    conn = _pool.getconn()
    try:
        with conn.cursor(cursor_factory=RealDictCursor) as cur:
            yield cur
        if commit:
            conn.commit()
        else:
            conn.rollback()
    except Exception:
        conn.rollback()
        raise
    finally:
        _pool.putconn(conn)


def close_pool() -> None:
    global _pool
    if _pool is not None:
        _pool.closeall()
        _pool = None
