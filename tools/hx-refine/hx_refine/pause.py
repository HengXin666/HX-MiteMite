"""When to stop: the player is playing, the machine is on battery, or the GPU is hot (GPU backends only)"""

import os
import shutil
import subprocess
import time
from pathlib import Path

from . import paths

HEARTBEAT = "player-playing"
HEARTBEAT_FRESH_S = 15
GPU_HOT_C = 85


def heartbeat_path() -> Path:
    return paths.runtime_dir() / HEARTBEAT


def player_playing(now: float | None = None) -> bool:
    """The player touches the heartbeat file every few seconds while it plays"""
    try:
        age = (now or time.time()) - heartbeat_path().stat().st_mtime
    except OSError:
        return False
    return age < HEARTBEAT_FRESH_S


def on_battery(root: Path = Path("/sys/class/power_supply")) -> bool:
    """A battery is present and no mains adapter is online; no battery at all means a desktop"""
    try:
        supplies = list(root.iterdir())
    except OSError:
        return False
    mains, battery = [], False
    for s in supplies:
        try:
            kind = (s / "type").read_text().strip()
        except OSError:
            continue
        if kind == "Battery":
            battery = True
        elif kind in ("Mains", "USB"):
            try:
                mains.append((s / "online").read_text().strip() == "1")
            except OSError:
                pass
    return battery and bool(mains) and not any(mains)


def gpu_hot(smi: str = "nvidia-smi") -> bool:
    if not shutil.which(smi):
        return False
    r = None
    for query in ("temperature.gpu,clocks_event_reasons.hw_thermal_slowdown", "temperature.gpu"):
        try:
            r = subprocess.run(
                [smi, f"--query-gpu={query}", "--format=csv,noheader,nounits"],
                capture_output=True,
                text=True,
                timeout=10,
                check=False,
            )
        except (OSError, subprocess.TimeoutExpired):
            return False
        if r.returncode == 0:
            break
    if r is None or r.returncode != 0:
        return False
    for line in r.stdout.splitlines():
        parts = [p.strip() for p in line.split(",")]
        try:
            if int(parts[0]) >= GPU_HOT_C:
                return True
        except (ValueError, IndexError):
            pass
        if len(parts) > 1 and parts[1].lower() == "active":
            return True
    return False


IDLE_LOAD = 0.5  # idle: the 1-minute load average per CPU stays under this


def machine_busy(load: float | None = None, cpus: int | None = None) -> bool:
    try:
        load = os.getloadavg()[0] if load is None else load
    except OSError:
        return False
    return load / max(1, cpus or os.cpu_count() or 1) >= IDLE_LOAD


def reason(uses_gpu: bool, schedule: str = "ac") -> str | None:
    """Why the runner should stop now, or None. schedule: now (runs on battery too), ac, idle (also a quiet machine)"""
    if player_playing():
        return "player-playing"
    if schedule != "now" and on_battery():
        return "on-battery"
    if uses_gpu and gpu_hot():
        return "gpu-hot"
    if schedule == "idle" and machine_busy():
        return "machine-busy"
    return None
