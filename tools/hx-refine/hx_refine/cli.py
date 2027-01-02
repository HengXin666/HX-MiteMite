"""hx-refine command line; --json output is what the player reads"""

import argparse
import os
import sys
from pathlib import Path

from . import backends, envs, media, models, paths, runner
from .jobqueue import JobQueue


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
    src = Path(a.file).resolve()
    if not src.is_file():
        raise SystemExit(f"no such file: {src}")
    b = backends.get(a.backend)
    params = _params(a.param)
    runner.runner_params(b, params)
    job = q.enqueue(str(src), media.fast_key(src), b.name, params)
    _print(job.to_json(), a.json)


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


def cmd_cancel(a, q):
    job = q.get(a.id)
    if job is None:
        raise SystemExit(f"no job {a.id}")
    q.update(a.id, state="cancelled")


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
    for name, m in models.manifest().items():
        state = "installed" if models.installed(name) else "not installed"
        print(f"{name:<20} {state:<14} {m['about']}")


def cmd_install(a, q):
    """A backend name installs its env (and model); a model name installs just that model"""
    b = backends.registry().get(a.model)
    if b is not None:
        try:
            if b.env:
                print(f"env in {envs.install(b.env)}")
            if b.model:
                print(f"model in {models.install(b.model)}")
        except (envs.EnvError, models.ModelError) as e:
            raise SystemExit(str(e)) from e
        return
    try:
        d = models.install(a.model)
    except models.ModelError as e:
        raise SystemExit(str(e)) from e
    print(f"installed in {d}")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(prog="hx-refine", description="HX-MiteMite offline refine tier")
    sub = ap.add_subparsers(dest="cmd", required=True)
    e = sub.add_parser("enqueue", help="queue a video")
    e.add_argument("file")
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
    c = sub.add_parser("cancel")
    c.add_argument("id", type=int)
    c.set_defaults(fn=cmd_cancel)
    bk = sub.add_parser("backends", help="what can run here; --json for the toolbox page")
    bk.add_argument("--json", action="store_true")
    bk.set_defaults(fn=cmd_backends)
    sub.add_parser("models").set_defaults(fn=cmd_models)
    i = sub.add_parser("install", help="set up a backend (its env and model) or download one model, sha256 checked")
    i.add_argument("model")
    i.set_defaults(fn=cmd_install)
    a = ap.parse_args(argv)
    q = JobQueue(paths.queue_db())
    try:
        return a.fn(a, q) or 0
    except (backends.BackendError, media.MediaError) as err:
        print(f"hx-refine: {err}", file=sys.stderr)
        return 1
    finally:
        q.close()


if __name__ == "__main__":
    sys.exit(main())
