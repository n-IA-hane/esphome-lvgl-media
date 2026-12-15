#include "clip_timing.h"
#include <cassert>
#include <cstdint>
using esphome::lvgl_media::frame_wait_ms;

int main() {
  static_assert(frame_wait_ms(125, 22, 9) == 94);
  static_assert(frame_wait_ms(125, 22, 500) == 103);
  static_assert(frame_wait_ms(125, 160, 10) == 1);
  static_assert(frame_wait_ms(1, 0, 0) == 1);
  static_assert(frame_wait_ms(0, 0, 0) == 1);
  static_assert(frame_wait_ms(125, 22, UINT32_MAX) == 103);
  uint32_t due = UINT32_MAX - 100;
  const uint32_t start = due;
  for (uint32_t i = 0; i < 80; ++i) {
    const uint32_t fired = due + (i * 13) % 17;
    const uint32_t decoding = 16 + (i % 9);
    due = fired + decoding + frame_wait_ms(125, decoding, fired - due);
    assert(due - start == (i + 1) * 125);
  }
}
