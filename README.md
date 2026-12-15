# LVGL Media for ESPHome

![n-IA-hane forces an oversized stack of animation frames into an ESP32 while Raven watches from the display. "Fit, damn you."](docs/images/lvgl-media-overview.png)

Play a GIF, a short video or a still image in an ESPHome LVGL layout. The build host prepares each clip and embeds it in flash. Playback works offline. An LVGL image holds the current frame while the player decodes the next one into the same canvas.

## Add a player

Start with a working ESPHome display and LVGL configuration. Put `scene.gif` next to the YAML file and merge the widget into the existing layout.

```yaml
external_components:
  - source: github://n-IA-hane/esphome-lvgl-media@dev
    components: [lvgl_media]

lvgl_media:
  - id: scene
    file: scene.gif
    resize: 240x240
    crop: circle

lvgl:
  widgets:
    - clip_player:
        id: player
        src: scene
        align: CENTER
        mode: loop
```

[The standalone display example](examples/clip.yaml) loads a local checkout. Supply your own GIF, check the board, pins, PSRAM and backlight settings and keep your usual connectivity and recovery configuration on deployed devices. The example only sets up the display.

The component uses ESPHome's LVGL widget registry. Configuration and source generation were checked with ESPHome 2026.12.0b4. Use Pillow on the build host. For MP4 input also install FFmpeg with `-fps_mode` support and `ffprobe` in the same environment that runs ESPHome, including inside containers.

## Choose a format

| `encoding` | Input | Playback |
| --- | --- | --- |
| `lgif` (default) | GIF, animated WebP, APNG, still images | LZW-compressed RGB565 palettes and changed rectangles |
| `mjpeg` | Constant-rate MP4 or a single still image | Independent baseline JPEG frames in an indexed LJP1 clip |

MJPEG targets ESP32 with ESP-IDF. ESP32-S3 uses the SIMD block decoder in
`espressif/esp_new_jpeg` 1.0.2. ESP32-P4 can decode 4:2:0 JPEG frames directly
into the LVGL canvas with its hardware peripheral. Both platforms use the same
clip format. The build includes only the selected formats and omits audio.

### ESP32-P4 and video calls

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

Sharing the decoder and stopping an animation are separate decisions. For a
custom interface, call `lvgl.clip_player.stop` when leaving the avatar page
and `lvgl.clip_player.play` on return. A lazy player releases its canvas and
compressed input buffer on stop. Pause keeps the last image on screen.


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

## Reuse a converted clip

Replace `file` and conversion options with `preencoded` to embed an existing LJP1 or LGIF stream. This skips FFmpeg and preserves the exact stored frame order, geometry and timing.

```yaml
lvgl_media:
  - id: scene
    preencoded: scene.ljp
    encoding: mjpeg
```

Both `file` and `preencoded` accept a local path or an HTTP(S) URL. ESPHome downloads remote files into its build cache. Prefer trusted HTTPS sources pinned to a revision and set `sha256` to the quoted 64-character hexadecimal digest of the input file. A mismatch fails configuration. Use a URL ending in `.mp4` before the query string for video conversion. An LJP1 clip is a component-specific stream, so ordinary MP4 or MJPEG files belong in the conversion workflow.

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
avatar needs 320,000 bytes for the canvas and one staging buffer as large as
the clip's largest compressed JPEG. The player reuses both across frames.

Software decoders share a scratch buffer that grows to the largest decoded format. LGIF uses 16 KiB. MJPEG reserves up to 16 rows of RGB565 plus alignment. Budget separately for the JPEG library, LVGL display buffers, the rest of the application and OTA space. The generation log reports compressed clip sizes. Actual frame rate depends on the processor, display bus and other workloads.

## Frame timing and memory traffic

When LVGL supplies a packed, 16-byte aligned RGB565 canvas, the JPEG decoder
writes complete blocks directly into that canvas. A partial last block or
a padded or unaligned destination uses the shared scratch buffer. With
16-row JPEG blocks at 360×360, 22 blocks fit directly. Only the final eight
rows need a copy. At 240×240 all 15 blocks fit.

The timer accounts for decoding time and small delays in the previous LVGL
tick. After a long stall it resumes at the current frame instead of rushing
through missed deadlines. No frames are skipped to catch up.

On a Waveshare S3 Touch LCD 1.85C Box V2 running a 360×360 Raven animation,
we compared two runs per method, 80 timed frame updates per method. Mean
decode and copy time went from 27.06 to 22.46 ms. Mean LVGL refresh time
was 47.04 and 46.82 ms respectively. All 41 frame CRCs matched in separate
validation passes. These are elapsed times on one device with the display
awake. They do not measure total CPU utilization, battery life or panel latency.

### P4 decoder comparison

On a Waveshare P4 Touch (rev. 1.3, 360 MHz), we replayed the same first 16
frames of Raven at 400×400 twice per decoder. The old LGIF encoder used
256 colors and tolerance 8. MJPEG used quality 85. Both read compressed data
from flash and produced RGB565 in PSRAM. Compression and color fidelity differ.

| Decoder | Mean CPU time charged to the calling task | Mean elapsed time |
| --- | ---: | ---: |
| Previous LVGL GIF player | 27.44 ms | 41.30 ms |
| MJPEG software | 41.72 ms | 64.13 ms |
| MJPEG hardware | 1.50 ms | 3.76 ms |

FreeRTOS runtime statistics used the ESP timer. We measured 16 empty iterations
and subtracted the 15.6 µs mean measurement overhead from task time. Elapsed
time includes waiting for the peripheral. Both columns exclude LVGL refresh
and panel transfer. These results apply to the P4 and this particular clip.
A small GIF with few changed pixels can be much cheaper.

## Check locally

Run `python tests/check_media.py` with ESPHome, Pillow and a C++17 compiler available. The tests generate small fixtures, compare decoded RGB565 pixels, check crop, frame scheduling and stream validation and run ESPHome source generation for each decoder selection. They do not build firmware or measure device playback.
