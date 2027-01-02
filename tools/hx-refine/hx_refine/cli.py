"""hx-refine command line; --json output is what the player reads"""

import argparse
import json
import os
import sys
from pathlib import Path

from . import backends, control, media, models, paths, runner
from .jobqueue import SCHEDULES, JobQueue


def _params(pairs: list[str]) -> dict:
    out = {}
    for p in pairs or []:
        k, sep, v = p.partition("=")
        if not sep or not k:
            raise SystemExit(f"--param wants key=value, got {p!r}")
        out[k] = v
    return out


def _print(d, as_json: bool):
    if as_json:
        print(runner.dumps(d))
    else:
        for k, v in sorted(d.items()):
            print(f"{k}: {v}")


def cmd_enqueue(a, q):
    """One file prints its job; several files or a folder print the list of jobs"""
    try:
        files = control.expand(a.file)
    except control.ControlError as e:
        raise SystemExit(str(e)) from e
    b = backends.get(a.backend)
    base = _params(a.param)
    jobs = []
    for src in files:
        params = control.resolve_params(src, base)
        runner.runner_params(b, params)
        jobs.append(q.enqueue(str(src), media.fast_key(src), b.name, params, a.schedule).to_json())
    if len(a.file) == 1 and Path(a.file[0]).is_file():
        _print(jobs[0], a.json)
    elif a.json:
        print(runner.dumps(jobs))
    else:
        for j in jobs:
            print(f"{j['id']:>4} {j['state']:<9} {j['source']}")


def cmd_run(a, q):
    return runner.run(q, once=a.once, wait=a.wait, ignore_pause=a.ignore_pause, job_id=a.job)


def cmd_status(a, q):
    if a.file:
        _print(runner.status(q, a.file), a.json)
        return
    jobs = [j.to_json() for j in q.all()]
    if a.json:
        print(runner.dumps(jobs))
        return
    for j in jobs:
        print(
            f"{j['id']:>4} {j['state']:<9} {j['progress'] * 100:5.1f}% {j['backend']:<10} {j['source']}"
            + (f"  ({j['message']})" if j["message"] else "")
        )


def _one_or_all(a) -> int | None:
    if a.all == (a.id is not None):
        raise SystemExit("give a job id or --all")
    return a.id


def cmd_cancel(a, q):
    control.cancel(q, a.id)


def cmd_pause(a, q):
    control.pause(q, _one_or_all(a))


def cmd_resume(a, q):
    control.resume(q, _one_or_all(a))


def cmd_retry(a, q):
    control.retry(q, a.id)


def cmd_remove(a, q):
    control.remove(q, a.id, purge=a.purge)


def cmd_cache(a, q):
    if a.action == "prune":
        _print(control.cache_prune(q, a.max_bytes), a.json)
        return
    info = control.cache_info(q)
    if a.json:
        print(runner.dumps(info))
    else:
        print(f"{info['bytes'] / 2**30:.2f} GiB in {len(info['entries'])} entries under {info['path']}")


def cmd_verify(a, q):
    res = control.verify(a.model, control.progress_printer("verify") if a.json else lambda *_: None)
    if a.json:
        print(json.dumps({"event": "result", "model": a.model, "files": res}))
    else:
        for r in res:
            print(f"{r['path']}: {'ok' if r['ok'] else r['reason']}")
    return 0 if all(r["ok"] for r in res) else 1


def cmd_uninstall(a, q):
    control.uninstall(a.model)


def cmd_backends(a, q):
    if a.json:
        print(runner.dumps([b.describe() for b in backends.registry().values()]))
        return
    for name, b in backends.registry().items():
        try:
            b.check({})
            ready = "ready"
        except backends.BackendError as e:
            ready = str(e)
        print(f"{name:<10} gpu={'yes' if b.uses_gpu else 'no ':<3} {b.about}\n{'':<10} {ready}")


def cmd_models(a, q):
    if a.json:
        print(runner.dumps(control.models_info()))
        return
    for name, m in models.manifest().items():
        state = "installed" if models.installed(name) else "not installed"
        print(f"{name:<20} {state:<14} {m['about']}")


