"""Generate fixtures locally and check the production codecs and ESPHome integration."""

import hashlib
import io
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from unittest.mock import patch

from PIL import Image, ImageChops

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "components"))
# The component lives under components/ in this checkout.
import lvgl_media as media  # noqa: E402
from lvgl_media import encoder, mjpeg  # noqa: E402
from lvgl_media.geometry import fit  # noqa: E402
from lvgl_media.stream import inspect_clip  # noqa: E402


def check_geometry(directory):
    picture = Image.linear_gradient("L").resize((64, 64)).convert("RGB")
    picture.paste("red", (0, 0, 20, 64))
    full = fit(picture, (32, 32))
    assert (
        full.tobytes() == picture.resize((32, 32), Image.Resampling.LANCZOS).tobytes()
    )
    left = fit(picture, (32, 32), {"shape": "square", "zoom": 1.5, "center_x": 0})
    right = fit(picture, (32, 32), {"shape": "square", "zoom": 1.5, "center_x": 1})
    assert ImageChops.difference(left, right).getbbox()
    path = directory / "photo.png"
    picture.save(path)
    for side in (32, 64):
        size = side, side
        frames, _ = encoder.load_frames(
            [str(path)], size, (0, 0, 0), None, crop={"shape": "circle"}
        )
        reference = encoder._to_display_colors(fit(picture, size))
        for y in range(side):
            for x in range(side):
                inside = (2 * x + 1 - side) ** 2 + (2 * y + 1 - side) ** 2 <= side**2
                assert frames[0].getpixel((x, y)) == (
                    reference.getpixel((x, y)) if inside else (0, 0, 0)
                )


def check_decoder(directory, frames, clip):
    include = directory / "esphome/core"
    include.mkdir(parents=True)
    (include / "defines.h").touch()
    code = ROOT / "components/lvgl_media"
    exe = directory / "decoder"
    subprocess.run(
        [
            "c++",
            "-std=c++17",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-DUSE_LVGL_MEDIA_LGIF",
            f"-I{directory}",
            f"-I{code}",
            code / "clip_decoder.cpp",
            ROOT / "tests/decoder.cpp",
            "-o",
            exe,
        ],
        check=True,
    )
    path = directory / "scene.lgif"
    path.write_bytes(clip)
    output = subprocess.check_output([exe, path])
    expected = bytearray()
    for frame in frames + frames[-2:0:-1]:
        for r, g, b in struct.iter_unpack("BBB", frame.tobytes()):
            expected.extend(
                struct.pack("<H", ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))
            )
    assert output == expected * 2


def check_timing(directory):
    exe = directory / "frame_timing"
    subprocess.run(
        [
            "c++",
            "-std=c++17",
            "-Wall",
            "-Werror",
            "-I",
            ROOT / "components/lvgl_media",
            ROOT / "tests/frame_timing.cpp",
            "-o",
            exe,
        ],
        check=True,
    )
    subprocess.run([exe], check=True)


def check_mjpeg_blocks(directory):
    """Optionally point ESP_NEW_JPEG_INCLUDE at esp_new_jpeg/include."""
    include = directory / "esphome/core"
    include.mkdir(parents=True, exist_ok=True)
    (include / "defines.h").touch()
    code = ROOT / "components/lvgl_media"
    jpeg = os.environ.get("ESP_NEW_JPEG_INCLUDE", ROOT / "tests/mock")
    exe = directory / "mjpeg_blocks"
    subprocess.run(
        [
            "c++",
            "-std=c++17",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-O2",
            "-DUSE_LVGL_MEDIA_MJPEG",
            f"-I{directory}",
            f"-I{code}",
            f"-I{jpeg}",
            code / "clip_decoder.cpp",
            ROOT / "tests/mjpeg_blocks.cpp",
            "-o",
            exe,
        ],
        check=True,
    )
    subprocess.run([exe], check=True)


def check_p4_jpeg(directory):
    code = ROOT / "components/lvgl_media"
    exe = directory / "p4_jpeg"
    renderer = "-DUSE_P4_VIDEO_RENDERER_JPEG"
    shared = "-DUSE_P4_VIDEO_RENDERER_SHARED_JPEG"
    for flags in ([], [renderer], [renderer, shared]):
        subprocess.run(
            [
                "c++",
                "-std=c++17",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-ffunction-sections",
                "-Wl,--gc-sections",
                "-DUSE_ESP_IDF",
                "-DUSE_ESP32_VARIANT_ESP32P4",
                "-DUSE_LVGL_MEDIA_MJPEG",
                *flags,
                f"-I{directory}",
                f"-I{code}",
                f"-I{ROOT / 'tests/mock'}",
                code / "clip_decoder.cpp",
                code / "p4_jpeg.cpp",
                ROOT / "tests/p4_jpeg.cpp",
                "-o",
                exe,
            ],
            check=True,
        )
        subprocess.run([exe], check=True)


