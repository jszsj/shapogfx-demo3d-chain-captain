# Working in this project (for coding agents)

A ShapoGFX **demo3d** build (the official four-scene 3D demo of
[sgfx-examples](https://github.com/shapoco/sgfx-examples): plant by the window,
snowy mountain, nightmare city, arowana tank) for the **M5Stack Chain Captain**
(C160: ESP32-S3, 240x240 JD9853 panel on SPI, no touch, three buttons A/B/C on
GPIO1/4/5, 8 MB OCT PSRAM, 16 MB flash, PMIC M5PM1 + IO expander M5IOE1), ESP-IDF
5.5 (built with 5.5.4). The board layer is adapted from `starter/m5cores3` of
sgfx-examples; the application in `app/` is demo3d's, with one addition: a press
of any button goes to the next scene (the board has no touch panel). Requires
custom shaders (`CONFIG_SHAPOGFX3D_SHADER=y` / `SHAPOGFX3D_SHADER 1`).

The firmware is built in the cloud by GitHub Actions (`.github/workflows/build.yml`,
`espressif/idf:v5.5.4` container, artifact `firmware` with `merged.bin`) and can
also be built locally with `./build.sh`.

Read `$SHAPOGFX_PATH/AGENTS.md` first: what the library can and cannot do, where its
documentation is, and recipes. `SHAPOGFX_PATH` must point at a clone of
https://github.com/shapoco/shapo-gfx.

## Layout

| Path | What | Edit? |
|---|---|---|
| `app/` | The application: everything that is drawn. ShapoGFX and standard C++ only. Every `.cpp` here is built for the board and for the preview. | **Yes, this is the work** |
| `app/app.hpp` | The three entry points (`setup`, `update`, `draw`) and what the app may ask of the platform | Extend as needed |
| `app/config.hpp` | `DRAW_CORES` and `STRIP_ROWS` | To tune |
| `main/main.cpp` | Entry point on the board. Board-only services (Wi-Fi, HTTP, time, sensors) start here. | When the app needs such services |
| `host/main.cpp` | Entry point of the preview on the PC | When `app.hpp` gains platform functions or inputs |
| `components/board/` | Panel output, buttons, serial console, frame loop | No |
| `sdkconfig.defaults`, `host/CMakeLists.txt` | Build options, kept in step with each other | For ShapoGFX options |

## Loop

1. Write the application in `app/`.
2. `./preview.sh -t 5 out.png` builds it for the PC and writes the frame at 5 seconds.
   **Open the PNG and look at it.** `./preview.sh -n 4 -i 2 out.png` writes four frames
   2 seconds apart (`-g 2` puts them on one sheet, two per row; `-a` makes one animated PNG); `-p X,Y` holds a touch down, `-b LA` buttons; `-c 2026-12-19T21:00` sets the clock. `-z WxH` sets another screen size, `-x 'LINE'` sends a line to `app::hooks.command`, `-o X,Y` is a mouse hovering.
   Repeat until the picture is right. When the screen depends on data (weather, sensor
   values), add options to `host/main.cpp` that feed sample data, and look at each case.
3. `./build.sh` builds the firmware (ESP-IDF from `$IDF_PATH`, default `~/esp/esp-idf`).
   Use the script, not plain `idf.py build`: it reconfigures first, without which a
   newly added source file is silently left out.
4. `./run.sh [PORT]` flashes, `./monitor.sh [PORT]` shows the log: frames per second
   and the time per frame every 5 seconds, plus what the app prints.

If no board is attached, stop after step 3 and say that the firmware was built but
not run.

The preview does not show what fails on the board alone: memory that does not fit or
lands in the wrong place (see "Things that go wrong" below), the frame rate, stack
overflows. After the first run on the board read the log: the `board:` lines say
what was allocated where and how much internal RAM is left.

## Rules of the application code

- `app::update()` runs once per frame; `app::draw()` runs once per **strip** (12 times
  per frame with 20 rows), each time clipped to other rows. Compute in `update()`,
  only read in `draw()`. Drawing calls take screen coordinates.
  Whatever `draw()` does costs once per strip: skip groups of calls whose bounding
  box misses the rows `[y, y + rows)`, and draw a panel that rarely changes (text,
  icons, translucent boxes) into an off-screen `ARGB4444` surface when it changes,
  then `drawImage()` that in `draw()`. Clear such a surface to the panel's color with
  alpha 0, not to `TRANSPARENT`, or its translucent parts come out darkened
  (`$SHAPOGFX_PATH/docsrc/gfx2d/surface.rst`, "Caching a translucent overlay").
- No `malloc` / `new` per frame. Take memory once in `app::setup()` with
  `platform::alloc()`: `Memory::FAST` for renderer arenas, `Memory::LARGE` for big
  buffers (off-screen surfaces, decoded pictures).
  Internal RAM is the scarce one on the ESP32-S3, and everything fast has to share
  it: the build (`idf.py size`) leaves 250 KB of the
  chip's 342 KB of data RAM to the heap, and before `setup()` runs the main task's
  stack (16 KB), the strip buffers (25.6 KB with one drawing core, 51.2 KB with two,
  at 20 rows), a 2D arena per drawing core (16 KB of scratch and its state) and M5Unified have come out of it,
  with two cores also the second task's stack (16 KB). Measured with this starter
  (one drawing core, 2026-12-19): 207 KB free once the sample has taken its 48 KB
  arena, so about 255 KB when `setup()` runs. The log prints it (`internal RAM free`)
  when the frame loop starts; read it before planning big arenas. For scale: ShapoGFX's
  grassland3d example had about 35 KB left on this board with two renderer arenas of
  96 KB and four strip buffers of 10 KB in internal RAM (measured there).
  The PSRAM (8 MB) is a quad SPI one behind a 64 KB data cache, and slow for anything
  read or written all over every frame: in ShapoGFX 1.26.0's `example/m5common` (measured
  there on this board) sorting 1100 triangles took 12 ms with the renderer arena in
  PSRAM and 0.4 ms with it in internal RAM. So renderer arenas go to `Memory::FAST`,
  sized by what the scene needs (`Stats`, see `app/app.cpp`), and `Memory::LARGE` is
  for what is read in order or seldom (pictures, tables). `platform::alloc()` falls
  back to the other kind when one is full: check the `board: ... bytes in ...` lines
  of the log for where each block went.
