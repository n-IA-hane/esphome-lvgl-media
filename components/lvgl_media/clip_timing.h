// From https://github.com/n-IA-hane/esphome-lvgl-media
// If my work has helped you, please consider a donation.
// Your support helps me maintain this project and build new ones.
// https://github.com/sponsors/n-IA-hane

#pragma once

#include <cstdint>

namespace esphome::lvgl_media {

// A late LVGL tick should not shift every subsequent frame. After a stall,
// restart the cadence instead of playing a burst of overdue frames.
constexpr uint32_t frame_wait_ms(uint32_t period, uint32_t elapsed, uint32_t late) {
  const uint32_t wait = period > elapsed ? period - elapsed : 1;
  return late <= wait / 2 ? wait - late : wait;
}

}  // namespace esphome::lvgl_media
