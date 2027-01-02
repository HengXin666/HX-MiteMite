"""span backend worker: 2xLiveActionV1_SPAN as a TensorRT fp16 engine on one segment, streaming (see gpustream.py)

    python span.py IN OUT --height 1440 --onnx 2xLiveActionV1_SPAN_fp16.onnx --engine-dir DIR [--width W]

SPAN always doubles; the loop resizes the 2x result to the target. Engines are static-shape, one per input size
(span_<W>x<H>.engine in DIR); a missing one is built from the ONNX once (about a minute on a 4080 Laptop)"""

import argparse
import os
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import gpustream


def engine_path(engine_dir: str, w: int, h: int) -> Path:
    return Path(engine_dir) / f"span_{w}x{h}.engine"


def build_engine(onnx: str, out: Path, w: int, h: int):
    import tensorrt as trt

    log = trt.Logger(trt.Logger.WARNING)
    b = trt.Builder(log)
    net = b.create_network(1 << int(trt.NetworkDefinitionCreationFlag.STRONGLY_TYPED))
    p = trt.OnnxParser(net, log)
    if not p.parse(Path(onnx).read_bytes()):
        raise SystemExit(f"span: bad ONNX {onnx}: {[str(p.get_error(i)) for i in range(p.num_errors)]}")
    cfg = b.create_builder_config()
    prof = b.create_optimization_profile()
    prof.set_shape("input", (1, 3, h, w), (1, 3, h, w), (1, 3, h, w))
    cfg.add_optimization_profile(prof)
    cfg.set_memory_pool_limit(trt.MemoryPoolType.WORKSPACE, 1 << 30)
    ser = b.build_serialized_network(net, cfg)
    if ser is None:
        raise SystemExit("span: TensorRT engine build failed")
    out.parent.mkdir(parents=True, exist_ok=True)
    tmp = out.with_suffix(".part")
    tmp.write_bytes(bytes(ser))
    os.replace(tmp, out)


def run(a):
    import tensorrt as trt
    import torch

    held = []

    def make(w, h, ow, oh):
        path = engine_path(a.engine_dir, w, h)
        if not path.is_file():
            if not a.onnx or not Path(a.onnx).is_file():
                raise SystemExit(f"span: no engine {path} and no ONNX to build it")
            print(f"span: building {path.name}", file=sys.stderr)
            build_engine(a.onnx, path, w, h)
        rt = trt.Runtime(trt.Logger(trt.Logger.WARNING))
        eng = rt.deserialize_cuda_engine(path.read_bytes())
        if eng is None:
            raise SystemExit(f"span: cannot load {path} (built by another TensorRT?); delete it to rebuild")
        ctx = eng.create_execution_context()
        inp = torch.empty((1, 3, h, w), dtype=torch.float16, device="cuda")
        out = torch.empty((1, 3, 2 * h, 2 * w), dtype=torch.float16, device="cuda")
        ctx.set_tensor_address("input", inp.data_ptr())
        ctx.set_tensor_address("output", out.data_ptr())
        s = torch.cuda.Stream()
        held.extend((rt, eng, ctx))

        def fn(x):
            s.wait_stream(torch.cuda.current_stream())
            with torch.cuda.stream(s):
                inp.copy_(x[None])
                if not ctx.execute_async_v3(s.cuda_stream):
                    raise SystemExit("span: TensorRT execute failed")
            torch.cuda.current_stream().wait_stream(s)
            return out[0].float()

        return fn

    n, src, dst = gpustream.pipeline(a.src, a.dst, a.height, a.width, make)
    print(f"span: {n} frames {src} -> {dst}", file=sys.stderr)


def main(argv=None):
    ap = argparse.ArgumentParser(prog="span")
    ap.add_argument("src")
    ap.add_argument("dst")
    ap.add_argument("--height", type=int, required=True)
    ap.add_argument("--width", type=int, default=0)
    ap.add_argument("--onnx", default="")
    ap.add_argument("--engine-dir", required=True)
    run(ap.parse_args(argv))


if __name__ == "__main__":
    sys.exit(main())