- Keep `app/` free of ESP-IDF and M5 headers, or the preview stops building. What the
  app needs from the board (weather data, sensor values, settings) goes through
  functions declared in `app.hpp`: the app declares e.g.
  `void app::setWeather(const Weather &)`, `main/` calls it from a task when new data
  arrived, and `host/main.cpp` calls it with sample data so that the preview shows the
  same screens. Copy the data under a lock or swap a pointer; `draw()` may be running.
- Wall-clock time: `platform::localTime()`, not `std::time()`. It is false until the
  clock is set, so draw something sensible for that case. On the board, `main/` sets the
  clock (SNTP or the RTC) and the time zone (`setenv("TZ", "JST-9", 1); tzset();`); in
  the preview, `-c` chooses the moment.
- Board services start in `startServices()` of `main/main.cpp`, which runs after the
  board is up (`board::run()` never returns, so code after it never runs).
- Assets are converted at build time with the tools in `$SHAPOGFX_PATH/bin`
  (`img2cpp`, `gltf2cpp`, `svg2cpp`). Put sources and a script that regenerates the
  headers in `assets/`, and the generated files in `app/gen/`. A generated header
  defines its data (`static const`): include each from exactly one `.cpp`
  (an `assets.cpp` that exposes pointers), or the data is in flash once per includer.
- Both builds compile every `.cpp` directly in `app/` (not in subdirectories), so
  generated headers in `app/gen/` are only compiled where they are included.
- Fonts: `$SHAPOGFX_PATH/bin/font2cpp --size 18 --size 32 --name Jp --chars-from
  'app/*.cpp' Font.ttf app/gen/font_jp.hpp` converts a TTF for exactly the characters
  the sources contain (plus ASCII); include the header wherever text is drawn and
  `g.setFont(&fonts::Jp32)`. It needs Node.js (it runs `lv_font_conv` through `npx`).
  Run it again when the strings change; text that arrives at run time needs its
  characters named with `--chars` or `--range`, and a full CJK range is megabytes.
