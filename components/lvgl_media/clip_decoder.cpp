// From https://github.com/n-IA-hane/esphome-lvgl-media
// If my work has helped you, please consider a donation.
// Your support helps me maintain this project and build new ones.
// https://github.com/sponsors/n-IA-hane

#include "clip_decoder.h"

#include <cstring>
#include "esphome/core/defines.h"
#ifdef USE_LVGL_MEDIA_MJPEG
#include "esp_jpeg_dec.h"
#endif

namespace esphome::lvgl_media {

namespace {

constexpr size_t HEADER_SIZE = 14;
constexpr size_t TABLE_ENTRY_SIZE = 6;
constexpr size_t FRAME_HEADER_SIZE = 16;
#ifdef USE_LVGL_MEDIA_LGIF
constexpr uint8_t FLAG_TRANSPARENT = 0x02;
constexpr uint16_t MAX_CODES = 4096;
#endif

inline uint16_t read16(const uint8_t *p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
inline uint32_t read32(const uint8_t *p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}

}  // namespace

bool ClipDecoder::open(const uint8_t *data, size_t size) {
  this->data_ = nullptr;
  if (data == nullptr || size < HEADER_SIZE || data[4] != 1 || data[5] != 0) return false;
  bool supported = false;
#ifdef USE_LVGL_MEDIA_LGIF
  supported = std::memcmp(data, "LGIF", 4) == 0;
#endif
#ifdef USE_LVGL_MEDIA_MJPEG
  supported = supported || std::memcmp(data, "LJP1", 4) == 0;
#endif
  if (!supported) return false;
  uint16_t width = read16(data + 6);
  uint16_t height = read16(data + 8);
  uint16_t total = read16(data + 10);
  uint16_t forward = read16(data + 12);
  if (width == 0 || height == 0 || forward == 0 || forward > total || HEADER_SIZE + TABLE_ENTRY_SIZE * total > size)
    return false;
  if (width > 32767 || static_cast<size_t>(width) * height > 0x7fffffffu) return false;
#ifdef USE_LVGL_MEDIA_MJPEG
  if (data[1] == 'J' && (width > 512 || height > 512 || width % 8 || height % 8)) return false;
#endif
  this->data_ = data;
  this->size_ = size;
  this->width_ = width;
  this->height_ = height;
  this->total_frames_ = total;
  this->forward_frames_ = forward;
  return true;
}

uint16_t ClipDecoder::delay_ms(uint16_t entry) const {
  if (!this->is_open() || entry >= this->total_frames_) return 0;
  return read16(this->data_ + HEADER_SIZE + TABLE_ENTRY_SIZE * entry + 4);
}

const uint8_t *ClipDecoder::frame_(uint16_t entry) const {
  if (!this->is_open() || entry >= this->total_frames_) return nullptr;
  uint32_t offset = read32(this->data_ + HEADER_SIZE + TABLE_ENTRY_SIZE * entry);
  if (offset < HEADER_SIZE + TABLE_ENTRY_SIZE * this->total_frames_ || offset > this->size_ ||
      this->size_ - offset < FRAME_HEADER_SIZE)
    return nullptr;
  return this->data_ + offset;
}

bool ClipDecoder::repeats_previous(uint16_t entry) const {
  if (entry == 0) return false;
  const auto *frame = frame_(entry);
  if (!frame) return false;
#ifdef USE_LVGL_MEDIA_MJPEG
  if (is_mjpeg()) return frame == frame_(entry - 1);
#endif
#ifdef USE_LVGL_MEDIA_LGIF
  // Empty LGIF deltas have zero width, height and payload size.
  return read32(frame + 4) == 0 && read32(frame + 12) == 0;
#else
  return false;
#endif
}

bool ClipDecoder::paint(uint16_t entry, uint8_t *canvas, size_t stride, uint8_t *scratch,
                        bool swapped) const {
  if (!this->is_open() || !canvas || !scratch || stride < 2u * width_ || stride > SIZE_MAX / height_) return false;
#ifdef USE_LVGL_MEDIA_MJPEG
  if (is_mjpeg()) return paint_mjpeg_(entry, canvas, stride, scratch, swapped);
#endif
#ifdef USE_LVGL_MEDIA_LGIF
  if (swapped) return false;  // GIF deltas use native RGB565.
  const auto *p = frame_(entry);
  return p && paint_lgif_(p, p - data_, canvas, stride, scratch);
#else
  return false;
#endif
}

#ifdef USE_LVGL_MEDIA_MJPEG
const uint8_t *ClipDecoder::jpeg_frame(uint16_t entry, uint32_t &length) const {
  const auto *p = frame_(entry);
  if (!p || !is_mjpeg()) return nullptr;
  length = read32(p);
  if (length < 4 || length > this->size_ - (p - data_) - 4 || length > 0x7fffffff ||
      p[4] != 0xff || p[5] != 0xd8 || p[length + 2] != 0xff || p[length + 3] != 0xd9)
    return nullptr;
  return p + 4;
}

bool ClipDecoder::paint_mjpeg_(uint16_t entry, uint8_t *canvas, size_t stride, uint8_t *scratch,
                              bool swapped) const {
  uint32_t length;
  const auto *jpeg = jpeg_frame(entry, length);
  if (!jpeg) return false;
  jpeg_dec_config_t cfg{};
  cfg.output_type = swapped ? JPEG_PIXEL_FORMAT_RGB565_BE : JPEG_PIXEL_FORMAT_RGB565_LE;
  cfg.block_enable = true;
  jpeg_dec_handle_t handle = nullptr;
  if (jpeg_dec_open(&cfg, &handle) != JPEG_ERR_OK) return false;
  struct Close {
    jpeg_dec_handle_t h;
    ~Close() { jpeg_dec_close(h); }
  } close{handle};
  jpeg_dec_io_t io{};
  io.inbuf = const_cast<uint8_t *>(jpeg);
  io.inbuf_len = static_cast<int>(length);
  jpeg_dec_header_info_t header{};
  int capacity = 0, blocks = 0;
  if (jpeg_dec_parse_header(handle, &io, &header) != JPEG_ERR_OK || header.width != width_ ||
      header.height != height_ || jpeg_dec_get_outbuf_len(handle, &capacity) != JPEG_ERR_OK || capacity <= 0 ||
      static_cast<size_t>(capacity) > scratch_size() - 15 ||
      jpeg_dec_get_process_count(handle, &blocks) != JPEG_ERR_OK || blocks <= 0 || blocks > height_)
    return false;
  auto *stripe = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(scratch) + 15u) & ~uintptr_t(15));
  const size_t row_bytes = 2u * width_;
  // MJPEG widths are multiples of eight, so packed RGB565 rows preserve 16-byte alignment.
  const bool aligned = stride == row_bytes && (reinterpret_cast<uintptr_t>(canvas) & 15u) == 0;
  size_t y = 0;
  for (int i = 0; i < blocks; i++) {
    if (y >= height_) return false;
    const size_t remaining = height_ - y;
    uint8_t *dst = canvas + y * stride;
    // The last block can touch a full stripe even when only eight rows remain.
    const bool direct = aligned && static_cast<size_t>(capacity) <= remaining * row_bytes;
    io.outbuf = direct ? dst : stripe;
    if (jpeg_dec_process(handle, &io) != JPEG_ERR_OK || io.out_size <= 0 || io.out_size > capacity ||
        io.out_size % row_bytes != 0)
      return false;
    size_t rows = static_cast<size_t>(io.out_size) / row_bytes;
    if (rows > remaining) rows = remaining;
    if (!direct) {
      if (stride == row_bytes) {
        std::memcpy(dst, stripe, rows * row_bytes);
      } else {
        for (size_t j = 0; j < rows; j++)
          std::memcpy(dst + j * stride, stripe + j * row_bytes, row_bytes);
      }
    }
    y += rows;
  }
  return y == height_;
}
#endif

