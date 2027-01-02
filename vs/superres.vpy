# RTX VSR for HX-MiteMite: mpv's vapoursynth filter runs this with video_in, container_fps and user_data, a JSON object
# from src/core/SuperRes.cpp: plugin (libvsnvvsr.so), width and height (the picture fitted to the screen) and quality.
# NVIDIA's VSR takes 8-bit 4:2:0 and mpv takes YUV back, so the picture goes through as yuv420p8. Any error is left to
# raise: mpv then disables the filter and the player falls back to the GLSL chain
import json

import vapoursynth as vs

core = vs.core
params = json.loads(user_data)  # noqa: F821 (set by mpv)
clip = video_in  # noqa: F821
fps = container_fps if container_fps and container_fps > 0 else 24000 / 1001  # noqa: F821

if not hasattr(core, "nvvsr"):
    core.std.LoadPlugin(params["plugin"])

if clip.format.id != vs.YUV420P8:
    clip = core.resize.Bicubic(clip, format=vs.YUV420P8, dither_type="error_diffusion")

core.nvvsr.Upscale(clip, width=int(params["width"]), height=int(params["height"]), quality=params["quality"],
                   format="yuv420p8", fps=fps).set_output()
