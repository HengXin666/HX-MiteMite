"""vsr backend worker: NVIDIA RTX Video Super Resolution (nvidia-vfx) on one segment, streaming (see gpustream.py)

    python vsr.py IN OUT --height 1440 [--quality high] [--clean deblur-low] [--width W]

An optional 1x clean pass (denoise / deblur) runs before the upscale; both effects are made once and reused"""

import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import gpustream
from gpustream import out_size, rgb_to_yuv420p10  # noqa: F401

LEVELS = {"low": 0, "medium": 1, "high": 2, "ultra": 3}
# nvidia-vfx QualityLevel numbers: base + level
BASES = {"": 1, "standard": 1, "denoise": 8, "deblur": 12, "highbitrate": 16}
STREAMING = {"streaming-medium": 21, "streaming-ultra": 23}


def quality_id(name: str) -> int:
    """'high' -> 3, 'deblur-low' -> 12, 'streaming-ultra' -> 23"""
    name = name.lower()
    if name in STREAMING:
        return STREAMING[name]
    kind, _, level = name.rpartition("-")
    if kind not in BASES or level not in LEVELS:
        raise SystemExit(f"unknown VSR quality {name!r}")
    return BASES[kind] + LEVELS[level]


def run(a):
    import torch
    from nvvfx import VideoSuperRes

    effects = []

    def make(w, h, ow, oh):
        clean = None
        if a.clean:
            clean = VideoSuperRes(quality=quality_id(a.clean), device=0)
            clean.output_width, clean.output_height = w, h
            clean.load()
            effects.append(clean)
        # VSR upscales 1x..4x; below 1x (a 1440p source to 1080p) the loop's resize does it
        up_w, up_h = (ow, oh) if oh >= h else (w, h)
        up = VideoSuperRes(quality=quality_id(a.quality), device=0)
        up.output_width, up.output_height = up_w, up_h
        up.load()
        effects.append(up)

        def fn(x):
            if clean is not None:
                x = torch.from_dlpack(clean.run(x).image).clone()
            return torch.from_dlpack(up.run(x).image)

        return fn

    try:
        n, src, dst = gpustream.pipeline(a.src, a.dst, a.height, a.width, make)
    finally:
        for e in effects:
            e.close()
    print(f"vsr: {n} frames {src} -> {dst}", file=sys.stderr)


def main(argv=None):
    ap = argparse.ArgumentParser(prog="hx_refine.backends.vsr")
    ap.add_argument("src")
    ap.add_argument("dst")
    ap.add_argument("--height", type=int, required=True)
    ap.add_argument("--width", type=int, default=0)
    ap.add_argument("--quality", default="high", help="low..ultra, highbitrate-*, streaming-medium|ultra")
    ap.add_argument("--clean", default="", help="1x pass first: denoise-* or deblur-* (low..ultra); empty = none")
    a = ap.parse_args(argv)
    if a.clean in ("none", "off"):
        a.clean = ""
    if a.clean and not a.clean.startswith(("denoise-", "deblur-")):
        raise SystemExit("--clean takes denoise-<level> or deblur-<level>")
    run(a)


if __name__ == "__main__":
    sys.exit(main())
