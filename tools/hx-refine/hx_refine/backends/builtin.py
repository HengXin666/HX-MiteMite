"""The built-in backends: reference runs anywhere; vsr needs an NVIDIA RTX GPU and the GPU venv; id46 and seedvr2
wait for their setups"""

import sys
from pathlib import Path

from .. import paths
from . import Backend

_PY = sys.executable
_HERE = Path(__file__).parent


def gpu_python() -> str:
    """The GPU venv's python (torch, nvidia-vfx, tensorrt); set gpu_python in backends.json to use another"""
    return str(paths.data_dir() / "gpu-venv" / "bin" / "python")


BUILTIN = [
    Backend(
        name="reference",
        about="ffmpeg lanczos scale to the target height; CPU only, proves the pipeline end to end",
        argv=[
            "ffmpeg",
            "-hide_banner",
            "-nostdin",
            "-v",
            "error",
            "-y",
            "-i",
            "{in}",
            "-vf",
            "scale=-2:{height}:flags=lanczos",
            "-c:v",
            "ffv1",
            "-level",
            "3",
            "{out}",
        ],
        defaults={"height": "1080"},
        targets=("720", "1080", "1440"),
    ),
    Backend(
        name="vsr",
        about="NVIDIA RTX Video Super Resolution (nvidia-vfx), GPU streaming; optional 1x denoise / deblur first",
        argv=[
            "{gpu_python}",
            str(_HERE / "vsr.py"),
            "{in}",
            "{out}",
            "--height",
            "{height}",
            "--quality",
            "{quality}",
            "--clean",
            "{clean}",
        ],
        uses_gpu=True,
        defaults={"height": "1440", "quality": "high", "clean": "none", "gpu_python": gpu_python()},
        key_params=("height", "quality", "clean"),
        targets=("1080", "1440"),
        est_fps="see README (4080 Laptop)",
        env="gpu",
    ),
    Backend(
        name="span",
        about="2xLiveActionV1_SPAN on TensorRT fp16 (always 2x, then resized to the target), GPU streaming",
        argv=[
            "{gpu_python}",
            str(_HERE / "span.py"),
            "{in}",
            "{out}",
            "--height",
            "{height}",
            "--onnx",
            "{span_onnx}",
            "--engine-dir",
            "{engine_dir}",
        ],
        uses_gpu=True,
        # span_onnx: 2xLiveActionV1_SPAN exported to fp16 ONNX (input "input", output "output", dynamic H/W)
        defaults={"height": "1440", "gpu_python": gpu_python(), "engine_dir": str(paths.cache_dir() / "trt")},
        key_params=("height", "span_onnx"),
        targets=("1440",),
        est_fps="see README (4080 Laptop)",
        env="gpu",
    ),
    Backend(
        name="id46",
        about="ID4.6 Restore LoRA on Ideogram 4.6 dev through a headless ComfyUI (127.0.0.1), frame by frame",
        argv=[
            _PY,
            "-m",
            "hx_refine.backends.comfy",
            "run",
            "{in}",
            "{out}",
            "--api",
            "{api}",
            "--workflow",
            "{workflow}",
            "--comfyui",
            "{comfyui}",
            "--comfy_python",
            "{comfy_python}",
        ],
        close_argv=[_PY, "-m", "hx_refine.backends.comfy", "stop"],
        uses_gpu=True,
        model="id46-restore-lora",
        # comfyui: the ComfyUI checkout; comfy_python: its venv's python; workflow: API-format graph from s17
        defaults={"api": "http://127.0.0.1:8717", "height": "1080"},
        key_params=("height", "workflow"),
        targets=("1080", "1440"),
        est_fps="0.05 (about 20 s a frame at 1440p)",
    ),
    Backend(
        name="seedvr2",
        about="SeedVR2-3B fp8 through numz inference_cli.py, video native (4n+1 batches)",
        argv=[
            "{seedvr2_python}",
            "{inference_cli}",
            "{in}",
            "--output",
            "{out}",
            "--model_dir",
            "{model_dir}",
            "--dit_model",
            "seedvr2_ema_3b_fp8_e4m3fn.safetensors",
            "--resolution",
            "{height}",
            "--batch_size",
            "{batch_size}",
            "--temporal_overlap",
            "{temporal_overlap}",
            "--color_correction",
            "lab",
            "--vae_encode_tiled",
            "--vae_decode_tiled",
            "--video_backend",
            "ffmpeg",
            "--10bit",
        ],
        uses_gpu=True,
        model="seedvr2-3b",
        # seedvr2_python and inference_cli point at the numz checkout's venv; batch 21 fits 12 GB per s11
        defaults={"height": "1080", "batch_size": "21", "temporal_overlap": "3", "context": "4"},
        key_params=("height", "batch_size", "temporal_overlap"),
        targets=("1080", "1440"),
        out_ext=".mp4",
    ),
]
