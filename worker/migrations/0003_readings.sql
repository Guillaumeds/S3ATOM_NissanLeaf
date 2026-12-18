-- Decoded car data and the dictionary that explains it. Filled by tools/leafdb.py (GitHub Actions job "decode"),
-- not by the Worker. Every table and column is described in meta_tables / meta_columns (SQLite has no column
-- comments); docs/reference/leaf-database.md is generated from the same text.

-- What each table is for
CREATE TABLE meta_tables (
  name TEXT PRIMARY KEY,
  about TEXT NOT NULL
);

-- What each column means
CREATE TABLE meta_columns (
  table_name TEXT NOT NULL,
  column_name TEXT NOT NULL,
  type TEXT NOT NULL,
  unit TEXT,
  about TEXT NOT NULL,
  PRIMARY KEY (table_name, column_name)
);

-- Control units on the car and how to ask them for data (from data/leaf/ecus.json)
CREATE TABLE ref_units (
  name TEXT PRIMARY KEY,
  req TEXT NOT NULL,            -- CAN ID the logger sends requests to, e.g. 0x79B
  rsp TEXT,                     -- CAN ID the unit answers on
  about TEXT,
  protocol TEXT,
  known_reads TEXT,             -- JSON list of known requests
  safety INTEGER NOT NULL,      -- 1 = brakes/steering/airbag: asked only while the car stands still
  status TEXT,
  source TEXT
);

-- Broadcast messages on the car's CAN bus (from data/leaf/broadcast.json)
CREATE TABLE ref_messages (
  id TEXT PRIMARY KEY,          -- e.g. 0x385
  name TEXT,
  dlc INTEGER,
  sender TEXT,
  about TEXT,
  seen INTEGER NOT NULL,        -- 1 = seen on this car
  warning INTEGER NOT NULL,     -- 1 = carries warning lamp / fault state
  status TEXT,
  source TEXT
);

-- Every reading the decoder produces: one row per key used in minutes.readings
CREATE TABLE ref_keys (
  key TEXT PRIMARY KEY,         -- e.g. tyre_fl_psi, SteeringAngle, cell_17_v
  kind TEXT NOT NULL,           -- this_car | broadcast | diag | gps
  origin TEXT NOT NULL,         -- 0x385 / 'LBC 21 01' / gps
  layout TEXT,                  -- where the value sits in the frame or answer
  scale REAL,
  offset REAL,
  unit TEXT,
  about TEXT,
  status TEXT,                  -- how sure we are
  source TEXT
);

-- Fault codes we can explain (from data/leaf/dtc.json)
CREATE TABLE ref_dtc (
  code TEXT NOT NULL,
  ecu TEXT NOT NULL,
  system TEXT,
  meaning TEXT,
  light TEXT,
  source TEXT,
  PRIMARY KEY (code, ecu)
);

-- One row per minute of driving/charging: every reading, every CAN ID, every diagnostic answer of that minute
CREATE TABLE minutes (
  device TEXT NOT NULL,
  minute INTEGER NOT NULL,      -- UTC unix seconds at the start of the minute
  readings TEXT NOT NULL,       -- JSON {key: [avg, min, max, last, samples]}
  frames TEXT NOT NULL,         -- JSON {"0x385": [frames, distinct payloads, last payload hex]}
  answers TEXT NOT NULL,        -- JSON {"LBC 21 01": [answers, last answer hex]}
  PRIMARY KEY (device, minute)
);

-- Fault codes control units reported
CREATE TABLE faults (
  device TEXT NOT NULL,
  unit TEXT NOT NULL,
  code TEXT NOT NULL,           -- e.g. C1704 (failure-type byte in detail)
  detail TEXT,                  -- raw bytes after the code (status / failure type), hex
  first_ts INTEGER NOT NULL,
  last_ts INTEGER NOT NULL,
  reads INTEGER NOT NULL,
  PRIMARY KEY (device, unit, code)
);

-- Which uploaded log files are decoded
CREATE TABLE decoded_logs (
  log_id INTEGER PRIMARY KEY,   -- logs.id
  ts INTEGER NOT NULL,
  minutes INTEGER NOT NULL,
  frames INTEGER NOT NULL,
  note TEXT
);

-- Long format: one row per minute per reading, with its meaning
CREATE VIEW readings AS
SELECT m.device, m.minute, j.key AS key,
       json_extract(j.value, '$[0]') AS avg, json_extract(j.value, '$[1]') AS min,
       json_extract(j.value, '$[2]') AS max, json_extract(j.value, '$[3]') AS last,
       json_extract(j.value, '$[4]') AS samples
FROM minutes m, json_each(m.readings) j;

CREATE VIEW readings_explained AS
SELECT r.*, k.unit, k.about, k.status, k.kind, k.origin
FROM readings r LEFT JOIN ref_keys k ON k.key = r.key;

-- Which unit answers which request (everything the poller has found)
CREATE VIEW diag_inventory AS
SELECT j.key AS request, COUNT(*) AS minutes_seen, MIN(m.minute) AS first_minute, MAX(m.minute) AS last_minute,
       json_extract(j.value, '$[1]') AS sample
FROM minutes m, json_each(m.answers) j GROUP BY j.key;
