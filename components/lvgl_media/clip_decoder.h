// From https://github.com/n-IA-hane/esphome-lvgl-media
// If my work has helped you, please consider a donation.
// Your support helps me maintain this project and build new ones.
// https://github.com/sponsors/n-IA-hane

#pragma once

#include "esphome/core/defines.h"
#include <cstddef>
#include <cstdint>

namespace esphome::lvgl_media {

// Reads the play stream produced by encoder.py and paints frames, in play
// order, onto an RGB565 canvas owned by the caller. It has no LVGL or ESPHome
// dependencies so it can be tested on a PC.
class ClipDecoder {
 public:
  // Maximum for either the LZW dictionary or a 512-wide JPEG stripe.
  static constexpr size_t SCRATCH_SIZE = 4096 * 2 + 4096 + 4096 + 15;

  size_t scratch_size() const {
#ifdef USE_LVGL_MEDIA_MJPEG
    if (this->data_ && this->data_[1] == 'J') return size_t(this->width_) * 32 + 15;
#endif
#ifdef USE_LVGL_MEDIA_LGIF
    return 16384;
#else
    return 0;
#endif
  }

  // Returns false when the data is not a stream this decoder understands.
  bool open(const uint8_t *data, size_t size);
  bool is_open() const { return this->data_ != nullptr; }

  uint16_t width() const { return this->width_; }
  uint16_t height() const { return this->height_; }
  // Frames in the forward pass, and in the whole stream including the walk back.
  uint16_t forward_frames() const { return this->forward_frames_; }
  uint16_t total_frames() const { return this->total_frames_; }
  bool has_reverse() const { return this->total_frames_ > this->forward_frames_; }
  uint16_t delay_ms(uint16_t entry) const;
  // Only valid during sequential playback with entry - 1 already on the canvas.
  bool repeats_previous(uint16_t entry) const;

  // Paint one entry. Entries must be painted in order, except that entry 0 may
  // follow any entry. `stride` is the canvas row length in bytes and `scratch`
  // must hold scratch_size() bytes. Returns false on corrupt data.
  bool paint(uint16_t entry, uint8_t *canvas, size_t stride, uint8_t *scratch, bool swapped = false) const;

#ifdef USE_LVGL_MEDIA_MJPEG
  const uint8_t *data() const { return this->data_; }
  bool is_mjpeg() const { return this->data_ && this->data_[1] == 'J'; }
  const uint8_t *jpeg_frame(uint16_t entry, uint32_t &length) const;
#endif

 protected:
  const uint8_t *frame_(uint16_t entry) const;
#ifdef USE_LVGL_MEDIA_LGIF
  bool paint_lgif_(const uint8_t *, size_t, uint8_t *, size_t, uint8_t *) const;
#endif
#ifdef USE_LVGL_MEDIA_MJPEG
  bool paint_mjpeg_(uint16_t, uint8_t *, size_t, uint8_t *, bool swapped) const;
#endif
  const uint8_t *data_{nullptr};
  size_t size_{0};
  uint16_t width_{0};
  uint16_t height_{0};
  uint16_t total_frames_{0};
  uint16_t forward_frames_{0};
};

}  // namespace esphome::lvgl_media
