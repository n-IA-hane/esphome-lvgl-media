#pragma once

#include <cstdint>

constexpr int LV_RESULT_OK = 0;
constexpr int LV_COLOR_FORMAT_RGB565 = 1;

struct lv_draw_buf_t {
  struct {
    uint32_t w, h, stride;
  } header;
  uint8_t *data;
  uint32_t data_size;
};

int lv_draw_buf_init(lv_draw_buf_t *, uint32_t, uint32_t, int, uint32_t, void *, uint32_t);
