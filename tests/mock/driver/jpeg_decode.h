#pragma once

#include <cstddef>
#include <cstdint>

enum {
  ESP_OK,
  JPEG_DEC_ALLOC_OUTPUT_BUFFER,
  JPEG_DEC_ALLOC_INPUT_BUFFER,
  JPEG_DECODE_OUT_FORMAT_RGB565,
  JPEG_DEC_RGB_ELEMENT_ORDER_BGR,
  JPEG_YUV_RGB_CONV_STD_BT601,
  JPEG_DOWN_SAMPLING_YUV420,
};
using jpeg_decoder_handle_t = void *;
struct jpeg_decode_engine_cfg_t {
  int timeout_ms;
};
struct jpeg_decode_memory_alloc_cfg_t {
  int buffer_direction;
};
struct jpeg_decode_picture_info_t {
  uint32_t width, height;
  int sample_method;
};
struct jpeg_decode_cfg_t {
  int output_format, rgb_order, conv_std;
};

int jpeg_new_decoder_engine(const jpeg_decode_engine_cfg_t *, jpeg_decoder_handle_t *);
void *jpeg_alloc_decoder_mem(size_t, const jpeg_decode_memory_alloc_cfg_t *, size_t *);
int jpeg_decoder_get_info(const uint8_t *, uint32_t, jpeg_decode_picture_info_t *);
int jpeg_decoder_process(jpeg_decoder_handle_t, const jpeg_decode_cfg_t *, const uint8_t *, uint32_t,
                         uint8_t *, uint32_t, uint32_t *);