- Placing text: `g.setTextAlign(TextAlign::CENTER)` or `RIGHT` makes `drawString(x, y,
  ...)` center each line on `x` or end it there. The line box of a font is taller
  than its letters; to center vertically or to fit a box, use the ink box of
  `g.textMetrics(str)` (`inkX`, `inkY`, `inkWidth`, `inkHeight`).
- Flash budget: a full-screen 320x240 picture in a 16-bit format is 150 KB. The app
  partition of this configuration is 1.5 MB, of which the starter takes 0.54 MB; for
  more, add a `partitions.csv` with a larger factory partition (the flash is 16 MB)
  and select it in `sdkconfig.defaults`.
  Or keep pictures compressed: `img2cpp --compress` (typically a fifth to a half
  of the size) and `shapoco::gfx2d::decompress()` (`shapoco/gfx2d/compressed.hpp`)
  into memory from `platform::alloc(bytes, Memory::LARGE)` in `setup()`, or when the
  screen changes (a full-screen picture takes on the order of 0.1 s to expand).
- Input: this board has no touch panel (`Frame::pointer.down` is always false, the
  preview's `-p X,Y` disc still works there). Its three buttons reach the application
  in `Frame::buttons`: A -> BUTTON_A, B -> BUTTON_B, C -> BUTTON_Y (read through
  `M5.BtnA/BtnB/BtnC`, which `M5.update()` refreshes). The power key (M5PM1) is not
  mapped; long-pressing it enters download mode.
- With `DRAW_CORES = 2` in `app/config.hpp`, `draw()` runs on both cores at once: per-core
  state must be indexed by `core`, and a `Graphics3D` needs
  `Config::renderContexts = 2`.

## Optional entry points (`app::hooks`) on this board

An application assigns them in `app::setup()`; `app.hpp` says what each is for.

- `command`: lines typed in `./monitor.sh` (the USB serial console) reach it, read
  without waiting once per frame before `update()`. When it is set the board installs
  the USB Serial/JTAG driver, and `printf` goes through the driver too: with no host
  reading, a print waits 50 ms once and is dropped from then on, the frame loop does
  not stop.
- `present`: with `DRAW_CORES = 2`, `update()` of the next frame runs on core 0 while
  core 1 already draws the current one; `present()` is called when no `draw()` runs.
- `frameRect`: only that rectangle is drawn and sent; the panel keeps the rest (narrower strips, transform translated by `(-left, -y)`).
- `beginStream` / `drawStream`: ignored (the panel output is not a `StripQueue`);
  `draw()` is always used.
- `platform::drawFrame()` works inside `setup()`: the panel is up by then.

`main/main.cpp` also passes options of the board layer, which a `config.hpp`
turns on with `#define APP_CONFIG_NO_FRAME_YIELD 1` (no sleep to the next tick after
each frame: half a millisecond per frame, taken from the other tasks of core 0),
`#define APP_CONFIG_CONTEXT_ARENAS_IN_PSRAM 1` (the scratch memory of the 2D
contexts, some 17 KB per drawing core, out of the internal RAM) and
`#define APP_CONFIG_RESERVED_BYTES n` with `APP_CONFIG_RESERVED_BLOCKS k` (k blocks
of n bytes of internal RAM taken before the strip buffers, which
`platform::alloc(n, Memory::FAST)` then hands out: after the strip buffers a second
block of 96 KB no longer fits). See `board::App` in `components/board/board.hpp`.

## Options of ShapoGFX

Options are set in two places that must agree: `sdkconfig.defaults` (board,
`CONFIG_SHAPOGFX...`, see `$SHAPOGFX_PATH/Kconfig`) and `host/CMakeLists.txt` (preview,
`set(SHAPOGFX... 1 CACHE STRING "" FORCE)` before `add_subdirectory`). For example,
custom shaders need `CONFIG_SHAPOGFX3D_SHADER=y` and `SHAPOGFX3D_SHADER` 1. Delete
`sdkconfig` after changing `sdkconfig.defaults`.

## Things that go wrong on this board

- **Network:** the ESP32-S3 has Wi-Fi built in: plain `esp_wifi` (add `esp_wifi`,
  `esp_netif`, `esp_event`, `nvs_flash` to `PRIV_REQUIRES` of `main/CMakeLists.txt`).
  Wi-Fi takes its buffers and task stacks from the internal RAM the renderer also
  wants; how much is not measured here, so read the `internal RAM free` line of the
  log before and after. No network code has been run with this starter: say that yours
  is untested unless it ran on the board. The strip buffers are allocated first in
  `board::run()`: a network started before it can leave too little for them (the board
  stops with `strip buffer (...) did not fit, largest block ...`).
- **Stacks of your own tasks.** `xTaskCreate()` takes the stack from internal RAM
  only, and little may be left once the board and a network are up: a task that does
  not fit is not created, and nothing says so unless the return value is checked
  (reported on a CoreP4X with a network: 11 KB free in `startServices()`, a 12 KB
  weather task missing). Create service tasks with a stack in PSRAM,
  `xTaskCreatePinnedToCoreWithCaps(..., MALLOC_CAP_SPIRAM)` (`freertos/idf_additions.h`),
  and check that the call returns `pdPASS`. Such a stack must not be used while the
  cache is off, that is during flash writes (NVS, file systems): do those from a task
  with an internal stack.
- **Keep the stacks of tasks that draw in internal RAM.** ShapoGFX's SIMD kernels keep
  buffers on the stack; on the ESP32-P4 they fault with a stack in the LP SRAM, which
  ESP-IDF hands out as heap once the internal RAM is used up. On this chip (ESP32-S3)
  the same with its RTC FAST memory (`CONFIG_ESP_SYSTEM_ALLOW_RTC_FAST_MEM_AS_HEAP`)
  has not been tried. The board's second drawing task (`draw1`, `DRAW_CORES = 2`) is
  created after `app::setup()`: leave internal RAM after `setup()`.
- **The frame rate is capped by the SPI bus,** not by the drawing: a whole frame
  is 240 * 240 * 2 = 115,200 bytes, about 23 ms at the 40 MHz M5GFX configures the
  Chain Captain's panel bus with, which caps it near 43 frames per second (the
  CoreS3, 320x240, measured 31 ms / 32 fps). A second drawing core helps only when
  drawing is what takes longer than that.
