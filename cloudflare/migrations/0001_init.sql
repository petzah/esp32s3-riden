-- Daily totals only: no row stands for a single request, and none holds an IP address.

-- Update checks and firmware downloads.
CREATE TABLE requests (
  day TEXT NOT NULL,           -- UTC, 2026-12-31
  kind TEXT NOT NULL,          -- check, download
  board TEXT NOT NULL,
  model TEXT NOT NULL,         -- of the PSU, "unknown" before the first detection
  from_version TEXT NOT NULL,  -- running on the dongle
  to_version TEXT NOT NULL,    -- the latest release (check), the one downloaded (download)
  why TEXT NOT NULL,           -- start, timer, button, retry; "" for a download
  count INTEGER NOT NULL,
  PRIMARY KEY (day, kind, board, model, from_version, to_version, why)
) WITHOUT ROWID;

-- Everything else a check says, each on its own: never two of them in one row.
CREATE TABLE extras (
  day TEXT NOT NULL,
  name TEXT NOT NULL,          -- psu, reset, update, signal, mem, ha
  value TEXT NOT NULL,
  per TEXT NOT NULL,           -- the model (psu), version (reset, update) or board (signal, mem) it belongs to
  count INTEGER NOT NULL,
  PRIMARY KEY (day, name, value, per)
) WITHOUT ROWID;

-- Releases seen so far. A dongle that says it runs anything else is counted as "other".
CREATE TABLE releases (
  version TEXT PRIMARY KEY,
  first_seen TEXT NOT NULL
) WITHOUT ROWID;