#ifdef USE_LVGL_MEDIA_LGIF
bool ClipDecoder::paint_lgif_(const uint8_t *p, size_t offset, uint8_t *canvas, size_t stride, uint8_t *scratch) const {
  const uint16_t left = read16(p), top = read16(p + 2), w = read16(p + 4), h = read16(p + 6);
  const bool has_transparent = (p[8] & FLAG_TRANSPARENT) != 0;
  const uint8_t transparent = p[9];
  const uint16_t colors = static_cast<uint16_t>(p[10]) + 1;
  const uint8_t min_code = p[11];
  const uint32_t data_len = read32(p + 12);
  if ((stride & 1u) || reinterpret_cast<uintptr_t>(canvas) % 2 || reinterpret_cast<uintptr_t>(scratch) % 2)
    return false;
  if (w == 0 || h == 0) return w == 0 && h == 0 && data_len == 0;  // nothing changed in this frame
  if (left + w > this->width_ || top + h > this->height_ || min_code < 2 || min_code > 8) return false;
  const size_t remaining = this->size_ - offset - FRAME_HEADER_SIZE;
  if (remaining < colors * 2u || remaining - colors * 2u < data_len) return false;

  // The palette sits unaligned in flash; copy it once so the pixel loop is cheap.
  uint16_t palette[256];
  std::memcpy(palette, p + FRAME_HEADER_SIZE, colors * 2u);
  const uint8_t *in = p + FRAME_HEADER_SIZE + colors * 2u;
  const uint8_t *const in_end = in + data_len;

  auto *prefix = reinterpret_cast<uint16_t *>(scratch);
  uint8_t *suffix = scratch + MAX_CODES * 2;
  uint8_t *stack = suffix + MAX_CODES;

  const uint16_t clear = static_cast<uint16_t>(1u << min_code);
  const uint16_t end = clear + 1;
  uint16_t avail = clear + 2;
  uint8_t code_size = min_code + 1;
  uint16_t mask = static_cast<uint16_t>((1u << code_size) - 1);
  int32_t old = -1;
  uint8_t first = 0;
  uint32_t bits = 0;
  uint8_t bit_count = 0;

  auto *row = reinterpret_cast<uint16_t *>(canvas + stride * top) + left;
  uint16_t x = 0;
  uint16_t rows_left = h;
  uint16_t sp = 0;

  // For a tightly packed opaque canvas we can reuse the pixels already written
  // as the LZW dictionary. One 32-bit entry packs the start (20 bits) and
  // length (12 bits) of a phrase. No second frame or extra tables are needed.
  const uint32_t pixels = static_cast<uint32_t>(w) * h;
  const bool direct = !has_transparent && stride == w * 2u && pixels <= (1u << 20) &&
                      reinterpret_cast<uintptr_t>(scratch) % alignof(uint32_t) == 0;
  auto *phrases = reinterpret_cast<uint32_t *>(scratch);
  uint32_t pos = 0, previous = 0;

  while (rows_left != 0) {
    // A code needs at most 12 bits. Refill two bytes at once when possible.
    if (bit_count < code_size) {
      if (in_end - in >= 2) {
        bits |= static_cast<uint32_t>(read16(in)) << bit_count;
        in += 2;
        bit_count += 16;
      } else {
        if (in == in_end || bit_count + 8 < code_size) return false;
        bits |= static_cast<uint32_t>(*in++) << bit_count;
        bit_count += 8;
      }
    }
    uint16_t code = bits & mask;
    bits >>= code_size;
    bit_count -= code_size;

    if (code == clear) {
      avail = clear + 2;
      code_size = min_code + 1;
      mask = static_cast<uint16_t>((1u << code_size) - 1);
      old = -1;
      continue;
    }
    if (code == end) break;
    if (direct) {
      if (code > avail || (old < 0 && code >= clear)) return false;
      // The next phrase is the previous one plus the first pixel of
      // this one. An immediate reference to it overlaps by one pixel.
      if (old >= 0 && avail < MAX_CODES) {
        phrases[avail++] = (previous << 12) | (pos - previous + 1);
        if ((avail & mask) == 0 && avail < MAX_CODES) {
          code_size++;
          mask = static_cast<uint16_t>((1u << code_size) - 1);
        }
      }
      old = code;
      previous = pos;
      if (code < clear) {
        if (code >= colors) return false;
        row[pos++] = palette[code];
      } else {
        const uint32_t phrase = phrases[code];
        uint32_t src = phrase >> 12;
        uint32_t n = phrase & 0xFFF;
        if (n > pixels - pos) return false;
        while (n-- != 0) row[pos++] = row[src++];
      }
      if (pos == pixels) return true;
      continue;
    }
    if (old < 0) {
      if (code >= clear) return false;
      first = static_cast<uint8_t>(code);
      stack[sp++] = first;
    } else {
      const uint16_t incoming = code;
      if (code > avail) return false;
      if (code == avail) {
        stack[sp++] = first;
        code = static_cast<uint16_t>(old);
      }
      while (code >= clear) {
        if (sp >= MAX_CODES - 1 || code >= avail) return false;
        stack[sp++] = suffix[code];
        code = prefix[code];
      }
      first = static_cast<uint8_t>(code);
      stack[sp++] = first;
      if (avail < MAX_CODES) {
        prefix[avail] = static_cast<uint16_t>(old);
        suffix[avail] = first;
        avail++;
        if ((avail & mask) == 0 && avail < MAX_CODES) {
          code_size++;
          mask = static_cast<uint16_t>((1u << code_size) - 1);
        }
      }
      code = incoming;
    }
    old = code;

    // Unwind the string onto the canvas.
    while (sp != 0 && rows_left != 0) {
      const uint8_t index = stack[--sp];
      if (index >= colors) return false;
      if (!has_transparent || index != transparent) row[x] = palette[index];
      if (++x == w) {
        x = 0;
        rows_left--;
        if (rows_left) row = reinterpret_cast<uint16_t *>(reinterpret_cast<uint8_t *>(row) + stride);
      }
    }
    sp = 0;
  }
  return rows_left == 0;
}
#endif

}  // namespace esphome::lvgl_media
