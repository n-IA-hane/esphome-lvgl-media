// Feed deterministic RGB565 stripes through the production MJPEG output path.
#include "clip_decoder.h"
#include "esp_jpeg_dec.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <vector>

using esphome::lvgl_media::ClipDecoder;
constexpr unsigned GUARD = 32;
constexpr uint8_t SENTINEL = 0xc3;

enum Fault {
  NONE,
  OVERSIZE_BUFFER,
  EXTRA_BLOCK,
  MISSING_BLOCK,
  OVERSIZE_OUTPUT,
  PARTIAL_ROW,
  NO_OUTPUT,
  FAILED_PROCESS
};

struct Fixture {
  int width, height, lines;
  Fault fault;
  bool short_tail;
  uint8_t *canvas, *scratch;
  int row, direct, copied, opened;
};
static Fixture f;
static bool swapped;

jpeg_error_t jpeg_dec_open(jpeg_dec_config_t *cfg, jpeg_dec_handle_t *handle) {
  assert(cfg->block_enable && cfg->output_type == (swapped ? JPEG_PIXEL_FORMAT_RGB565_BE : JPEG_PIXEL_FORMAT_RGB565_LE));
  *handle = &f;
  f.opened++;
  return JPEG_ERR_OK;
}
jpeg_error_t jpeg_dec_parse_header(jpeg_dec_handle_t, jpeg_dec_io_t *, jpeg_dec_header_info_t *info) {
  info->width = f.width;
  info->height = f.height;
  return JPEG_ERR_OK;
}
jpeg_error_t jpeg_dec_get_outbuf_len(jpeg_dec_handle_t, int *capacity) {
  *capacity = 2 * f.width * f.lines + (f.fault == OVERSIZE_BUFFER);
  return JPEG_ERR_OK;
}
jpeg_error_t jpeg_dec_get_process_count(jpeg_dec_handle_t, int *count) {
  *count = (f.height + f.lines - 1) / f.lines + (f.fault == EXTRA_BLOCK) - (f.fault == MISSING_BLOCK);
  return JPEG_ERR_OK;
}
static uint8_t color(int row, int x) { return (37 * row + x + 17) % 191; }
jpeg_error_t jpeg_dec_process(jpeg_dec_handle_t, jpeg_dec_io_t *io) {
  assert((uintptr_t(io->outbuf) & 15u) == 0);
  assert(f.row < f.height);
  const int bytes = 2 * f.width;
  if (io->outbuf == f.scratch) {
    ++f.copied;
  } else {
    assert(io->outbuf == f.canvas + f.row * bytes);
    assert(f.row + f.lines <= f.height);
    ++f.direct;
  }
  // Write the full advertised capacity even for a short final report.
  for (int j = 0; j < f.lines; ++j)
    for (int x = 0; x < bytes; ++x) io->outbuf[j * bytes + x] = color(j + f.row, x);
  io->out_size = bytes * (f.short_tail ? std::min(f.height - f.row, f.lines) : f.lines);
  f.row += f.lines;
  if (f.fault == OVERSIZE_OUTPUT) io->out_size++;
  if (f.fault == PARTIAL_ROW) io->out_size--;
  if (f.fault == NO_OUTPUT) io->out_size = 0;
  if (f.fault == FAILED_PROCESS) return JPEG_ERR_FAIL;
  return JPEG_ERR_OK;
}
jpeg_error_t jpeg_dec_close(jpeg_dec_handle_t) {
  --f.opened;
  return JPEG_ERR_OK;
}

void guard(const uint8_t *data, size_t count) {
  assert(std::all_of(data, data + count, [](uint8_t v) { return v == SENTINEL; }));
}
uint8_t *aligned(uint8_t *data) { return reinterpret_cast<uint8_t *>((uintptr_t(data) + 15u) & ~uintptr_t(15)); }

unsigned runs = 0;
void run(int width, int height, int lines, unsigned offset, unsigned padding, bool short_tail, Fault fault = NONE) {
  // One LJP1 frame with a 12-byte mock payload and JPEG boundary markers.
  const uint8_t clip[] = {
      'L', 'J', 'P', '1', 1, 0, uint8_t(width), uint8_t(width >> 8), uint8_t(height), uint8_t(height >> 8),
      1, 0, 1, 0, 20, 0, 0, 0, 125, 0,
      12, 0, 0, 0, 0xff, 0xd8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xd9,
  };
  ClipDecoder decoder;
  assert(decoder.open(clip, sizeof clip));
  const size_t stride = width * 2 + padding;
  const size_t size = stride * height;
  std::vector<uint8_t> mem(size + GUARD * 2 + offset + 15, SENTINEL);
  std::vector<uint8_t> tmp(decoder.scratch_size() + GUARD * 2 + offset + 15, SENTINEL);
  auto *canvas = aligned(mem.data()) + GUARD + offset;
  auto *scratch = aligned(tmp.data()) + GUARD + offset;
  assert((uintptr_t(canvas) & 15u) == offset);
  f = {width, height, lines, fault, short_tail, canvas, aligned(scratch), 0, 0, 0, 0};
  assert(decoder.paint(0, canvas, stride, scratch, swapped) == (fault == NONE));
  assert(f.opened == 0);
  guard(mem.data(), canvas - mem.data());
  guard(canvas + size, GUARD);
  guard(tmp.data(), scratch - tmp.data());
  guard(scratch + decoder.scratch_size(), GUARD);
  if (!fault) {
    int wanted = offset == 0 && padding == 0 ? height / lines : 0;
    assert(f.direct == wanted && f.copied == (height + lines - 1) / lines - wanted);
    for (int y = 0; y < height; y++) {
      for (int x = 0; x < width * 2; x++) assert(canvas[y * stride + x] == color(y, x));
      guard(canvas + y * stride + width * 2, padding);
    }
    if (!padding && !offset && !short_tail && lines == 16)
      printf("%dx%d direct=%d scratch=%d\n", width, height, f.direct, f.copied);
  }
  ++runs;
}
void check_repeated_frame() {
  const uint8_t clip[] = {
      'L', 'J', 'P', '1', 1, 0, 8, 0, 8, 0, 3, 0, 3, 0,
      32, 0, 0, 0, 125, 0, 32, 0, 0, 0, 90, 0, 48, 0, 0, 0, 100, 0,
      12, 0, 0, 0, 0xff, 0xd8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xd9,
      12, 0, 0, 0, 0xff, 0xd8, 1, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xd9,
  };
  ClipDecoder decoder;
  assert(decoder.open(clip, sizeof clip));
  assert(!decoder.repeats_previous(0));
  assert(decoder.repeats_previous(1) && decoder.delay_ms(1) == 90);
  assert(!decoder.repeats_previous(2));
  assert(!decoder.repeats_previous(3));
}

int main() {
  check_repeated_frame();
  for (int side : {8, 24, 240, 360, 512}) {
    for (int lines : {8, 16})
      for (unsigned off = 0; off < 16; off++)
        for (unsigned pad : {0, 2, 16})
          for (bool partial : {false, true}) run(side, side, lines, off, pad, partial);
  }
  for (Fault fault :
       {OVERSIZE_BUFFER, EXTRA_BLOCK, MISSING_BLOCK, OVERSIZE_OUTPUT, PARTIAL_ROW, NO_OUTPUT, FAILED_PROCESS})
    run(360, 360, 16, 0, 0, true, fault);
  swapped = true;
  run(360, 360, 16, 0, 0, false);
  run(240, 240, 16, 1, 2, true);
  printf("%u guard checks passed\n", runs);
}
