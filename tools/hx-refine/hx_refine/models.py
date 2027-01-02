"""Model manifest (URL + sha256 per file) and install with verification; no weights ship with the repo or AppImage"""

import hashlib
import json
import os
import urllib.request
from pathlib import Path

from . import paths


class ModelError(RuntimeError):
    pass


def manifest() -> dict:
    here = Path(__file__).parent
    for p in (here / "models.json", here.parent / "models.json"):
        if p.is_file():
            return json.loads(p.read_text())
    raise ModelError("models.json not found")


def model_dir(name: str) -> Path:
    return paths.models_dir() / name


def identity(name: str) -> str:
    """What the cache key uses for a model: the declared sha256 of each of its files"""
    m = manifest().get(name)
    if m is None:
        raise ModelError(f"unknown model {name}")
    return hashlib.sha256("".join(f["sha256"] for f in m["files"]).encode()).hexdigest()


def installed(name: str) -> bool:
    """Every file present with the declared size (the sha256 was checked when it was installed)"""
    m = manifest().get(name)
    if m is None:
        return False
    d = model_dir(name)
    return all((d / f["path"]).is_file() and (d / f["path"]).stat().st_size == f["size"] for f in m["files"])


def _url(url: str) -> str:
    mirror = os.environ.get("HF_ENDPOINT")
    return url.replace("https://huggingface.co", mirror.rstrip("/"), 1) if mirror else url


def install(name: str, log=print, progress=None) -> Path:
    """progress(file, done, total) after every MiB, when given"""
    m = manifest().get(name)
    if m is None:
        raise ModelError(f"unknown model {name}; known: {', '.join(manifest())}")
    d = paths.ensure(model_dir(name))
    for f in m["files"]:
        dest = d / f["path"]
        if dest.is_file() and dest.stat().st_size == f["size"]:
            log(f"{f['path']}: present")
            continue
        part = dest.with_name(dest.name + ".part")
        h = hashlib.sha256()
        log(f"{f['path']}: downloading {f['size'] / 2**20:.0f} MiB")
        try:
            with urllib.request.urlopen(_url(f["url"]), timeout=60) as r, part.open("wb") as out:
                got = 0
                for b in iter(lambda: r.read(1 << 20), b""):
                    h.update(b)
                    out.write(b)
                    got += len(b)
                    if progress:
                        progress(f["path"], got, f["size"])
        except OSError as e:
            part.unlink(missing_ok=True)
            raise ModelError(f"{f['path']}: download failed: {e}") from e
        if h.hexdigest() != f["sha256"]:
            part.unlink(missing_ok=True)
            raise ModelError(f"{f['path']}: sha256 {h.hexdigest()} does not match {f['sha256']}; deleted")
        os.replace(part, dest)
        log(f"{f['path']}: ok")
    return d
