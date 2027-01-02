import json

from hx_refine import backends, cli
from hx_refine.backends import vsr


def test_backends_json_lists_every_backend(capsys):
    assert cli.main(["backends", "--json"]) == 0
    rows = {r["name"]: r for r in json.loads(capsys.readouterr().out)}
    assert {"reference", "vsr", "id46", "seedvr2"} <= set(rows)
    assert rows["reference"]["installed"] is True
    v = rows["vsr"]
    assert v["kind"] == "video" and "1440" in v["targets"] and v["gpu"] is True
    # no GPU venv in the test HOME
    assert v["installed"] is False and "hx-refine install vsr" in v["message"]


def test_vsr_unavailable_without_env():
    b = backends.get("vsr")
    try:
        b.check({})
    except backends.BackendUnavailable as e:
        assert "gpu-venv" in str(e)
    else:
        raise AssertionError("vsr should need its env")


def test_vsr_quality_names_map_to_sdk_levels():
    assert vsr.quality_id("high") == 3
    assert vsr.quality_id("ultra") == 4
    assert vsr.quality_id("deblur-low") == 12
    assert vsr.quality_id("denoise-ultra") == 11
    assert vsr.quality_id("highbitrate-medium") == 17
    assert vsr.quality_id("streaming-ultra") == 23


def test_vsr_out_size_keeps_aspect_even():
    assert vsr.out_size(1280, 720, 1440, 0) == (2560, 1440)
    assert vsr.out_size(1920, 1080, 1440, 0) == (2560, 1440)
    assert vsr.out_size(1280, 720, 1080, 0) == (1920, 1080)
    assert vsr.out_size(1440, 1080, 1440, 0) == (1920, 1440)


def test_vsr_color_matches_bt709_limited():
    import pytest

    torch = pytest.importorskip("torch")
    rgb = torch.zeros(3, 2, 2)
    rgb[:] = torch.tensor([1.0, 1.0, 1.0])[:, None, None]
    out = vsr.rgb_to_yuv420p10(rgb, torch)
    assert out[:4].tolist() == [940] * 4 and out[4:].tolist() == [512, 512]
