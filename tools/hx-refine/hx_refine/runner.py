"""Runs queued jobs segment by segment; a killed or paused run resumes at the first segment not yet verified"""

import fcntl
import hashlib
import json
import os
import shutil
import time
from dataclasses import dataclass
from pathlib import Path

from . import PIPELINE_VERSION, backends, media, paths, pause
from .jobqueue import Job, JobQueue, canonical
from .manifest import Manifest, seg_name

FINAL = "final.mkv"
EX_PAUSED = 75  # EX_TEMPFAIL: stopped on purpose, run again later

# pipeline params and their defaults; the backend's own settings are filled by the backend
RUNNER_DEFAULTS = {"segment_frames": 300, "context": 0, "encoder": "x264"}


def runner_params(backend: backends.Backend, params: dict) -> dict:
    s = backend.settings(params)
    out = {}
    for k, d in RUNNER_DEFAULTS.items():
        out[k] = type(d)(s.get(k, d))
    if out["segment_frames"] < 1 or out["context"] < 0 or out["encoder"] not in media.ENCODERS:
        raise backends.BackendError(f"bad params {out}")
    return out


def cache_key(stream_sha: str, backend: backends.Backend, params: dict) -> str:
    """Stream hash + model hash + params + pipeline version"""
    h = hashlib.sha256()
    for part in (
        stream_sha,
        backend.identity(params),
        canonical(runner_params(backend, params)),
        str(PIPELINE_VERSION),
    ):
        h.update(part.encode())
        h.update(b"\0")
    return h.hexdigest()[:32]


@dataclass
class Paused(Exception):
    reason: str


HELD = "held"  # the pause reason of a job the user paused (hx-refine pause)


class Stopped(Exception):
    """The job was cancelled or removed while it ran"""


def _gate(q: JobQueue, job_id: int):
    """Between segments: the user's pause, cancel or remove since the job started"""
    cur = q.get(job_id)
    if cur is None or cur.state == "cancelled":
        raise Stopped()
    if cur.held:
        raise Paused(HELD)


