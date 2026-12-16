# From https://github.com/n-IA-hane/esphome-lvgl-media
# If my work has helped you, please consider a donation.
# Your support helps me maintain this project and build new ones.
# https://github.com/sponsors/n-IA-hane

"""Generate indexed, independent baseline JPEGs in an LJP1 stream."""

import hashlib
import io
import json
import struct
import subprocess
from fractions import Fraction
from pathlib import Path

from PIL import Image
from PIL import __version__ as pillow_version

from .encoder import HEADER, TABLE_ENTRY, Animation
from .geometry import fit
from .stream import inspect_clip


def _video(path, size, fps, tail, blend, crop):
    meta = subprocess.check_output(
        [
            "ffprobe",
            "-v",
            "error",
            "-protocol_whitelist",
            "file",
            "-f",
            "mov",
            "-select_streams",
            "v:0",
            "-show_entries",
            "stream=width,height,avg_frame_rate,nb_frames",
            "-of",
            "json",
            str(path),
        ]
    )
    v = json.loads(meta)["streams"][0]
    rate = Fraction(v["avg_frame_rate"])
    width, height, count = int(v["width"]), int(v["height"]), int(v["nb_frames"])
    if (
        rate <= 0
        or count < 1
        or min(width, height) < 1
        or width * height > 16777216
        or any(i >= count for i in tail)
    ):
        raise ValueError("Check video dimensions, source frame count and return_frames")
    length = count + len(tail)
    samples = max(1, int(length * fps / rate + Fraction(1, 2)))
    if samples > 65535 or fps > rate or blend > count:
        raise ValueError(
            "Invalid sample count, fps above source or excessive crossfade"
        )
    order = [0] + [
        min(length - 1, ((2 * i + 1) * length) // (2 * samples))
        for i in range(1, samples)
    ]
    ids = [i if i < count else tail[i - count] for i in order]
    wanted = set(ids)
    images = {}
    cmd = [
        "ffmpeg",
        "-nostdin",
        "-v",
        "error",
        "-threads",
        "2",
        "-noautorotate",
        "-protocol_whitelist",
        "file",
        "-f",
        "mov",
        "-i",
        str(path),
        "-map",
        "0:v:0",
        "-an",
        "-fps_mode",
        "passthrough",
        "-pix_fmt",
        "rgb24",
        "-threads",
        "1",
        "-f",
        "rawvideo",
        "-",
    ]
    with subprocess.Popen(cmd, stdout=subprocess.PIPE) as proc:
        try:
            for i in range(count):
                raw = proc.stdout.read(width * height * 3)
                if len(raw) != width * height * 3:
                    raise ValueError("Truncated input or wrong MP4 frame count")
                if i not in wanted:
                    continue
                im = Image.frombytes("RGB", (width, height), raw)
                if i == 0:
                    first = im
                if blend and i > count - blend:
                    t = (i - count + blend) / blend
                    im = Image.blend(im, first, t * t * (3 - 2 * t))
                images[i] = fit(im, size, crop)
            if proc.stdout.read(1) or proc.wait() != 0:
                raise ValueError("Unexpected FFmpeg output")
        finally:
            if proc.poll() is None:
                proc.kill()
    return [images[i] for i in ids]


# The P4 DMA2D BT.601 matrix expands video levels to full RGB. Scale once
# before compression so shadow and highlight detail survives that expansion.
_VIDEO_LEVELS = [16 + (219 * x + 127) // 255 for x in range(256)] + [
    16 + (224 * x + 127) // 255 for x in range(256)
] * 2


def pack(images, fps, quality, reverse, *, p4_video_range=False):
    w, h = images[0].size
    n = len(images)
    ids = list(range(n))
    if reverse:
        ids.extend(range(n - 2, 0, -1))
    if len(ids) > 65535:
        raise ValueError("Too many frames")
    data = bytearray(HEADER.pack(b"LJP1", 1, 0, w, h, len(ids), n))
    offset = len(data) + len(ids) * TABLE_ENTRY.size
    offsets = []
    body = bytearray()
    previous = None
    for im in images:
        if p4_video_range:
            im = im.convert("YCbCr").point(_VIDEO_LEVELS)
        buf = io.BytesIO()
        im.save(
            buf,
            "JPEG",
            quality=quality,
            subsampling=2,
            optimize=True,
            progressive=False,
        )
        b = buf.getvalue()
        # Keep each delay and play index, sharing consecutive identical images.
        if b == previous:
            offsets.append(offsets[-1])
            continue
        previous = b
        offsets.append(offset + len(body))
        body.extend(struct.pack("<I", len(b)))
        body.extend(b)
    for i, index in enumerate(ids):
        delay = round((i + 1) * 1000 / fps) - round(i * 1000 / fps)
        data.extend(TABLE_ENTRY.pack(offsets[index], delay))
    return bytes(data + body)


def convert(
    path,
    size,
    fps,
    quality,
    tail,
    blend,
    reverse,
    cache,
    crop=None,
    *,
    p4_video_range=False,
):
    path = Path(path).resolve()
    if size is None or min(size) < 8 or max(size) > 512 or any(x % 8 for x in size):
        raise ValueError("MJPEG requires resize with dimensions 8..512 divisible by 8")
    with path.open("rb") as fp:
        source = hashlib.file_digest(fp, "sha256").hexdigest()
    opts = ("LJP1.3", pillow_version, source, size, fps, quality, tail, blend, reverse)
    if p4_video_range:
        opts += ("p4-bt601-video-v1",)
    if crop is not None:
        opts += ("crop-v1", tuple(sorted(crop.items())))
    cache = cache / (hashlib.sha256(repr(opts).encode()).hexdigest() + ".bin")
    if cache.exists():
        try:
            return inspect_clip(cache.read_bytes(), "mjpeg")
        except (ValueError, OSError, SyntaxError):
            # Recover a partial write from an interrupted build.
            pass
    if path.suffix.lower() == ".mp4":
        images = _video(path, size, fps, tail, blend, crop)
    else:
        with Image.open(path) as im:
            if getattr(im, "is_animated", False):
                raise ValueError(
                    "MJPEG input must be a constant-rate MP4 or a still image"
                )
            images = [fit(im.convert("RGB"), size, crop)]
    b = pack(images, fps, quality, reverse, p4_video_range=p4_video_range)
    cache.parent.mkdir(parents=True, exist_ok=True)
    cache.write_bytes(b)
    _, _, _, w, h, total, n = HEADER.unpack_from(b)
    return Animation(b, w, h, n, total, n, round(n * 1000 / fps))
