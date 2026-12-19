CREATE TABLE IF NOT EXISTS devices (id TEXT PRIMARY KEY, first INTEGER);
CREATE TABLE IF NOT EXISTS opens (id TEXT, day TEXT, PRIMARY KEY (id, day));
CREATE TABLE IF NOT EXISTS hearts (id TEXT PRIMARY KEY, at INTEGER);
-- Launcher keys (POST /key): one row per key, and the devices each key has played on.
CREATE TABLE IF NOT EXISTS keys (id TEXT PRIMARY KEY, name TEXT, revoked INTEGER DEFAULT 0, max_devices INTEGER DEFAULT 2, first INTEGER);
CREATE TABLE IF NOT EXISTS key_devices (key TEXT, device TEXT, first INTEGER, last INTEGER, PRIMARY KEY (key, device));
