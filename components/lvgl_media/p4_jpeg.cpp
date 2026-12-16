// From https://github.com/n-IA-hane/esphome-lvgl-media
// If my work has helped you, please consider a donation.
// Your support helps me maintain this project and build new ones.
// https://github.com/sponsors/n-IA-hane

#include "p4_jpeg.h"

#ifdef USE_LVGL_MEDIA_P4_JPEG

#include "driver/jpeg_decode.h"
#include "esphome/core/log.h"
#include "esphome/core/hal.h"
#include <cstdlib>
#include <cstring>

#if defined(USE_P4_VIDEO_RENDERER_JPEG) && defined(USE_P4_VIDEO_RENDERER_SHARED_JPEG)
namespace esphome::p4_video_renderer {
jpeg_decoder_handle_t idle_jpeg_decoder();
}
#endif

namespace esphome::lvgl_media {

static const char *const TAG = "lvgl_media.jpeg";

static jpeg_decoder_handle_t decoder() {
#if defined(USE_P4_VIDEO_RENDERER_JPEG) && defined(USE_P4_VIDEO_RENDERER_SHARED_JPEG)
  return p4_video_renderer::idle_jpeg_decoder();
#elif defined(USE_P4_VIDEO_RENDERER_JPEG)
  // Two IDF decoder handles would both receive the same JPEG error interrupt.
  return nullptr;
#else
  // LVGL serializes paints. Keep one engine for the life of the application.
  static jpeg_decoder_handle_t handle = []() -> jpeg_decoder_handle_t {
    jpeg_decode_engine_cfg_t config{};
    // IDF serializes codec access before starting this DMA timeout.
    config.timeout_ms = 50;
    jpeg_decoder_handle_t engine = nullptr;
    return jpeg_new_decoder_engine(&config, &engine) == ESP_OK ? engine : nullptr;
  }();
  return handle;
#endif
}

static uint32_t padded(uint32_t n) { return (n + 15u) & ~15u; }

lv_draw_buf_t *P4Jpeg::create(const ClipDecoder &clip) {
  if (!clip.is_mjpeg()) return nullptr;
  // The reverse pass reuses the same frames. Reserve one staging buffer for
  // the largest compressed frame before starting playback.
  uint32_t largest = 0;
  for (uint16_t entry = 0; entry < clip.forward_frames(); ++entry) {
    uint32_t length;
    if (!clip.jpeg_frame(entry, length)) return nullptr;
    if (length > largest) largest = length;
  }
  const uint32_t stride = padded(clip.width()) * 2;
  jpeg_decode_memory_alloc_cfg_t cfg{};
  cfg.buffer_direction = JPEG_DEC_ALLOC_OUTPUT_BUFFER;
  size_t allocated = 0;
  auto *data = jpeg_alloc_decoder_mem(stride * padded(clip.height()), &cfg, &allocated);
  if (!data) {
    fallback_("canvas allocation");
    return nullptr;
  }
  if (lv_draw_buf_init(&canvas_, clip.width(), clip.height(), LV_COLOR_FORMAT_RGB565, stride, data, allocated) !=
      LV_RESULT_OK) {
    std::free(data);
    canvas_ = {};
    return nullptr;
  }
  cfg.buffer_direction = JPEG_DEC_ALLOC_INPUT_BUFFER;
  input_ = static_cast<uint8_t *>(jpeg_alloc_decoder_mem(largest, &cfg, &capacity_));
  if (!input_) {
    release();
    fallback_("input allocation");
    return nullptr;
  }
  return &canvas_;
}

bool P4Jpeg::fallback_(const char *reason) {
  if (!warned_) {
    ESP_LOGI(TAG, "Software JPEG fallback: %s", reason);
    warned_ = true;
  }
  return false;
}

void P4Jpeg::release() {
  std::free(canvas_.data);
  canvas_ = {};
  std::free(input_);
  input_ = nullptr;
  capacity_ = 0;
}

bool P4Jpeg::paint(const ClipDecoder &clip, uint16_t entry) {
  const uint32_t start = micros();
  auto engine = decoder();
  if (!engine) return fallback_("decoder busy or unavailable");
  uint32_t length;
  const auto *jpeg = clip.jpeg_frame(entry, length);
  if (!jpeg || !canvas_.data || length > capacity_) return fallback_("invalid frame");
  jpeg_decode_picture_info_t info{};
  if (jpeg_decoder_get_info(jpeg, length, &info) != ESP_OK || info.width != canvas_.header.w ||
      info.height != canvas_.header.h || info.sample_method != JPEG_DOWN_SAMPLING_YUV420)
    return fallback_("unsupported JPEG header");

  // LJP1 frames live at arbitrary offsets in mapped flash, outside DMA RAM.
  std::memcpy(input_, jpeg, length);

  jpeg_decode_cfg_t cfg{};
  cfg.output_format = JPEG_DECODE_OUT_FORMAT_RGB565;
  cfg.rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_BGR;  // Native little-endian RGB565
  cfg.conv_std = JPEG_YUV_RGB_CONV_STD_BT601;
  // IDF writes back the compressed input and invalidates the padded output.
  const uint32_t bytes = canvas_.header.stride * padded(info.height);
  uint32_t decoded = 0;
  if (bytes > canvas_.data_size ||
      jpeg_decoder_process(engine, &cfg, input_, length, canvas_.data, bytes, &decoded) != ESP_OK ||
      decoded != bytes)
    return fallback_("hardware decode failed");
  if (!reported_) {
    ESP_LOGI(TAG, "Hardware JPEG decoded %ux%u in %u us", clip.width(), clip.height(),
             static_cast<unsigned>(micros() - start));
    reported_ = true;
  }
  return true;
}

}  // namespace esphome::lvgl_media

#endif