class Lock:
    """One runner at a time; the OS drops the lock when the process dies"""

    def __init__(self):
        self.path = paths.ensure(paths.runtime_dir()) / "runner.lock"
        self.f = None

    def acquire(self) -> bool:
        self.f = self.path.open("w")
        try:
            fcntl.flock(self.f, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            self.f.close()
            self.f = None
            return False
        self.f.write(str(os.getpid()))
        self.f.flush()
        return True

    def release(self):
        if self.f:
            self.f.close()
            self.f = None


def _log_to(job: Job):
    logf = paths.ensure(paths.state_dir()) / "runner.log"

    def log(msg: str):
        line = f"{time.strftime('%Y-%m-%d %H:%M:%S')} job {job.id}: {msg}"
        print(line, flush=True)
        with logf.open("a") as f:
            f.write(line + "\n")

    return log


def run_job(q: JobQueue, job: Job, check_pause=pause.reason) -> str:
    """Processes one job to done; raises Paused between segments. Returns the final path"""
    log = _log_to(job)
    src = Path(job.source)
    backend = backends.get(job.backend)
    backend.check(job.params)
    rp = runner_params(backend, job.params)
    info = media.probe(src)
    stream_sha = media.stream_hash(src)
    key = cache_key(stream_sha, backend, job.params)
    out_dir = paths.ensure(paths.jobs_dir() / key)
    seg_n = rp["segment_frames"]
    total = (info.frames + seg_n - 1) // seg_n
    q.update(job.id, state="running", cache_key=key, segments_total=total, message=None)
    header = {
        "pipeline": PIPELINE_VERSION,
        "stream_sha256": stream_sha,
        "backend": job.backend,
        "identity": backend.identity(job.params),
        "runner": rp,
        "video": info.to_json(),
    }
    man = Manifest.open(out_dir, header)
    man.save()

    final = out_dir / FINAL
    if man.final_ok():
        log("final already in cache")
        q.update(job.id, state="done", segments_done=total, final_path=str(final))
        return str(final)

    work = paths.ensure(out_dir / "work")
    segs, done, took = [], 0, []
    try:
        for i in range(total):
            start = i * seg_n
            count = min(seg_n, info.frames - start)
            seg = out_dir / seg_name(i)
            segs.append(seg)
            if man.verified(i):
                done += 1
                log(f"skip segment {i} (sha256 ok)")
                q.update(job.id, segments_done=done)
                continue
            _gate(q, job.id)
            why = check_pause(backend.uses_gpu)
            if why:
                raise Paused(why)
            pre = min(rp["context"], start)
            post = min(rp["context"], info.frames - start - count)
            t0 = time.time()
            s_in, s_out = work / f"in_{i:05d}.mkv", work / f"out_{i:05d}{backend.out_ext}"
            media.extract(src, start - pre, pre + count + post, info.fps, s_in)
            backend.run(s_in, s_out, job.params, log)
            tmp = work / seg.name
            media.encode_segment(s_out, tmp, info.fps, pre, count, rp["encoder"])
            got = media.count_frames(tmp)
            if got != count:
                raise media.MediaError(f"segment {i}: {got} frames, expected {count}")
            os.replace(tmp, seg)
            man.record(i, start, count, seg)
            for f in (s_in, s_out):
                f.unlink(missing_ok=True)
            done += 1
            took.append(time.time() - t0)
            q.update(job.id, segments_done=done, seg_seconds=sum(took) / len(took))
            log(f"segment {i} done: frames {start}-{start + count - 1} in {time.time() - t0:.1f}s")
    finally:
        backend.close(job.params)

    tmp = work / FINAL
    media.concat(segs, tmp)
    got = media.count_frames(tmp)
    if got != info.frames:
        raise media.MediaError(f"final has {got} frames, source {info.frames}")
    os.replace(tmp, final)
    man.set_final(final)
    shutil.rmtree(work, ignore_errors=True)
    q.update(job.id, state="done", final_path=str(final))
    log(f"done: {final}")
    return str(final)


def _uses_gpu(name: str) -> bool:
    try:
        return backends.get(name).uses_gpu
    except backends.BackendError:
        return False


def run(q: JobQueue, once=False, wait=False, ignore_pause=False, idle_poll_s=30, job_id: int | None = None) -> int:
    """Works the queue. Returns 0 when nothing is left, EX_PAUSED when it stopped for a pause reason"""
    lock = Lock()
    if not lock.acquire():
        print("another hx-refine runner is active")
        return 0
    def check_for(job: Job):
        if ignore_pause:
            return lambda _gpu: None
        if job.schedule == "ac":
            return pause.reason
        return lambda gpu: pause.reason(gpu, job.schedule)

    try:
        q.recover()
        while True:
            job = q.get(job_id) if job_id else q.next_runnable()
            if job is None or job.state not in ("queued", "paused"):
                return 0
            check = check_for(job)
            try:
                run_job(q, job, check)
            except Stopped:
                _log_to(job)("stopped: cancelled or removed")
                if job_id:
                    return 0
                continue
            except Paused as p:
                q.update(job.id, state="paused", message=p.reason)
                print(f"paused: {p.reason}", flush=True)
                if p.reason == HELD:
                    if job_id:
                        return 0
                    continue  # the next job that is not held
                if not wait:
                    return EX_PAUSED
                gpu = _uses_gpu(job.backend)
                while check(gpu) is not None:
                    time.sleep(idle_poll_s)
                continue
            except Exception as e:  # noqa: BLE001 - any failure stays on the job, never on the player
                q.update(job.id, state="failed", message=str(e)[:2000])
                _log_to(job)(f"failed: {e}")
            if once or job_id:
                return 0
    finally:
        lock.release()


def status(q: JobQueue, source: str) -> dict:
    """What the player polls: the newest job for a path, with the final file only when it is really there"""
    job = q.for_source(os.path.abspath(source))
    if job is None:
        return {"state": "none"}
    d = job.to_json()
    if job.state == "done" and not (job.final_path and Path(job.final_path).is_file()):
        d["state"], d["final_path"] = "failed", None
        d["message"] = "cached file is gone"
    return d


def dumps(d) -> str:
    return json.dumps(d, ensure_ascii=False, sort_keys=True)
