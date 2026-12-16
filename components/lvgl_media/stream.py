# From https://github.com/n-IA-hane/esphome-lvgl-media
# If my work has helped you, please consider a donation.
# Your support helps me maintain this project and build new ones.
# https://github.com/sponsors/n-IA-hane

"""Structural checks for existing clips before embedding them in firmware."""

import io
import struct

from PIL import Image

from .encoder import (
    EMPTY_FRAME,
    FLAG_KEY,
    FLAG_TRANSPARENT,
    FRAME_HEADER,
    HEADER,
    TABLE_ENTRY,
    Animation,
)


def _jpeg_end(data, offset, width, height):
    if offset + 4 > len(data):
        raise ValueError("truncated JPEG length")
    (length,) = struct.unpack_from("<I", data, offset)
    start = offset + 4
    end = start + length
    if end > len(data) or data[end - 2 : end] != b"\xff\xd9":
        raise ValueError("truncated JPEG")
    with Image.open(io.BytesIO(data[start:end]), formats=("JPEG",)) as image:
        if (
            image.size != (width, height)
            or image.mode != "RGB"
            or image.info.get("progressive")
        ):
            raise ValueError(
                "expected baseline color JPEG matching the clip dimensions"
            )
        image.load()
    return end


def _lgif_end(data, offset, width, height, first):
    if offset + FRAME_HEADER.size > len(data):
        raise ValueError("truncated LGIF frame")
    x, y, w, h, flags, transparent, last, code, length = FRAME_HEADER.unpack_from(
        data, offset
    )
    if flags == FLAG_KEY:
        if (x, y, w, h) != (0, 0, width, height):
            raise ValueError("invalid LGIF key frame")
    elif first or flags != FLAG_TRANSPARENT:
        raise ValueError("expected LGIF key frame")
    elif data.startswith(EMPTY_FRAME, offset):
        return offset + FRAME_HEADER.size
    elif transparent > last:
        raise ValueError("invalid LGIF transparency index")
    end = offset + FRAME_HEADER.size + 2 * (last + 1) + length
    if (
        not w
        or not h
        or x + w > width
        or y + h > height
        or not 2 <= code <= 8
        or not length
        or end > len(data)
    ):
        raise ValueError("invalid LGIF rectangle or payload")
    return end


def inspect_clip(data, encoding):
    if len(data) < HEADER.size:
        raise ValueError("truncated clip")
    magic, version, flags, width, height, entries, frames = HEADER.unpack_from(data)
    jpeg = encoding == "mjpeg"
    if magic != (b"LJP1" if jpeg else b"LGIF") or version != 1 or flags:
        raise ValueError("expected a version 1 clip matching encoding")
    if not width or not height or width * height > 0x7FFFFFFF or width > 32767:
        raise ValueError("invalid RGB565 dimensions")
    if jpeg and (max(width, height) > 512 or width % 8 or height % 8):
        raise ValueError("invalid LJP1 dimensions")
    end = HEADER.size + entries * TABLE_ENTRY.size
    if (
        not frames
        or entries < frames
        or entries not in (frames, 2 * frames - 2)
        or end > len(data)
    ):
        raise ValueError("invalid frame table")
    seen = set()
    keys = duration = 0
    for i in range(entries):
        offset, delay = TABLE_ENTRY.unpack_from(
            data, HEADER.size + i * TABLE_ENTRY.size
        )
        if not delay:
            raise ValueError("zero frame duration")
        if offset not in seen:
            if offset != end:
                raise ValueError("invalid frame offset")
            end = (
                _jpeg_end(data, offset, width, height)
                if jpeg
                else _lgif_end(data, offset, width, height, i == 0)
            )
            seen.add(offset)
        keys += int(jpeg or data[offset + 8] == FLAG_KEY)
        if i < frames:
            duration += delay
    if end != len(data):
        raise ValueError("unexpected data at end of clip")
    return Animation(data, width, height, frames, entries, keys, duration)


def compact_jpegs(clip: Animation) -> bytes:
    """Share identical JPEG payloads in a validated clip, preserving every delay."""
    data = clip.data
    table_end = HEADER.size + clip.entries * TABLE_ENTRY.size
    raw = memoryview(data)
    offsets = {}
    index = []
    end = table_end
    for pos in range(HEADER.size, table_end, TABLE_ENTRY.size):
        offset, delay = TABLE_ENTRY.unpack_from(data, pos)
        size = 4 + struct.unpack_from("<I", data, offset)[0]
        frame = raw[offset : offset + size]
        if frame not in offsets:
            offsets[frame] = end
            end += size
        index.append((offsets[frame], delay))
    if end == len(data):
        return data
    table = bytearray(raw[:table_end])
    for i, entry in enumerate(index):
        TABLE_ENTRY.pack_into(table, HEADER.size + i * TABLE_ENTRY.size, *entry)
    return b"".join([table, *offsets])
