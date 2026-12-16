// From https://github.com/n-IA-hane/esphome-lvgl-media
// If my work has helped you, please consider a donation.
// Your support helps me maintain this project and build new ones.
// https://github.com/sponsors/n-IA-hane

#pragma once

#include "esphome/core/defines.h"

#if defined(USE_LVGL_MEDIA_MJPEG) && defined(USE_ESP32_VARIANT_ESP32P4) && defined(USE_ESP_IDF)
#define USE_LVGL_MEDIA_P4_JPEG

#include "clip_decoder.h"
#include <lvgl.h>

namespace esphome::lvgl_media {

// The visible LVGL image and the padded DMA destination share one allocation.
class P4Jpeg {
 public:
  P4Jpeg() = default;
  P4Jpeg(const P4Jpeg &) = delete;
  P4Jpeg &operator=(const P4Jpeg &) = delete;
  ~P4Jpeg() { release(); }

  lv_draw_buf_t *create(const ClipDecoder &clip);
  bool paint(const ClipDecoder &clip, uint16_t entry);
  void release();
  bool owns(const lv_draw_buf_t *canvas) const { return canvas == &canvas_; }

 protected:
  bool fallback_(const char *reason);
  bool warned_{false};
  bool reported_{false};
  lv_draw_buf_t canvas_{};
  uint8_t *input_{nullptr};
  size_t capacity_{0};
};

}  // namespace esphome::lvgl_media

#endif
