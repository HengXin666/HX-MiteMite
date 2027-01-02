"""Runtime envs a backend needs beyond hx-refine itself, installed with uv from pinned wheels (no source builds)

gpu: torch + nvidia-vfx (RTX VSR) + TensorRT, for vsr and span, in $XDG_DATA_HOME/hx-refine/gpu-venv. uv hardlinks
from its cache, so a machine that already has these wheels spends no extra disk"""

import shutil
import subprocess

from . import paths

PY = "3.12"
INDEXES = ["--extra-index-url", "https://pypi.nvidia.com"]
ENVS = {
    "gpu": [
        "torch==2.16.0",
        "numpy==2.6.0",
        "nvidia-vfx==0.2.1.0",
        "tensorrt-cu13-libs==11.5.0.63",
        "tensorrt-cu13-bindings==11.5.0.63",
    ],
}


class EnvError(RuntimeError):
    pass


def venv(name: str):
    return paths.data_dir() / f"{name}-venv"


def install(name: str, log=print):
    reqs = ENVS.get(name)
    if reqs is None:
        raise EnvError(f"unknown env {name}; known: {', '.join(ENVS)}")
    uv = shutil.which("uv")
    if not uv:
        raise EnvError("uv is needed: https://docs.astral.sh/uv/")
    d = venv(name)
    paths.ensure(d.parent)
    for cmd in (
        [uv, "venv", "--python", PY, str(d)],
        [uv, "pip", "install", "--python", str(d / "bin" / "python"), "--only-binary", ":all:", *INDEXES, *reqs],
    ):
        log(" ".join(cmd))
        if subprocess.run(cmd, check=False).returncode != 0:
            raise EnvError(f"{name}: {cmd[1]} failed")
    return d
