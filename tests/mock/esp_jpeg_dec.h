#pragma once

// Host-only interface for the fields and functions used by clip_decoder.cpp.
// Set ESP_NEW_JPEG_INCLUDE to use Espressif's headers instead.
#include <cstdint>

enum jpeg_error_t { JPEG_ERR_OK, JPEG_ERR_FAIL };
enum jpeg_pixel_format_t { JPEG_PIXEL_FORMAT_RGB565_LE = 1, JPEG_PIXEL_FORMAT_RGB565_BE = 2 };
using jpeg_dec_handle_t = void *;
struct jpeg_dec_config_t {
  jpeg_pixel_format_t output_type;
  bool block_enable;
};
struct jpeg_dec_header_info_t {
  uint16_t width, height;
};
struct jpeg_dec_io_t {
  uint8_t *inbuf;
  int inbuf_len;
  uint8_t *outbuf;
  int out_size;
};

jpeg_error_t jpeg_dec_open(jpeg_dec_config_t *, jpeg_dec_handle_t *);
jpeg_error_t jpeg_dec_parse_header(jpeg_dec_handle_t, jpeg_dec_io_t *, jpeg_dec_header_info_t *);
jpeg_error_t jpeg_dec_get_outbuf_len(jpeg_dec_handle_t, int *);
jpeg_error_t jpeg_dec_get_process_count(jpeg_dec_handle_t, int *);
jpeg_error_t jpeg_dec_process(jpeg_dec_handle_t, jpeg_dec_io_t *);
jpeg_error_t jpeg_dec_close(jpeg_dec_handle_t);