def check_streams(directory):
    frames = [Image.new("RGB", (64, 64), "red") for _ in range(4)]
    frames[1].paste("blue", (6, 7, 9, 10))
    frames[2] = frames[1].copy()
    frames[3].paste("green", (30, 29, 60, 60))
    frames[0].save(
        directory / "scene.gif", save_all=True, append_images=frames[1:], duration=100
    )
    lgif = encoder.encode(frames, [100] * 4, ping_pong=True).data
    # Both targets may share the same source and conversion cache.
    still = directory / "levels.png"
    levels = Image.new("RGB", (64, 64), "black")
    levels.paste("white", (32, 0, 64, 64))
    levels.save(still)
    for p4, bounds in [(False, (0, 255)), (True, (16, 235)), (False, (0, 255))]:
        clip = mjpeg.convert(
            still, (64, 64), 8, 95, [], 0, False, directory, p4_video_range=p4
        )
        offset = struct.unpack_from("<I", clip.data, 14)[0]
        with Image.open(io.BytesIO(clip.data[offset + 4 :])) as image:
            assert image.convert("L").getextrema() == bounds
    # Pre-encoded clips may store a returning image twice, even on the forward pass.
    raw = mjpeg.pack([frames[0], frames[1], frames[0]], 7, 75, True)
    source = inspect_clip(raw, "mjpeg")
    compact = media.compact_jpegs(source)
    assert len(compact) < len(raw)
    restored = inspect_clip(compact, "mjpeg")
    assert media.compact_jpegs(restored) is compact
    for i in range(source.entries):
        def sample(data):
            offset, delay = struct.unpack_from("<IH", data, 14 + i * 6)
            size = struct.unpack_from("<I", data, offset)[0]
            return delay, data[offset + 4 : offset + 4 + size]
        assert sample(raw) == sample(compact)
    jpeg = mjpeg.pack(frames, 8, 75, True)
    entries = [struct.unpack_from("<IH", jpeg, 14 + i * 6) for i in range(6)]
    assert [delay for _, delay in entries] == [125] * 6
    first, second, third, fourth, back1, back2 = [offset for offset, _ in entries]
    assert first < second == third < fourth and back1 == back2 == second
    (directory / "scene.ljp").write_bytes(jpeg)
    for data, encoding in [(lgif, "lgif"), (jpeg, "mjpeg")]:
        clip = inspect_clip(data, encoding)
        assert clip.frames == 4 and clip.entries == 6
        for bad in (
            data[:10],
            data[:-1],
            data + b"x",
            data[:14] + bytes(4) + data[18:],
            data[:6] + bytes(2) + data[8:],
        ):
            try:
                inspect_clip(bad, encoding)
            except ValueError:
                continue
            raise AssertionError("corrupt stream accepted")
    check_decoder(directory, frames, lgif)
    with (
        patch.object(
            media.external_files,
            "compute_local_file_path",
            return_value=directory / "cache",
        ),
        patch.object(media.external_files, "download_content") as download,
    ):
        url = "https://example.org/video.MP4?v=1"
        path = media._source_file(url)
        assert path.suffix == ".mp4"
        download.assert_called_once_with(url, path, return_content=False)


def check_codegen(directory):
    base = (
        (ROOT / "examples/clip.yaml")
        .read_text()
        .replace("../components", str(ROOT / "components"))
    )
    digest = hashlib.sha256((directory / "scene.ljp").read_bytes()).hexdigest()
    jpeg = f'preencoded: scene.ljp\n    encoding: mjpeg\n    sha256: "{digest}"'
    start = base.index("file: scene.gif")
    end = base.index("\n\nspi:")
    configs = [
        base,
        base[:start] + jpeg + base[end:],
        base[:end] + "\n  - id: still\n    " + jpeg + base[end:],
    ]
    config = directory / "check.yaml"
    command = [sys.executable, "-m", "esphome"]
    for index, yaml in enumerate(configs):
        config.write_text(yaml)
        subprocess.run([*command, "compile", "--only-generate", config], check=True)
        src = directory / ".esphome/build/media-demo/src"
        defines = (src / "esphome/core/defines.h").read_text()
        assert ("USE_LVGL_MEDIA_MJPEG" in defines) == (index != 0)
        assert ("USE_LVGL_MEDIA_LGIF" in defines) == (index != 1)
        assert ("esp_new_jpeg" in (src / "idf_component.yml").read_text()) == (
            index != 0
        )
        assert "player->set_lazy(true)" in (src / "main.cpp").read_text()
    for invalid, message in [
        (jpeg.replace(digest, "0" * 64), "SHA-256 mismatch"),
        (jpeg + "\n    crop: circle", "cannot be converted"),
    ]:
        config.write_text(base[:start] + invalid + base[end:])
        result = subprocess.run(
            [*command, "config", config], capture_output=True, text=True
        )
        assert result.returncode and message in result.stdout + result.stderr


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        check_timing(directory)
        check_geometry(directory)
        check_streams(directory)
        check_mjpeg_blocks(directory)
        check_p4_jpeg(directory)
        check_codegen(directory)
    print("All checks passed.")
