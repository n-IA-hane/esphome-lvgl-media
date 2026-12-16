// From https://github.com/n-IA-hane/esphome-lvgl-media
// If my work has helped you, please consider a donation.
// Your support helps me maintain this project and build new ones.
// https://github.com/sponsors/n-IA-hane

#include "clip_player.h"
#include "clip_timing.h"

#ifdef USE_LVGL

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

// lv_image_cache_drop() tells LVGL that the pixels behind an image source
// changed. LVGL's own widgets use it, but 9.x only declares it here.
#include <lvgl_private.h>

namespace esphome::lvgl_media {

static const char *const TAG = "lvgl_media";

// LVGL serializes paints. Keep one buffer large enough for the largest active format.
static uint8_t *scratch(size_t required) {
  static uint8_t *buffer = nullptr;
  static size_t capacity = 0;
  if (required > capacity) {
    RAMAllocator<uint8_t> allocator;
    auto *next = allocator.allocate(required);
    if (!next) return nullptr;
    if (buffer) allocator.deallocate(buffer, capacity);
    buffer = next;
    capacity = required;
  }
  return buffer;
}

ClipPlayer::~ClipPlayer() { this->release_(); }

void ClipPlayer::set_obj(lv_obj_t *lv_obj) {
  LvCompound::set_obj(lv_obj);
  lv_obj_add_event_cb(lv_obj, delete_cb, LV_EVENT_DELETE, this);
}

void ClipPlayer::delete_cb(lv_event_t *event) {
  auto *self = static_cast<ClipPlayer *>(lv_event_get_user_data(event));
  self->release_();
  self->obj = nullptr;
  self->src_ = nullptr;
}

void ClipPlayer::release_() {
  this->decoder_ = ClipDecoder();
  this->entry_ = 0;
  this->frame_valid_ = false;
  if (this->timer_ != nullptr) {
    lv_timer_delete(this->timer_);
    this->timer_ = nullptr;
  }
  if (this->canvas_ != nullptr) {
    lv_image_cache_drop(this->canvas_);
#ifdef USE_LVGL_MEDIA_P4_JPEG
    if (this->jpeg_.owns(this->canvas_))
      this->jpeg_.release();
    else
#endif
      lv_draw_buf_destroy(this->canvas_);
    this->canvas_ = nullptr;
  }
}

void ClipPlayer::set_src(const MediaClip *animation) {
  if (this->obj == nullptr) return;
  ClipDecoder next;
  if (animation == nullptr || !next.open(animation->data, animation->size)) {
    ESP_LOGE(TAG, "Not a valid animation");
    return;
  }
  this->src_ = animation;
  this->cycles_ = 0;
  this->finished_ = false;
  this->warned_ = false;
  if (this->lazy_ && !this->playing_ && this->canvas_ == nullptr) return;

  auto format = LV_COLOR_FORMAT_RGB565;
#if defined(USE_LVGL_MEDIA_MJPEG) && defined(CONFIG_IDF_TARGET_ESP32S3) && LV_DRAW_SW_SUPPORT_RGB565_SWAPPED
  // Ask the S3 JPEG converter for the display byte order so LVGL can copy
  // opaque rows directly. GIF deltas continue to use native RGB565.
  if (next.is_mjpeg() && lv_display_get_color_format(lv_obj_get_display(this->obj)) == LV_COLOR_FORMAT_RGB565_SWAPPED)
    format = LV_COLOR_FORMAT_RGB565_SWAPPED;
#endif
  // Pause any old timer before changing source or releasing the canvas.
  if (this->timer_ != nullptr) lv_timer_pause(this->timer_);
  if (this->canvas_ == nullptr || this->canvas_->header.cf != format ||
#ifdef USE_LVGL_MEDIA_P4_JPEG
      (next.is_mjpeg() && animation->data != this->decoder_.data()) ||
      next.is_mjpeg() != this->decoder_.is_mjpeg() ||
#endif
      next.width() != this->decoder_.width() || next.height() != this->decoder_.height()) {
    if (this->canvas_ != nullptr) {
      lv_image_set_src(this->obj, nullptr);
      this->release_();
    }
#ifdef USE_LVGL_MEDIA_P4_JPEG
    this->canvas_ = this->jpeg_.create(next);
    if (!this->canvas_)
#endif
      this->canvas_ = lv_draw_buf_create(next.width(), next.height(), format, LV_STRIDE_AUTO);
    if (this->canvas_ == nullptr) {
      ESP_LOGE(TAG, "No memory for a %ux%u animation", next.width(), next.height());
      this->playing_ = false;
      return;
    }
  }
  this->decoder_ = next;
  if (this->timer_ == nullptr) this->timer_ = lv_timer_create(timer_cb, 1000, this);
  if (this->timer_ == nullptr || !this->show_(0)) {
    ESP_LOGE(TAG, "Cannot start clip");
    this->playing_ = false;
    lv_image_set_src(this->obj, nullptr);
    this->release_();
    return;
  }
  lv_image_set_src(this->obj, this->canvas_);
  this->schedule_(0);
}

void ClipPlayer::set_speed(float speed) {
  if (!(speed > 0.0f)) return;
  this->speed_ = speed;
  if (this->timer_ != nullptr && this->decoder_.is_open()) this->schedule_(this->entry_);
}

void ClipPlayer::set_mode(ClipMode mode) { this->mode_ = mode; }

void ClipPlayer::play() {
  // Playing an animation that already ran to its end starts it again.
  if (this->finished_ || !this->frame_valid_) {
    this->restart();
    return;
  }
  this->playing_ = true;
  if (this->timer_ != nullptr && this->decoder_.is_open()) this->schedule_(this->entry_);
}

void ClipPlayer::pause() {
  this->playing_ = false;
  if (this->timer_ != nullptr) lv_timer_pause(this->timer_);
}

void ClipPlayer::stop() {
  this->pause();
  this->cycles_ = 0;
  this->finished_ = false;
  if (this->lazy_) {
    if (this->canvas_ != nullptr) lv_image_set_src(this->obj, nullptr);
    this->release_();
    return;
  }
  if (this->decoder_.is_open() && (!this->frame_valid_ || this->entry_ != 0)) this->show_(0);
}

void ClipPlayer::restart() {
  this->cycles_ = 0;
  this->finished_ = false;
  this->playing_ = true;
  if (!this->decoder_.is_open()) {
    if (this->src_ != nullptr) this->set_src(this->src_);
    return;
  }
  // A finite ping-pong cycle already ended on frame zero. Restart its
  // timer without decoding or invalidating an identical full canvas.
  if (this->decoder_.is_open() && ((this->frame_valid_ && this->entry_ == 0) || this->show_(0))) this->schedule_(0);
}

void ClipPlayer::schedule_(uint16_t entry, uint32_t elapsed, uint32_t late) {
  auto period = static_cast<uint32_t>(this->decoder_.delay_ms(entry) / this->speed_);
  // Rests are plain times chosen by the user, so the speed does not stretch them.
  if (entry == 0 && this->cycles_ != 0) period += this->start_delay_;
  if (entry == this->decoder_.forward_frames() - 1) period += this->end_delay_;
  const auto wait = frame_wait_ms(period, elapsed, late);
  lv_timer_set_period(this->timer_, wait);
  // A single picture has nothing to step to, so its timer never needs to run.
  if (this->playing_ && this->decoder_.total_frames() > 1) {
    lv_timer_resume(this->timer_);
    lv_timer_reset(this->timer_);
    this->next_tick_ = lv_tick_get() + wait;
  } else {
    lv_timer_pause(this->timer_);
  }
}

bool ClipPlayer::show_(uint16_t entry) {
  this->frame_valid_ = false;
  if (!this->canvas_) return false;
  const uint32_t start = micros();
#ifdef USE_LVGL_MEDIA_P4_JPEG
  if (!this->jpeg_.owns(this->canvas_) || !this->jpeg_.paint(this->decoder_, entry))
#endif
  {
    uint8_t *tables = scratch(this->decoder_.scratch_size());
    if (tables == nullptr) {
      ESP_LOGE(TAG, "No memory for the decoder");
      this->pause();
      return false;
    }
    if (!this->decoder_.paint(entry, this->canvas_->data, this->canvas_->header.stride, tables,
                              this->canvas_->header.cf == LV_COLOR_FORMAT_RGB565_SWAPPED)) {
      ESP_LOGE(TAG, "Frame %u is damaged; stopping", entry);
      this->pause();
      return false;
    }
  }
  ESP_LOGV(TAG, "Frame %u painted in %u us", entry, static_cast<unsigned>(micros() - start));
  this->entry_ = entry;
  this->frame_valid_ = true;
  lv_draw_buf_flush_cache(this->canvas_, nullptr);
  lv_image_cache_drop(this->canvas_);
  lv_obj_invalidate(this->obj);
  return true;
}

void ClipPlayer::timer_cb(lv_timer_t *timer) { static_cast<ClipPlayer *>(lv_timer_get_user_data(timer))->tick_(); }

void ClipPlayer::tick_() {
  if (this->obj == nullptr || !this->decoder_.is_open()) return;
  // A hidden animation keeps its place and costs nothing until it is shown again.
  if (!this->play_hidden_ && !lv_obj_is_visible(this->obj)) return;

  const uint16_t forward = this->decoder_.forward_frames();
  // Frames past the forward pass are the walk back. Once started it has to be
  // finished, because each of its frames only makes sense after the one before.
  const bool walking_back = this->entry_ >= forward;
  const bool ping_pong = this->mode_ == CLIP_MODE_PING_PONG && (forward == 2 || this->decoder_.has_reverse());
  if (this->mode_ == CLIP_MODE_PING_PONG && !ping_pong && !this->warned_) {
    // Said once, at the point where the walk back would have started.
    this->warned_ = true;
    ESP_LOGW(TAG, "This animation was built without its walk back (ping_pong: true); it loops instead");
  }
  const uint16_t last = (ping_pong || walking_back) ? this->decoder_.total_frames() - 1 : forward - 1;

  const uint32_t started = lv_tick_get();
  const uint32_t late = started - this->next_tick_;
  if (this->entry_ < last) {
    const uint16_t next = this->entry_ + 1;
    if (this->frame_valid_ && this->decoder_.repeats_previous(next)) {
      this->entry_ = next;
    } else if (!this->show_(next)) {
      return;
    }
    this->schedule_(next, lv_tick_get() - started, late);
    return;
  }

  // One cycle is complete.
  this->cycles_++;
  const bool done = this->mode_ == CLIP_MODE_ONCE || (this->repeat_count_ != 0 && this->cycles_ >= this->repeat_count_);
  if (done) {
    // A ping-pong comes to rest where it started; the other modes on the last frame.
    if (walking_back || ping_pong) this->show_(0);
    this->pause();
    this->finished_ = true;
    lv_obj_send_event(this->obj, LV_EVENT_READY, nullptr);
    return;
  }
  if (this->show_(0)) this->schedule_(0, lv_tick_get() - started, late);
}

}  // namespace esphome::lvgl_media

#endif  // USE_LVGL
