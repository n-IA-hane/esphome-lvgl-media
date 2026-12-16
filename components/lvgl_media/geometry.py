# From https://github.com/n-IA-hane/esphome-lvgl-media
# If my work has helped you, please consider a donation.
# Your support helps me maintain this project and build new ones.
# https://github.com/sponsors/n-IA-hane

"""Frame geometry applied on the build host only."""

from functools import lru_cache

from PIL import Image


@lru_cache(maxsize=8)
def outside_circle(side):
    # Test pixel centres, retaining the same circle for each frame and codec.
    squares = [(2 * i + 1 - side) ** 2 for i in range(side)]
    return Image.frombytes(
        "L",
        (side, side),
        bytes(255 if x + y > side * side else 0 for y in squares for x in squares),
    )


def fit(image, size, crop=None):
    if crop is None:
        return image.resize(size, Image.Resampling.LANCZOS)
    w, h = size
    sw, sh = image.size
    scale = min(sw / w, sh / h) / crop.get("zoom", 1.0)
    width, height = min(sw, w * scale), min(sh, h * scale)
    left = min(sw - width, max(0, crop.get("center_x", 0.5) * sw - width / 2))
    top = min(sh - height, max(0, crop.get("center_y", 0.5) * sh - height / 2))
    box = (left, top, min(sw, left + width), min(sh, top + height))
    result = image.resize(size, Image.Resampling.LANCZOS, box=box)
    if crop.get("shape") == "circle":
        if w != h:
            raise ValueError("circle requires square resize")
        result.paste((0, 0, 0), (0, 0, w, h), outside_circle(w))
    return result
