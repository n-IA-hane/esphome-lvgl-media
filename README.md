# LVGL Media for ESPHome

![A skeletal engineer pushes a stack of animation frames into an ESP32 display as the portrait glitches into view, muttering “FIT, DAMN YOU.”](docs/images/lvgl-media-overview.png)

**It all started with two skeletons that wouldn’t fit inside an ESP32.**

Whatever you’re trying to bring to life, LVGL Media plays smooth, accelerated MJPEG animations on your ESPHome display while leaving CPU time for the rest of your project. [Try the demo](#play-your-first-mjpeg-clip-with-standard-esphome) with standard ESPHome. Once flashed, it plays offline.

- **ESP32-P4** uses its dedicated JPEG peripheral. A **400×400** clip played at **10 fps** on a Waveshare P4 Touch. Hardware decoding used **94.5% less CPU time per frame** than GIF playback through LGIF in the test below.
- **ESP32-S3** uses the CPU’s SIMD instructions to convert groups of pixels together. A **360×360** clip averaged **7.95 fps** on a Waveshare S3 LCD V2 with a target of 8 fps.

## How much CPU and flash does playback use?

LVGL Media supports two playback formats. **MJPEG** works well for detailed
animation with movement across the frame. **LGIF** is the default for GIF,
animated WebP, APNG and PNG sequences. It stores a color palette and can
update just the rectangle that changed, which makes it useful for small
animated icons.

### CPU time on ESP32-P4

We decoded the same 16 source frames twice per decoder at 400×400.

| Playback | CPU per frame | Elapsed per frame | One core at 10 fps¹ |
| --- | ---: | ---: | ---: |
| **MJPEG hardware** | **1.50 ms** | **3.76 ms** | **1.5%** |
| GIF via LGIF | 27.44 ms | 41.30 ms | 27.4% |
| MJPEG software | 41.72 ms | 64.13 ms | 41.7% |

¹ Estimated share of one core during continuous playback, using the measured CPU time × 10 frames per second. Elapsed time includes waiting for the decoder. All columns exclude LVGL redraws and display transfers. [How we measured](#how-we-measured).

At 10 fps, hardware MJPEG would free up about **259 ms of CPU time every second** compared with LGIF on this clip. That leaves more time for audio and touch input. A little extra idle time could help your battery, too.

### Flash for the same 16 frames

| How the frames are stored | Image data in firmware |
| --- | ---: |
| Separate PNG files converted to opaque RGB565 by ESPHome | 5,120,000 bytes |
| LGIF | 873,761 bytes |
| **MJPEG** | **490,402 bytes** |

For separate ESPHome images, each 400×400 PNG becomes 320,000 bytes of
ready-to-draw pixels at build time. The device skips PNG decoding and LVGL
still draws each frame. We did not time that drawing step. Pass the same
PNG files to LVGL Media with `frames` to pack them into one LGIF clip.

MJPEG used **90.4% less flash** than the separate RGB565 images here.
The sizes cover image data, including clip headers and indexes, and exclude
player code. Actual savings depend on the artwork and compression settings.

## Play your first MJPEG clip with standard ESPHome

For **stable release 2026.12.1**, use ESPHome 2026.12.0 as the reference builder.
Use this YAML in **ESPHome Device Builder in Home Assistant** or with the
ESPHome CLI. Start with an ESP32-S3 or ESP32-P4 running ESP-IDF and a working
LVGL display. No extra software or local media files are needed.

Merge the following into your configuration. If you already have an
`lvgl:` section, add the `clip_player` widget to an existing page.
During the build, ESPHome downloads [orbit.ljp](examples/orbit.ljp) and
verifies its checksum. After flashing, two lights circle the center of the
display in a 160×160 loop.

![Orbit preview: two lights circle a play symbol.](docs/images/orbit.gif)

```yaml
external_components:
  - source: github://n-IA-hane/esphome-lvgl-media@main
    components: [lvgl_media]

lvgl_media:
  - id: scene
    preencoded: https://raw.githubusercontent.com/n-IA-hane/esphome-lvgl-media/main/examples/orbit.ljp
    encoding: mjpeg
    # Optional. Verify that the downloaded clip matches this exact file.
    sha256: "a8ef6aaacb67762ac085875683123a6a9fde5712a7294bcb271820593fb229ae"

lvgl:
  widgets:
    - clip_player:
        id: player
        src: scene
        align: CENTER
        mode: loop
```

## Bring your own animation

| What you have | What to use | Extra build tools |
| --- | --- | --- |
| A ready-made `.ljp` or `.lgif` clip | [`preencoded`](#reuse-a-converted-clip) with the matching encoding | None |
| A GIF, animated WebP, APNG or still image | `file` | None |
| A sequence of PNG files | `frames` and `frame_duration` | None |
| An MP4 to convert during the build | [`file` with `encoding: mjpeg`](#convert-an-mp4-during-the-build) | FFmpeg and ffprobe |

For a GIF, place `scene.gif` next to your device YAML and replace just the
`lvgl_media:` section above. The widget stays the same.

```yaml
lvgl_media:
  - id: scene
    file: scene.gif
    resize: 160x160
    crop: circle
```

The [standalone S3 display example](examples/clip.yaml) loads a local checkout.
Check the pins and backlight settings before flashing it.

## Choose a format

| `encoding` | Input | Playback |
| --- | --- | --- |
| `lgif` (default) | GIF, animated WebP, APNG, still images | LZW-compressed RGB565 palettes and changed rectangles |
| `mjpeg` | Constant-rate MP4 or a single still image | Independent baseline JPEG frames in an indexed LJP1 clip |

MJPEG targets ESP32 with ESP-IDF. ESP32-S3 uses the SIMD block decoder in
`espressif/esp_new_jpeg` 1.0.2. On displays using swapped RGB565, the S3
decoder writes pixels in display order. LVGL can copy opaque rows directly
without swapping each pair of bytes again.

On the Waveshare S3 LCD V2, playing the same 360×360 animation at 8 fps
reduced the share of core 1 cycles outside idle wait from **59.75% to 52.75%**.
These are whole-core medians from five 4.7-second hardware counter samples
during motion. Core 0 stayed close to 45% in both runs.

ESP32-P4 can decode 4:2:0 JPEG frames directly
into the LVGL canvas with its hardware peripheral. Both platforms use the same
clip format. The build includes only the selected formats and omits audio.

### Hardware JPEG decoding on ESP32-P4

Hardware decoding is automatic. A standalone player opens one decoder for
the application. With the [P4 JPEG video renderer](https://github.com/n-IA-hane/esphome-video-renderer),
the player borrows its decoder between sessions. A video session has priority
from preparation until the receive worker releases its last frame. Older
renderers without sharing support, an unavailable decoder, unsupported JPEG
sampling or a failed hardware transaction select the software path.

For MJPEG `file` inputs the build converts P4 frames to BT.601 video levels
before JPEG compression. The P4 display engine expands that range during
decode. S3 retains full range. A `preencoded` clip is embedded unchanged,
so prepare separate P4 clips for matching shadows and highlights. If a P4
clip falls back to software, its contrast can look lower until hardware
decoding resumes.

To stop background playback, call `lvgl.clip_player.stop` when leaving
the LVGL page and `lvgl.clip_player.play` on return. A lazy player releases its canvas and
compressed input buffer on stop. Pause keeps the last image on screen.

## Convert an MP4 during the build

Only direct MP4 input requires **FFmpeg** with `-fps_mode` support and
**ffprobe**. They run on the computer or inside the container that builds
your firmware. If your build environment lacks these tools, use a
[preencoded clip](#reuse-a-converted-clip) or a GIF instead.

Place a constant-frame-rate `scene.mp4` next to your YAML and replace the
`lvgl_media:` section of the first example. This crops the video for a
round display.

```yaml
lvgl_media:
  - id: scene
    file: scene.mp4
    encoding: mjpeg
    resize: 240x240
    fps: 8
    quality: 75
    crop:
      shape: circle
      zoom: 1.15
      center_x: 50%
      center_y: 46%
```

- With just `resize`, the full picture is stretched to fit. Add `crop: rect` to fill the rectangle while preserving proportions. `square` and `circle` require equal sides. A circle paints the corners black before compression. The canvas remains square.
- `crop` requires `resize`. The expanded form accepts `zoom` from 1 to 16. The center defaults to 50% on both axes and the crop stays within the source.
- MJPEG requires both sides to be multiples of 8 between 8 and 512. The default is 8 fps and quality 75. Use 1 to 60 fps up to the source frame rate and quality 1 to 100. For MP4, `return_frames` appends a list of zero-based source frame indices before sampling. `blend_frames` blends the last part of the original video toward its first frame.
- LGIF keeps source timing by default. `fps` limits the frame rate while retaining long holds. For still sequences use `frames: [first.png, second.png]` and `frame_duration: 125ms` in place of `file`. `frame_duration` also overrides animated image timing. Palette controls include `colors` (2 to 256), `dither`, `background_color`, `dark_cleanup` and `tolerance` (0 to 64 per channel). Use `palette_files` to derive a shared palette for equal-sized stills without dithering.

For a square screen, set `crop: square`. On the P4, try `resize: 400x400` and `fps: 10` with a source that runs at 10 fps or faster.

## Reuse a converted clip

Replace `file` and conversion options with `preencoded` to embed an existing LJP1 or LGIF stream. This skips FFmpeg and preserves the exact stored frame order, geometry and timing.

```yaml
lvgl_media:
  - id: scene
    preencoded: scene.ljp
    encoding: mjpeg
```

Both `file` and `preencoded` accept a local path or an HTTP(S) URL. ESPHome downloads remote files into its build cache. Prefer trusted HTTPS sources pinned to a revision. The optional `sha256` field accepts the file’s 64-character hexadecimal digest in quotes. If supplied, a mismatch stops configuration. Use a URL ending in `.mp4` before the query string for video conversion. An LJP1 clip is a component-specific stream, so ordinary MP4 or MJPEG files belong in the conversion workflow.

## Control playback

```yaml
# Inside an automation's then list
- lvgl.clip_player.update:
    id: player
    src: scene
    speed: 1.5
    mode: once
- lvgl.clip_player.play: player
```

- Modes are `loop`, `once` and `ping_pong`. For a back-and-forth clip, specify the mode on the widget or set `ping_pong: true` on a source that might switch modes later. Preencoded clips with more than two frames need reverse entries for this mode.
- `speed` ranges from 0.05 to 20. `repeat_count` accepts 1 to 65535 or `forever`. `start_delay` adds time on the first frame of subsequent cycles. `end_delay` adds time on the last forward frame. Hidden players skip decoding by default. Set `play_hidden: true` to keep advancing.
- `pause` freezes the current frame. `play` resumes, `restart` starts from frame zero and `stop` normally shows frame zero. Use the same action syntax as `lvgl.clip_player.play: player`.
- Changing `src` resets playback to frame zero and preserves the playing or paused state. In a lambda, compare `id(player).get_src() == id(scene)` to avoid resetting a clip already on screen.

## RAM and flash

A player needs roughly `width × height × 2` bytes for its RGB565 canvas. A 240×240 canvas takes 115,200 bytes and a 360×360 canvas takes 259,200 bytes, before alignment and LVGL overhead. Reuse a player across states when possible. For several pages, use `lazy: true` with `auto_start: false` to delay allocation until playback. In lazy mode `stop` clears the image and releases the canvas and timer while retaining the source. Hiding or pausing retains the canvas.

On P4, round each canvas dimension up to a multiple of 16 for DMA. A 400×400
clip needs 320,000 bytes for the canvas and one staging buffer as large as
the clip's largest compressed JPEG. The player reuses both across frames.

Software decoders share a scratch buffer that grows to the largest decoded format. LGIF uses 16 KiB. MJPEG reserves up to 16 rows of RGB565 plus alignment. Budget separately for the JPEG library, LVGL display buffers, the rest of the application and OTA space. The generation log reports compressed clip sizes. Actual frame rate depends on the processor, display bus and other workloads.

## Frame timing and memory traffic

On the software path, when LVGL supplies a packed, 16-byte aligned RGB565 canvas, the JPEG decoder
writes complete blocks directly into that canvas. A partial last block or
a padded or unaligned destination uses the shared scratch buffer. With
16-row JPEG blocks at 360×360, 22 blocks fit directly. Only the final eight
rows need a copy. At 240×240 all 15 blocks fit.

The timer accounts for decoding time and small delays in the previous LVGL
tick. After a long stall it resumes at the current frame instead of rushing
through missed deadlines. No frames are skipped to catch up.

## How we measured

### ESP32-S3

On a Waveshare S3 Touch LCD 1.85C Box V2 running a 360×360 animation,
we compared two runs per method, 80 timed frame updates per method. Mean
decode and copy time went from 27.06 to 22.46 ms. Mean LVGL refresh time
was 47.04 and 46.82 ms respectively. All 41 frame CRCs matched in separate
validation passes. These are elapsed times on one device with the display
awake. They do not measure total CPU utilization, battery life or panel latency.

In two more runs with timer compensation, the 41-frame animation averaged
125.82 ms between frame updates across 80 intervals. We verified SIMD
instructions in the firmware’s YUV420 to RGB565 conversion routine.
We did not measure S3 task CPU time against GIF.

### ESP32-P4

With the 10 fps clip, LVGL drew 52 frames in each steady playback cycle.
The first and last draws were 5,109 and 5,102 ms apart in two runs.
That gives 9.98 and 10.00 fps across 51 intervals. This measures LVGL
draws on the device. It does not measure optical panel refresh.

For the separate CPU comparison, we replayed the same first 16 frames of
a 400×400 clip encoded at 8 fps twice per decoder on a Waveshare P4 Touch
(rev. 1.3, 360 MHz). The LGIF timing comes from the standalone
[`lvgl_gif` decoder](https://github.com/n-IA-hane/esphome-lvgl-gif). We verified
that LVGL Media encoded the same frames into a byte-identical LGIF clip using
256 colors and tolerance 8. MJPEG used quality 85. Both decoders produced
RGB565 in PSRAM. Compression and color fidelity differ.

FreeRTOS runtime statistics used the ESP timer. We measured 16 empty iterations
and subtracted the 15.6 µs mean measurement overhead from task time. Elapsed
time includes waiting for the peripheral. These measurements apply to the P4 and this particular clip.

## Check locally

Use ESPHome 2026.12.0 with Pillow for source generation. To run the developer tests, use `python tests/check_media.py` with ESPHome and a C++17 compiler available. The tests generate small fixtures, compare decoded RGB565 pixels, check crop, frame scheduling and stream validation and run ESPHome source generation for each decoder selection. They do not build firmware or measure device playback.
