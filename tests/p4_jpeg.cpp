// Exercise the production P4 adapter without a device or a second JPEG decoder.
#include "p4_jpeg.h"
#include "driver/jpeg_decode.h"
#include <cassert>
#include <cstdlib>
#include <cstring>

using namespace esphome::lvgl_media;

static const uint8_t CLIP[] = {
    'L', 'J', 'P', '1', 1, 0, 24, 0, 40, 0, 2, 0, 2, 0,
    26, 0, 0, 0, 125, 0, 42, 0, 0, 0, 125, 0,
    12, 0, 0, 0, 0xff, 0xd8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xd9,
    13, 0, 0, 0, 0xff, 0xd8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xd9,
};
static jpeg_decode_picture_info_t info{24, 40, JPEG_DOWN_SAMPLING_YUV420};
static int engines, inputs, calls;
static bool busy, allocation_failed, input_failed, short_decode, timeout;

namespace esphome::p4_video_renderer {
jpeg_decoder_handle_t idle_jpeg_decoder() { return busy ? nullptr : &engines; }
}  // namespace esphome::p4_video_renderer

int jpeg_new_decoder_engine(const jpeg_decode_engine_cfg_t *config, jpeg_decoder_handle_t *engine) {
  assert(config->timeout_ms > 0 && config->timeout_ms <= 100);
  ++engines;
  *engine = &engines;
  return ESP_OK;
}

void *jpeg_alloc_decoder_mem(size_t size, const jpeg_decode_memory_alloc_cfg_t *cfg, size_t *allocated) {
  *allocated = (size + 127) & ~size_t(127);
  if (allocation_failed) return nullptr;
  if (cfg->buffer_direction == JPEG_DEC_ALLOC_INPUT_BUFFER) {
    if (input_failed) return nullptr;
    ++inputs;
    assert(size == 13);
  } else {
    assert(cfg->buffer_direction == JPEG_DEC_ALLOC_OUTPUT_BUFFER && size == 64 * 48);
  }
  return std::aligned_alloc(128, *allocated);
}

int lv_draw_buf_init(lv_draw_buf_t *canvas, uint32_t w, uint32_t h, int format, uint32_t stride,
                     void *data, uint32_t size) {
  assert(format == LV_COLOR_FORMAT_RGB565 && w == 24 && h == 40 && stride == 64 && size == 64 * 48);
  *canvas = {{w, h, stride}, static_cast<uint8_t *>(data), size};
  return LV_RESULT_OK;
}

int jpeg_decoder_get_info(const uint8_t *data, uint32_t length, jpeg_decode_picture_info_t *picture) {
  assert((data == CLIP + 30 && length == 12) || (data == CLIP + 46 && length == 13));
  *picture = info;
  return ESP_OK;
}

int jpeg_decoder_process(jpeg_decoder_handle_t engine, const jpeg_decode_cfg_t *cfg, const uint8_t *data,
                         uint32_t length, uint8_t *out, uint32_t size, uint32_t *decoded) {
  assert(engine == &engines && cfg->output_format == JPEG_DECODE_OUT_FORMAT_RGB565);
  assert(cfg->rgb_order == JPEG_DEC_RGB_ELEMENT_ORDER_BGR && cfg->conv_std == JPEG_YUV_RGB_CONV_STD_BT601);
  const auto *source = CLIP + (length == 12 ? 30 : 46);
  assert(data != source && std::memcmp(data, source, length) == 0);
  assert(uintptr_t(out) % 128 == 0 && size == 64 * 48);
  std::memset(out, ++calls, size);
  *decoded = size - short_decode;
  return timeout ? -1 : ESP_OK;
}

int main() {
  ClipDecoder clip;
  P4Jpeg jpeg;
  assert(clip.open(CLIP, sizeof CLIP));
  allocation_failed = true;
  assert(!jpeg.create(clip));
  allocation_failed = false;
  input_failed = true;
  assert(!jpeg.create(clip));
  input_failed = false;
  auto *canvas = jpeg.create(clip);
  assert(canvas && jpeg.owns(canvas) && !engines && inputs == 1);
#if defined(USE_P4_VIDEO_RENDERER_JPEG) && !defined(USE_P4_VIDEO_RENDERER_SHARED_JPEG)
  assert(!jpeg.paint(clip, 0) && !engines && inputs == 1);
  return 0;
#endif
#ifdef USE_P4_VIDEO_RENDERER_SHARED_JPEG
  busy = true;
  assert(!jpeg.paint(clip, 0) && inputs == 1);
  busy = false;
#endif
  assert(!jpeg.paint(clip, 2));
  info.width++;
  assert(!jpeg.paint(clip, 0));
  info.width--;
  info.sample_method = 0;
  assert(!jpeg.paint(clip, 0));
  info.sample_method = JPEG_DOWN_SAMPLING_YUV420;
  assert(!calls);
  assert(jpeg.paint(clip, 0) && canvas->data[0] == 1);
  timeout = true;
  assert(!jpeg.paint(clip, 0));
  timeout = false;
  short_decode = true;
  assert(!jpeg.paint(clip, 0));
  short_decode = false;
  assert(jpeg.paint(clip, 1) && canvas->data[0] == 4 && inputs == 1);
#ifdef USE_P4_VIDEO_RENDERER_JPEG
  assert(!engines);
#else
  assert(engines == 1);
#endif
  jpeg.release();
  assert(jpeg.create(clip) && jpeg.paint(clip, 0) && inputs == 2);
}