- **The SD card slot shares the panel's SPI bus** (on the CoreS3; the Chain Captain
  has no card slot on that bus), and the board component keeps the bus for itself
  from the first frame on.
- **M5GFX / M5Unified are pinned to 0.3.1 / 0.3.1** in
  `components/board/idf_component.yml`: the first pair with M5ChainCaptain support
  (`board_M5ChainCaptain` = legacy board id 32, `Panel_JD9853`,
  `Light_M5ChainCaptain` backlight over M5IOE1 PWM channel 3, M5PM1 power). M5GFX's
  Chain Captain bring-up refuses to run without OCT PSRAM (`CONFIG_SPIRAM_MODE_OCT=y`
  in `sdkconfig.defaults`). Do not bump them casually.
- **Cold boot can leave the panel dark** (same cause as the flame firmware): after a battery power cycle the M5PM1/M5IOE1 keep their idle-sleep and M5IOE1 takes ~480 ms to answer on I2C, so M5GFX's Chain Captain probe (all four internal I2C devices must ACK) fails, skips the whole panel init (LCD power, JD9853 reset, backlight) and the screen stays black with `width()==0` (the board then halts printing "this is not the 240x240 panel"). `board::run()` therefore polls each of 0x6E/0x4F/0x68/0x32 until ACK (up to ~600 ms each) before `M5.begin()`; the `board: wake <name> tries=n ack=OK|FAIL` lines on the console show what happened. Warm resets (EN/RESET, esptool) do not need it. Do not remove that block.
- **Do not draw with `M5.Display`** once the frame loop runs: the panel belongs to the
  board component. Everything on screen goes through `app::draw()`.
- **The watchdog is off** and `update()` / `draw()` run on core 0 (and core 1 with two
  drawing cores). Long work (HTTP, JSON parsing, file access) belongs in its own
  FreeRTOS task, never in `update()` or `draw()`.
