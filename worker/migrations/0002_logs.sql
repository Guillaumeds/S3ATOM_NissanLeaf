-- One row per drive-log file uploaded from the logger's SD card (the file itself is in R2, bucket leaf-logs).
CREATE TABLE logs (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  ts INTEGER NOT NULL,          -- upload time, unix seconds
  device TEXT NOT NULL,
  seq INTEGER NOT NULL,         -- file number on the card (L0000123.BIN)
  file_id INTEGER NOT NULL,     -- random, from the file header
  boot_id INTEGER NOT NULL,     -- random per logger power-on: files of one drive share it
  start_ms INTEGER NOT NULL,    -- logger clock at the first record
  start_unix INTEGER,           -- UTC at the first record, NULL if the logger didn't know the time yet
  size INTEGER NOT NULL,
  r2_key TEXT NOT NULL UNIQUE
);
CREATE INDEX logs_start ON logs (start_unix);