def cmd_install(a, q):
    if a.json:
        log, prog = (lambda _s: None), control.progress_printer("download")
    else:
        log, prog = print, None
    try:
        d = models.install(a.model, log=log, progress=prog)
    except models.ModelError as e:
        raise SystemExit(str(e)) from e
    print(json.dumps({"event": "result", "model": a.model, "path": str(d)}) if a.json else f"installed in {d}")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(prog="hx-refine", description="HX-MiteMite offline refine tier")
    sub = ap.add_subparsers(dest="cmd", required=True)
    e = sub.add_parser("enqueue", help="queue a video")
    e.add_argument("file", nargs="+", help="videos or folders (the videos under them)")
    e.add_argument("--schedule", choices=SCHEDULES, default="ac", help="now: on battery too; idle: a quiet machine")
    e.add_argument("--backend", default=os.environ.get("HX_REFINE_BACKEND", "reference"))
    e.add_argument("--param", action="append", metavar="KEY=VALUE")
    e.add_argument("--json", action="store_true")
    e.set_defaults(fn=cmd_enqueue)
    r = sub.add_parser("run", help="work the queue")
    r.add_argument("--once", action="store_true", help="stop after one job")
    r.add_argument("--wait", action="store_true", help="on pause, wait for the reason to clear instead of exiting")
    r.add_argument("--ignore-pause", action="store_true")
    r.add_argument("--job", type=int)
    r.set_defaults(fn=cmd_run)
    s = sub.add_parser("status", help="one file's job, or every job")
    s.add_argument("file", nargs="?")
    s.add_argument("--json", action="store_true")
    s.set_defaults(fn=cmd_status)
    for name, fn, help_ in (("cancel", cmd_cancel, None), ("retry", cmd_retry, "requeue a failed or cancelled job")):
        c = sub.add_parser(name, help=help_)
        c.add_argument("id", type=int)
        c.set_defaults(fn=fn)
    for name, fn, help_ in (
        ("pause", cmd_pause, "hold a job (a running one stops after its segment)"),
        ("resume", cmd_resume, "release a held job"),
    ):
        c = sub.add_parser(name, help=help_)
        c.add_argument("id", type=int, nargs="?")
        c.add_argument("--all", action="store_true")
        c.set_defaults(fn=fn)
    c = sub.add_parser("remove", help="drop a job from the list")
    c.add_argument("id", type=int)
    c.add_argument("--purge", action="store_true", help="also delete its cached output")
    c.set_defaults(fn=cmd_remove)
    c = sub.add_parser("cache", help="cache use, or prune the least recently used entries")
    c.add_argument("action", nargs="?", choices=("info", "prune"), default="info")
    c.add_argument("--max-bytes", type=int, default=0)
    c.add_argument("--json", action="store_true")
    c.set_defaults(fn=cmd_cache)
    for name, fn in (("backends", cmd_backends), ("models", cmd_models)):
        c = sub.add_parser(name)
        c.add_argument("--json", action="store_true")
        c.set_defaults(fn=fn)
    i = sub.add_parser("install", help="download a model and check its sha256")
    i.add_argument("model")
    i.add_argument("--json", action="store_true", help="progress as JSON lines")
    i.set_defaults(fn=cmd_install)
    for name, fn, help_ in (
        ("verify", cmd_verify, "check an installed model's sha256"),
        ("uninstall", cmd_uninstall, "delete a model's files"),
    ):
        c = sub.add_parser(name, help=help_)
        c.add_argument("model")
        c.add_argument("--json", action="store_true")
        c.set_defaults(fn=fn)
    a = ap.parse_args(argv)
    q = JobQueue(paths.queue_db())
    try:
        return a.fn(a, q) or 0
    except (backends.BackendError, media.MediaError, control.ControlError, models.ModelError) as err:
        print(f"hx-refine: {err}", file=sys.stderr)
        return 1
    finally:
        q.close()


if __name__ == "__main__":
    sys.exit(main())
