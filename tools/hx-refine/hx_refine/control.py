"""What the player's toolbox asks for besides enqueue and status: job control, models, the cache"""

import hashlib
import json
import shutil
import time
from pathlib import Path

from . import media, models, paths
from .jobqueue import Job, JobQueue

VIDEO_EXT = {".mkv", ".mp4", ".webm", ".avi", ".mov", ".m4v", ".flv", ".wmv", ".ts", ".m2ts", ".rmvb"}
DIR_LIMIT = 500  # videos taken from one dropped folder


class ControlError(RuntimeError):
    pass


def expand(items: list[str]) -> list[Path]:
    """Files as given, folders as the videos under them (sorted, at most DIR_LIMIT each)"""
    out: list[Path] = []
    for it in items:
        p = Path(it).expanduser().resolve()
        if p.is_dir():
            found = sorted(f for f in p.rglob("*") if f.is_file() and f.suffix.lower() in VIDEO_EXT)
            out.extend(found[:DIR_LIMIT])
        elif p.is_file():
            out.append(p)
        else:
            raise ControlError(f"no such file: {p}")
    seen, uniq = set(), []
    for p in out:
        if p not in seen:
            seen.add(p)
            uniq.append(p)
    return uniq


def resolve_params(src: Path, params: dict) -> dict:
    """height=keep becomes the source's own height"""
    if params.get("height") == "keep":
        params = {**params, "height": str(media.probe(src).height)}
    return params


def _job(q: JobQueue, job_id: int) -> Job:
    j = q.get(job_id)
    if j is None:
        raise ControlError(f"no job {job_id}")
    return j


def _targets(q: JobQueue, job_id: int | None) -> list[Job]:
    return [_job(q, job_id)] if job_id is not None else q.all()


def pause(q: JobQueue, job_id: int | None):
    """Holds unfinished jobs; a running one stops after its current segment"""
    for j in _targets(q, job_id):
        if j.state in ("queued", "running", "paused"):
            q.update(j.id, held=1, **({"state": "paused", "message": "held"} if j.state != "running" else {}))


def resume(q: JobQueue, job_id: int | None):
    for j in _targets(q, job_id):
        if j.held or j.state == "paused":
            fields = {"held": 0}
            if j.state in ("paused", "queued"):
                fields.update(state="queued", message=None)
            q.update(j.id, **fields)


def retry(q: JobQueue, job_id: int):
    j = _job(q, job_id)
    if j.state in ("failed", "cancelled"):
        q.update(j.id, state="queued", held=0, message=None)


def cancel(q: JobQueue, job_id: int):
    j = _job(q, job_id)
    if j.state != "done":
        q.update(j.id, state="cancelled", held=0)


def remove(q: JobQueue, job_id: int, purge: bool = False):
    """Drops the job from the list; purge also deletes its cache unless another job shares it"""
    j = _job(q, job_id)
    q.delete(j.id)
    if purge and j.cache_key and not any(o.cache_key == j.cache_key for o in q.all()):
        shutil.rmtree(paths.jobs_dir() / j.cache_key, ignore_errors=True)


def _size(d: Path) -> int:
    total = 0
    for f in d.rglob("*"):
        try:
            if f.is_file() and not f.is_symlink():
                total += f.stat().st_size
        except OSError:
            pass
    return total


def _last_used(d: Path) -> float:
    """The newest of the entry's files' access or change times"""
    newest = 0.0
    for f in [d, *d.iterdir()]:
        try:
            st = f.stat()
            newest = max(newest, st.st_atime, st.st_mtime)
        except OSError:
            pass
    return newest


def cache_info(q: JobQueue) -> dict:
    by_key: dict[str, list[Job]] = {}
    for j in q.all():
        if j.cache_key:
            by_key.setdefault(j.cache_key, []).append(j)
    entries = []
    root = paths.jobs_dir()
    if root.is_dir():
        for d in root.iterdir():
            if not d.is_dir():
                continue
            jobs = by_key.get(d.name, [])
            entries.append(
                {
                    "key": d.name,
                    "bytes": _size(d),
                    "last_used": round(_last_used(d)),
                    "jobs": [j.id for j in jobs],
                    "busy": any(j.state in ("queued", "running", "paused") for j in jobs),
                }
            )
    entries.sort(key=lambda e: e["last_used"], reverse=True)
    return {"path": str(root), "bytes": sum(e["bytes"] for e in entries), "entries": entries}


def cache_prune(q: JobQueue, max_bytes: int) -> dict:
    """Deletes the least recently used entries no unfinished job needs until the cache fits max_bytes; their done
    jobs become cancelled so the list says why the file is gone"""
    info = cache_info(q)
    total, freed, removed = info["bytes"], 0, []
    for e in sorted(info["entries"], key=lambda e: e["last_used"]):
        if total - freed <= max_bytes:
            break
        if e["busy"]:
            continue
        shutil.rmtree(Path(info["path"]) / e["key"], ignore_errors=True)
        freed += e["bytes"]
        removed.append(e["key"])
        for jid in e["jobs"]:
            q.update(jid, state="cancelled", final_path=None, message="缓存已清理, 可重新精修")
    return {"freed": freed, "removed": removed, "bytes": total - freed}


def models_info() -> list[dict]:
    out = []
    for name, m in models.manifest().items():
        d = models.model_dir(name)
        size = sum(f["size"] for f in m["files"])
        on_disk = _size(d) if d.is_dir() else 0
        out.append(
            {
                "name": name,
                "about": m.get("about", ""),
                "size": size,
                "bytes": on_disk,
                "installed": models.installed(name),
                "path": str(d),
                "files": len(m["files"]),
            }
        )
    return out


def verify(name: str, progress=lambda file, done, total: None) -> list[dict]:
    """sha256 of every installed file against the manifest; a file that does not match is reported, not deleted"""
    m = models.manifest().get(name)
    if m is None:
        raise ControlError(f"unknown model {name}")
    d = models.model_dir(name)
    out = []
    for f in m["files"]:
        p = d / f["path"]
        if not p.is_file():
            out.append({"path": f["path"], "ok": False, "reason": "missing"})
            continue
        h, done = hashlib.sha256(), 0
        with p.open("rb") as fh:
            for b in iter(lambda: fh.read(8 << 20), b""):
                h.update(b)
                done += len(b)
                progress(f["path"], done, f["size"])
        ok = h.hexdigest() == f["sha256"]
        out.append({"path": f["path"], "ok": ok, "reason": None if ok else "sha256 mismatch"})
    return out


def uninstall(name: str):
    if name not in models.manifest():
        raise ControlError(f"unknown model {name}")
    shutil.rmtree(models.model_dir(name), ignore_errors=True)


def progress_printer(kind: str):
    """One JSON line per progress step, at most every 0.2 s, for the player to read as it comes"""
    last = [0.0]

    def out(file, done, total):
        now = time.monotonic()
        if done < total and now - last[0] < 0.2:
            return
        last[0] = now
        print(json.dumps({"event": kind, "file": file, "done": done, "total": total}), flush=True)

    return out
