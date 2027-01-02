"""Shared GPU streaming loop for the vsr and span workers: ffmpeg decodes to rgb24 on a pipe, each frame goes to the
GPU as (3,H,W) float in [0,1], the worker's function maps it to the output size, then RGB -> 10-bit BT.709 YUV on the
GPU and out to an ffmpeg encoder on a second pipe; nothing touches the disk between the two. Runs in the GPU venv"""

import json
import subprocess
import threading
from queue import Queue

# intermediate segment the runner re-encodes; lossless on NVENC, so the one real encode is the runner's
OUT_ENC = ["-c:v", "hevc_nvenc", "-preset", "p4", "-tune", "lossless", "-pix_fmt", "p010le"]


def out_size(w: int, h: int, height: int, width: int | None) -> tuple[int, int]:
    """Target size keeping the aspect, even numbers; width wins when given"""
    if width:
        return width, height
    ow = round(w * height / h / 2) * 2
    return ow, height


def probe(path: str) -> tuple[int, int, str]:
    r = subprocess.run(
        [
            "ffprobe",
            "-v",
            "error",
            "-select_streams",
            "v:0",
            "-show_entries",
            "stream=width,height,r_frame_rate",
            "-of",
            "json",
            path,
        ],
        capture_output=True,
        text=True,
        check=True,
    )
    s = json.loads(r.stdout)["streams"][0]
    return int(s["width"]), int(s["height"]), s["r_frame_rate"]


def rgb_to_yuv420p10(rgb, torch):
    """(3,H,W) float [0,1] -> planar 10-bit limited BT.709 Y, U, V as little-endian uint16 bytes"""
    r, g, b = rgb[0], rgb[1], rgb[2]
    y = 0.2126 * r + 0.7152 * g + 0.0722 * b
    cb = (b - y) / 1.8556
    cr = (r - y) / 1.5748
    yq = (y * 876 + 64).round().clamp(64, 940)
    c = torch.stack((cb, cr))[None]
    c = torch.nn.functional.avg_pool2d(c, 2)[0]
    cq = (c * 896 + 512).round().clamp(64, 960)
    return torch.cat((yq.flatten(), cq.flatten())).to(torch.int16)


def pipeline(src: str, dst: str, height: int, width: int, make):
    """make(w, h, ow, oh) returns fn(x) -> (3,oh,ow) float on the GPU; returns the frame count"""
    import torch

    w, h, rate = probe(src)
    ow, oh = out_size(w, h, height, width)
    fn = make(w, h, ow, oh)
    dec = subprocess.Popen(
        ["ffmpeg", "-v", "error", "-nostdin", "-i", src, "-f", "rawvideo", "-pix_fmt", "rgb24", "-"],
        stdout=subprocess.PIPE,
    )
    enc = subprocess.Popen(
        ["ffmpeg", "-v", "error", "-nostdin", "-y", "-f", "rawvideo", "-pix_fmt", "yuv420p10le"]
        + ["-s", f"{ow}x{oh}", "-framerate", rate, "-i", "-"]
        + ["-color_primaries", "bt709", "-color_trc", "bt709", "-colorspace", "bt709", "-color_range", "tv"]
        + OUT_ENC
        + [dst],
        stdin=subprocess.PIPE,
    )
    frame_bytes = w * h * 3
    frames_in: Queue = Queue(8)
    out_q: Queue = Queue(4)

    def reader():
        while True:
            b = dec.stdout.read(frame_bytes)
            if len(b) < frame_bytes:
                frames_in.put(None)
                return
            frames_in.put(torch.frombuffer(bytearray(b), dtype=torch.uint8).pin_memory())

    def writer():
        while True:
            t = out_q.get()
            if t is None:
                return
            enc.stdin.write(t.numpy().tobytes())

    threads = [threading.Thread(target=reader, daemon=True), threading.Thread(target=writer, daemon=True)]
    for t in threads:
        t.start()
    n = 0
    with torch.no_grad():
        while True:
            host = frames_in.get()
            if host is None:
                break
            x = host.cuda(non_blocking=True).view(h, w, 3).permute(2, 0, 1).float().div_(255).contiguous()
            y = fn(x).clamp(0, 1)
            if y.shape[1:] != (oh, ow):
                y = torch.nn.functional.interpolate(y[None], (oh, ow), mode="bicubic", antialias=True)[0].clamp(0, 1)
            out_q.put(rgb_to_yuv420p10(y, torch).cpu())
            n += 1
    out_q.put(None)
    threads[1].join()
    enc.stdin.close()
    dec.wait()
    rc = enc.wait()
    if dec.returncode or rc or n == 0:
        raise SystemExit(f"decode {dec.returncode} encode {rc} frames {n}")
    return n, (w, h), (ow, oh)
