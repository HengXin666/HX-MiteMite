"""Persistent job queue in SQLite (WAL): survives restarts, one row per (source, backend, params)"""

import json
import sqlite3
import time
from dataclasses import dataclass
from pathlib import Path

SCHEMA = """
CREATE TABLE IF NOT EXISTS jobs (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    source TEXT NOT NULL,
    source_key TEXT NOT NULL,
    backend TEXT NOT NULL,
    params TEXT NOT NULL,
    state TEXT NOT NULL DEFAULT 'queued',
    cache_key TEXT,
    segments_done INTEGER NOT NULL DEFAULT 0,
    segments_total INTEGER NOT NULL DEFAULT 0,
    final_path TEXT,
    message TEXT,
    created REAL NOT NULL,
    updated REAL NOT NULL,
    UNIQUE (source_key, backend, params)
);
CREATE INDEX IF NOT EXISTS jobs_state ON jobs (state, id);
CREATE INDEX IF NOT EXISTS jobs_source ON jobs (source);
"""

# queued -> running -> done | failed; running -> paused -> running; any -> cancelled
STATES = ("queued", "running", "paused", "done", "failed", "cancelled")
# when a job may run (pause.reason): now ignores the battery, ac is the default, idle also waits for a quiet machine
SCHEDULES = ("now", "ac", "idle")

# columns added after the first release, with their definitions; added on open, so an old queue.db keeps its jobs
MIGRATIONS = {
    "held": "INTEGER NOT NULL DEFAULT 0",
    "schedule": "TEXT NOT NULL DEFAULT 'ac'",
    "seg_seconds": "REAL NOT NULL DEFAULT 0",
}


@dataclass
class Job:
    id: int
    source: str
    source_key: str
    backend: str
    params: dict
    state: str
    cache_key: str | None
    segments_done: int
    segments_total: int
    final_path: str | None
    message: str | None
    created: float
    updated: float
    held: int = 0
    schedule: str = "ac"
    seg_seconds: float = 0.0

    @property
    def progress(self) -> float:
        if self.state == "done":
            return 1.0
        return self.segments_done / self.segments_total if self.segments_total else 0.0

    def to_json(self) -> dict:
        d = dict(self.__dict__)
        d["progress"] = round(self.progress, 4)
        d["held"] = bool(self.held)
        left = self.segments_total - self.segments_done
        d["eta_s"] = round(left * self.seg_seconds) if self.seg_seconds > 0 and left > 0 and self.state != "done" else None
        return d


def canonical(params: dict) -> str:
    return json.dumps(params, sort_keys=True, separators=(",", ":"))


class JobQueue:
    def __init__(self, path: Path):
        path.parent.mkdir(parents=True, exist_ok=True)
        self.db = sqlite3.connect(str(path), timeout=30, isolation_level=None)
        self.db.row_factory = sqlite3.Row
        self.db.execute("PRAGMA journal_mode=WAL")
        self.db.execute("PRAGMA busy_timeout=30000")
        self.db.executescript(SCHEMA)
        have = {r["name"] for r in self.db.execute("PRAGMA table_info(jobs)")}
        for col, decl in MIGRATIONS.items():
            if col not in have:
                self.db.execute(f"ALTER TABLE jobs ADD COLUMN {col} {decl}")

    def close(self):
        self.db.close()

    def _job(self, row) -> Job | None:
        if row is None:
            return None
        d = dict(row)
        d["params"] = json.loads(d["params"])
        return Job(**d)

    def enqueue(self, source: str, source_key: str, backend: str, params: dict, schedule: str = "ac") -> Job:
        """Adds a job, or requeues the existing one for the same source and settings unless it is done or running"""
        if schedule not in SCHEDULES:
            raise ValueError(schedule)
        now = time.time()
        p = canonical(params)
        self.db.execute(
            "INSERT INTO jobs (source, source_key, backend, params, created, updated, schedule) VALUES (?,?,?,?,?,?,?) "
            "ON CONFLICT (source_key, backend, params) DO UPDATE SET source=excluded.source, updated=excluded.updated, "
            "schedule=excluded.schedule, held=0, "
            "state=CASE WHEN state IN ('done','running') THEN state ELSE 'queued' END, "
            "message=CASE WHEN state IN ('done','running') THEN message ELSE NULL END",
            (source, source_key, backend, p, now, now, schedule),
        )
        row = self.db.execute(
            "SELECT * FROM jobs WHERE source_key=? AND backend=? AND params=?", (source_key, backend, p)
        ).fetchone()
        return self._job(row)

    def get(self, job_id: int) -> Job | None:
        return self._job(self.db.execute("SELECT * FROM jobs WHERE id=?", (job_id,)).fetchone())

    def for_source(self, source: str) -> Job | None:
        """The newest job for a file path"""
        return self._job(
            self.db.execute(
                "SELECT * FROM jobs WHERE source=? ORDER BY updated DESC, id DESC LIMIT 1", (source,)
            ).fetchone()
        )

    def all(self) -> list[Job]:
        return [self._job(r) for r in self.db.execute("SELECT * FROM jobs ORDER BY id")]

    def next_runnable(self) -> Job | None:
        return self._job(
            self.db.execute(
                "SELECT * FROM jobs WHERE state IN ('queued','paused') AND held=0 ORDER BY id LIMIT 1"
            ).fetchone()
        )

    def update(self, job_id: int, **fields):
        for k in fields:
            if k not in ("state", "cache_key", "segments_done", "segments_total", "final_path", "message", "held", "seg_seconds"):
                raise KeyError(k)
        if "state" in fields and fields["state"] not in STATES:
            raise ValueError(fields["state"])
        fields["updated"] = time.time()
        cols = ", ".join(f"{k}=?" for k in fields)
        self.db.execute(f"UPDATE jobs SET {cols} WHERE id=?", (*fields.values(), job_id))

    def delete(self, job_id: int):
        self.db.execute("DELETE FROM jobs WHERE id=?", (job_id,))

    def recover(self) -> int:
        """Jobs left 'running' by a runner that died; only called while holding the runner lock"""
        return self.db.execute("UPDATE jobs SET state='queued' WHERE state='running'").rowcount
