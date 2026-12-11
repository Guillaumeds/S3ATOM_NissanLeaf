-- One row per status report from the logger (every 30 s while it has Wi-Fi).
CREATE TABLE status (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  ts INTEGER NOT NULL,          -- server time, unix seconds
  device TEXT NOT NULL,
  fw TEXT,
  data TEXT NOT NULL            -- the report as sent (JSON)
);
CREATE INDEX status_ts ON status (ts);
