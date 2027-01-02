"""Pluggable backends. A backend is a command that reads one segment and writes one segment:

    argv with {in} {out} and parameter placeholders, run once per segment, exit 0 on success

Placeholders are filled from the job's params, then the user's config ($XDG_CONFIG_HOME/hx-refine/backends.json,
one object per backend name), then the backend's defaults; {model_dir} is where its model is installed. A backend may
name a close command that releases what it holds (a server, VRAM) when the runner pauses or finishes. The user's
config may also define whole new backends with "argv" (and "uses_gpu", "model", "close", "defaults")."""

import hashlib
import json
import string
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path

from .. import models, paths


class BackendError(RuntimeError):
    pass


class BackendUnavailable(BackendError):
    """Not installed or not configured; the job fails with this message and playback is untouched"""


@dataclass
class Backend:
    name: str
    argv: list[str]
    uses_gpu: bool = False
    model: str | None = None
    defaults: dict = field(default_factory=dict)
    close_argv: list[str] | None = None
    # params that change the output and so belong in the cache key; others (paths, ports) do not
    key_params: tuple[str, ...] = ("height",)
    about: str = ""
    out_ext: str = ".mkv"
    # what the player's toolbox shows: tier picks the preset (fast | quality | still; "" none), the highest priority
    # ready backend of a tier is its default, supports names the targets it takes (height, fps)
    tier: str = ""
    label: str = ""
    priority: int = 50
    supports: tuple[str, ...] = ("height",)

    def describe(self) -> dict:
        """The toolbox's view (hx-refine backends --json): ready is False with the reason when it cannot run now"""
        try:
            self.check({})
            ready, reason = True, None
        except BackendError as e:
            ready, reason = False, str(e)
        return {
            "name": self.name,
            "label": self.label or self.name,
            "about": self.about,
            "tier": self.tier,
            "priority": self.priority,
            "supports": list(self.supports),
            "uses_gpu": self.uses_gpu,
            "model": self.model,
            "ready": ready,
            "reason": reason,
        }

    def settings(self, params: dict) -> dict:
        s = {
            "python": sys.executable,
            **self.defaults,
            **user_config().get(self.name, {}).get("settings", {}),
            **params,
        }
        if self.model:
            s["model_dir"] = str(models.model_dir(self.model))
        return s

    def _fill(self, argv: list[str], values: dict) -> list[str]:
        out = []
        for a in argv:
            names = {f for _, f, _, _ in string.Formatter().parse(a) if f}
            missing = sorted(n for n in names if values.get(n) in (None, ""))
            if missing:
                raise BackendUnavailable(f"{self.name}: set {', '.join(missing)} in {config_path()} or as --param")
            out.append(a.format(**{k: values[k] for k in names}))
        return out

    def check(self, params: dict):
        """Raises BackendUnavailable when the model is missing or a setting is unset"""
        if self.model and not models.installed(self.model):
            raise BackendUnavailable(
                f"{self.name}: model {self.model} not installed; run hx-refine install {self.model}"
            )
        self._fill(self.argv, {**self.settings(params), "in": "x", "out": "x"})

    def identity(self, params: dict) -> str:
        """The model part of the cache key"""
        s = self.settings(params)
        h = hashlib.sha256()
        h.update(self.name.encode())
        h.update(json.dumps(self.argv).encode())
        if self.model:
            h.update(models.identity(self.model).encode())
        for k in self.key_params:
            v = s.get(k)
            # a file setting (a workflow graph) counts by its content, not its path
            if isinstance(v, str) and v and Path(v).is_file():
                v = "sha256:" + hashlib.sha256(Path(v).read_bytes()).hexdigest()
            h.update(json.dumps([k, v], default=str).encode())
        return h.hexdigest()

    def run(self, src: Path, dst: Path, params: dict, log):
        argv = self._fill(self.argv, {**self.settings(params), "in": str(src), "out": str(dst)})
        log("backend: " + " ".join(argv))
        r = subprocess.run(argv, capture_output=True, text=True, check=False)
        if r.returncode != 0 or not dst.is_file():
            tail = (r.stderr or r.stdout or "").strip().splitlines()[-5:]
            raise BackendError(f"{self.name} exited {r.returncode}: " + " | ".join(tail))

    def close(self, params: dict):
        if not self.close_argv:
            return
        try:
            argv = self._fill(self.close_argv, self.settings(params))
            subprocess.run(argv, capture_output=True, timeout=60, check=False)
        except (BackendError, OSError, subprocess.TimeoutExpired):
            pass


def config_path() -> Path:
    return paths.config_dir() / "backends.json"


def user_config() -> dict:
    try:
        return json.loads(config_path().read_text())
    except (OSError, ValueError):
        return {}


def _builtin() -> dict[str, Backend]:
    from .builtin import BUILTIN

    return {b.name: b for b in BUILTIN}


def registry() -> dict[str, Backend]:
    reg = _builtin()
    for name, c in user_config().items():
        if "argv" in c:
            reg[name] = Backend(
                name,
                list(c["argv"]),
                bool(c.get("uses_gpu")),
                c.get("model"),
                dict(c.get("defaults", {})),
                c.get("close"),
                tuple(c.get("key_params", ("height",))),
                c.get("about", "user backend"),
                c.get("out_ext", ".mkv"),
                c.get("tier", ""),
                c.get("label", ""),
                int(c.get("priority", 50)),
                tuple(c.get("supports", ("height",))),
            )
    return reg


def get(name: str) -> Backend:
    b = registry().get(name)
    if b is None:
        raise BackendUnavailable(f"unknown backend {name}; known: {', '.join(registry())}")
    return b
