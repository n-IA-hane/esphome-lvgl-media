#include "clip_decoder.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

using esphome::lvgl_media::ClipDecoder;

int main(int argc, char **argv) {
  assert(argc == 2);
  std::ifstream input(argv[1], std::ios::binary);
  std::vector<uint8_t> data(std::istreambuf_iterator<char>(input), {});
  ClipDecoder decoder;
  assert(!decoder.open(data.data(), 13));
  assert(decoder.open(data.data(), data.size()));
  alignas(16) uint8_t scratch[ClipDecoder::SCRATCH_SIZE];
  for (size_t padding : {0, 4}) {
    size_t row = decoder.width() * 2, stride = row + padding;
    std::vector<uint8_t> bitmap(stride * decoder.height(), 0xaa);
    assert(!decoder.paint(0, bitmap.data(), row - 1, scratch));
    for (uint16_t entry = 0; entry < decoder.total_frames(); ++entry) {
      // The fixture holds the same image on the way out and back.
      assert(decoder.repeats_previous(entry) == (entry == 2 || entry == 5));
      if (padding || !decoder.repeats_previous(entry))
        assert(decoder.paint(entry, bitmap.data(), stride, scratch));
      for (size_t start = 0; start < bitmap.size(); start += stride) {
        std::fwrite(bitmap.data() + start, 1, row, stdout);
        for (size_t k = row; k < stride; ++k)
          assert(bitmap[start + k] == 0xaa);
      }
    }
    assert(!decoder.paint(decoder.total_frames(), bitmap.data(), stride, scratch));
    assert(decoder.paint(0, bitmap.data(), stride, scratch));
    data[14] = 0;
    data[15] = 0;
    data[16] = 0;
    data[17] = 0;
    assert(!decoder.paint(0, bitmap.data(), stride, scratch));
    input.clear();
    input.seekg(14);
    input.read(reinterpret_cast<char *>(data.data()+14), 4);
  }
}
