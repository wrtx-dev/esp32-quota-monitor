-- D1 schema for the online firmware flasher site.
-- Privacy: raw client IP addresses are never stored; only a salted hash prefix.

CREATE TABLE IF NOT EXISTS visits (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  ts INTEGER NOT NULL,
  event TEXT NOT NULL DEFAULT 'pageview', -- pageview | download | flash_click
  path TEXT,
  country TEXT,
  city TEXT,
  colo TEXT,
  ua TEXT,
  referer TEXT,
  ip_hash TEXT,
  is_bot INTEGER NOT NULL DEFAULT 0
);

CREATE INDEX IF NOT EXISTS idx_visits_ts ON visits (ts);
CREATE INDEX IF NOT EXISTS idx_visits_event ON visits (event);

CREATE TABLE IF NOT EXISTS flashes (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  ts INTEGER NOT NULL,               -- start time (ms)
  finished_ts INTEGER,               -- finish time (ms)
  status TEXT NOT NULL DEFAULT 'started', -- started | success | failed | cancelled
  firmware TEXT,                     -- firmware version from manifest
  chip TEXT,                         -- detected chip description
  duration_ms INTEGER,
  error TEXT,
  country TEXT,
  ua TEXT,
  ip_hash TEXT
);

CREATE INDEX IF NOT EXISTS idx_flashes_ts ON flashes (ts);
CREATE INDEX IF NOT EXISTS idx_flashes_status ON flashes (status);
