// The frame loop on the M5Stack Chain Captain (see board.hpp). Board glue:
// an application does not need to change this file.

#include "board.hpp"

#include <M5Unified.h>
#include <driver/usb_serial_jtag.h>
#include <driver/usb_serial_jtag_vfs.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <atomic>
#include <cstdio>

#include "panel_out.hpp"

namespace board {

namespace g2 = shapoco::gfx2d;

namespace {

// Of each core's 2D context: the state stack and the scratch memory of
// polygons, rounded rectangles and antialiased shapes
constexpr size_t ARENA2D_SCRATCH_BYTES = 16384;
constexpr uint32_t WORKER_STACK_BYTES = 16 * 1024;
constexpr int64_t LOG_INTERVAL_US = 5000000;
// Of M5.Display: the panel is square (240x240), so the native rotation is
// as good as any
constexpr int ROTATION = 0;

App g_app = {};
Hooks g_hooks = {};
int g_stripRows = 0;
// The rectangle of the frame being drawn and the number of strips it makes:
// the whole screen unless hooks.frameRect says less
int g_left = 0, g_top = 0, g_right = SCREEN_W, g_bottom = SCREEN_H, g_strips = 0;
g2::Graphics2D g_gfx[2];  // one 2D context per drawing core

// The strips of a frame are drawn by whichever core takes them first, each
// core into the buffers of its own panel queue
std::atomic<int> g_nextStrip{0};
int g_cur[2] = {0, 0};  // the buffer each queue draws into next
uint32_t g_drawUs[2] = {0, 0};
TaskHandle_t g_mainTask = nullptr;
TaskHandle_t g_workerTask = nullptr;

void drawStrips(int core) {
  PanelOut &out = panelOut();
  g2::Graphics2D &g = g_gfx[core];
  for (;;) {
    const int s = g_nextStrip.fetch_add(1, std::memory_order_relaxed);
    if (s >= g_strips) break;
    const int y = g_top + s * g_stripRows;
    const int rows = std::min(g_stripRows, g_bottom - y);
    const int idx = g_cur[core];
    g_cur[core] ^= 1;
    // This buffer was pushed two strips ago, and the drain before the
    // previous strip's submit waited for that
    const int64_t t0 = esp_timer_get_time();
    const int w = g_right - g_left;
    g.setTarget({g2::PixelFormat::RGB565_SWAPPED, (int16_t)w, (int16_t)rows, (uint32_t)(w * 2),
                 out.buffer(core, idx)});
    g.resetTransform();
    g.translate((float)-g_left, (float)-y);
    g_app.draw(g, y, rows, core);
    g_drawUs[core] += (uint32_t)(esp_timer_get_time() - t0);
    // Only now wait for the previous strip: it went out while this one was
    // drawn
    out.drain(core);
    out.submit(core, idx, g_left, y, w, rows);
  }
}

// The rows of the next frame; every strip is up for taking again
void beginFrame(bool whole) {
  int left = 0, top = 0, right = SCREEN_W, bottom = SCREEN_H;
  if (!whole && g_hooks.frameRect) {
    g_hooks.frameRect(left, top, right, bottom);
    left = std::clamp(left, 0, SCREEN_W);
    top = std::clamp(top, 0, SCREEN_H);
    right = std::clamp(right, left, SCREEN_W);
    bottom = std::clamp(bottom, top, SCREEN_H);
  }
  g_left = left;
  g_top = top;
  g_right = right;
  g_bottom = bottom;
  g_strips = (left < right) ? (bottom - top + g_stripRows - 1) / g_stripRows : 0;
  g_nextStrip.store(0, std::memory_order_relaxed);
}

// hooks.command: the characters that have arrived on the console, complete
// lines to the application. Read from the USB Serial/JTAG driver without
// waiting (installed in run(); without it read() on stdin returned nothing
// and the host's writes stalled).
void pollConsole() {
  static char line[256];
  static int len = 0;
  uint8_t buf[64];
  for (;;) {
    const int n = usb_serial_jtag_read_bytes(buf, sizeof(buf), 0);
    if (n <= 0) break;
    for (int i = 0; i < n; i++) {
      const char c = (char)buf[i];
      if (c == '\n' || c == '\r') {
        if (len > 0) {
          line[len] = 0;
          len = 0;
          g_hooks.command(line);
        }
      } else if (len < (int)sizeof(line) - 1) {
        line[len++] = c;
      }
    }
  }
}

void workerTask(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    drawStrips(1);
    xTaskNotifyGive(g_mainTask);
  }
}

// This board has no touch panel
Pointer pollTouch() {
  Pointer p = {};
  return p;
}

// The three buttons below the screen (M5IOE1-free: plain GPIOs 1 / 4 / 5,
// active low, polled through M5Unified which M5.update() refreshes): button
// A and B reach the application as BUTTON_A and BUTTON_B, button C as
// BUTTON_Y (the app::Button bits a Chain Captain application uses).
uint16_t pollButtons() {
  uint16_t b = 0;
  if (M5.BtnA.isPressed()) b |= 1u << 4;  // app::BUTTON_A
  if (M5.BtnB.isPressed()) b |= 1u << 5;  // app::BUTTON_B
  if (M5.BtnC.isPressed()) b |= 1u << 7;  // app::BUTTON_Y
  return b;
}

[[noreturn]] void halt(const char *msg) {
  for (;;) {
    std::printf("board: %s\n", msg);
    vTaskDelay(pdMS_TO_TICKS(2000));
  }
}

// App::reservedBytes: blocks taken before the strip buffers
void *g_reserved[4];
size_t g_reservedBytes = 0;
int g_reservedLeft = 0;

}  // namespace

void *alloc(size_t bytes, bool internal) {
  void *p = nullptr;
  if (internal && bytes == g_reservedBytes && g_reservedLeft > 0) {
    std::printf("board: %u bytes in internal RAM (reserved)\n", (unsigned)bytes);
    return g_reserved[--g_reservedLeft];
  }
  for (int i = 0; i < 2 && !p; i++, internal = !internal) {
    p = heap_caps_aligned_alloc(
        16, bytes, (internal ? MALLOC_CAP_INTERNAL : MALLOC_CAP_SPIRAM) | MALLOC_CAP_8BIT);
    if (p) {
      std::printf("board: %u bytes in %s\n", (unsigned)bytes, internal ? "internal RAM" : "PSRAM");
    }
  }
  if (!p) std::printf("board: %u bytes did not fit\n", (unsigned)bytes);
  return p;
}

void drawFrame() {
  beginFrame(true);
  drawStrips(0);
  panelOut().drain(0);
}

void run(const App &app) {
  g_app = app;
  const int cores = std::clamp(app.drawCores, 1, 2);

  // Cold-boot display fix (same problem the flame firmware hit): after a battery
  // power cycle the M5PM1/M5IOE1 keep their idle-sleep and the BMI270 responds late.
  // M5GFX's Chain Captain board probe requires an ACK from all four internal I2C
  // devices (RX8130/M5IOE1/BMI270/M5PM1); when one trips it the whole panel init
  // (LCD power, JD9853 reset/init, backlight - all behind M5IOE1) is skipped and the
  // panel stays dark with width 0. M5IOE1 needs about 480 ms after a cold start to
  // answer, so touch each device and poll until its ACK arrives (~600 ms at most).
  {
    uint8_t dummy = 0;
    lgfx::i2c::init(1, 3, 2);  // internal I2C: SDA=GPIO3, SCL=GPIO2
    lgfx::i2c::writeRegister8(1, 0x6E, 0x09, 0x00, 0, 100000);  // M5PM1: clear idle-sleep
    lgfx::i2c::writeRegister8(1, 0x6E, 0x0A, 0x00, 0, 100000);
    lgfx::i2c::writeRegister8(1, 0x4F, 0x23, 0x00, 0, 100000);  // M5IOE1: clear idle-sleep
    struct Dev { uint8_t addr; const char *name; };
    const Dev devs[] = {{0x6E, "M5PM1"}, {0x4F, "M5IOE1"}, {0x68, "BMI270"}, {0x32, "RX8130"}};
    for (const Dev &dv : devs) {
      int tries = 0;
      bool ok = false;
      for (; tries < 60; ++tries) {  // up to ~600 ms
        if (lgfx::i2c::readRegister(1, dv.addr, 0x00, &dummy, 1, 100000).has_value()) {
          ok = true;
          break;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
      }
      std::printf("board: wake %s(0x%02X) tries=%d ack=%s\n", dv.name, dv.addr, tries + 1,
                  ok ? "OK" : "FAIL");
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }

  auto m5cfg = M5.config();
  m5cfg.internal_spk = false;
  m5cfg.internal_mic = false;
  m5cfg.internal_imu = false;
  M5.begin(m5cfg);
  M5.Display.wakeup();
  M5.Display.setRotation(ROTATION);
  M5.Display.setBrightness(200);
  M5.Display.fillScreen(TFT_BLACK);
  if (M5.Display.width() != SCREEN_W || M5.Display.height() != SCREEN_H) {
    halt("this is not the 240x240 panel of a Chain Captain");
  }

  for (int i = 0; i < std::clamp(app.reservedBlocks, 0, 4) && app.reservedBytes > 0; i++) {
    void *p = heap_caps_aligned_alloc(16, app.reservedBytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!p) break;  // alloc() falls back to what is free then
    g_reserved[g_reservedLeft++] = p;
    g_reservedBytes = app.reservedBytes;
  }
  g_stripRows = std::clamp(app.stripRows, 1, SCREEN_H);
  // The strip buffers first, before anything breaks the internal RAM up
  if (!panelOut().init(M5.Display, SCREEN_W, SCREEN_H, 1, g_stripRows, cores)) {
    halt("panel output failed");
  }
  for (int i = 0; i < cores; i++) {
    const size_t bytes = g2::Graphics2D::arenaBytes(ARENA2D_SCRATCH_BYTES);
    void *arena = alloc(bytes, !app.contextArenasInPsram);
    if (!arena || !g_gfx[i].init(arena, bytes)) halt("no memory for the 2D context");
  }

  // The panel and the contexts are ready: setup() may call drawFrame()
  app.setup(SCREEN_W, SCREEN_H);
  if (app.hooks) g_hooks = *app.hooks;
  // The console's input goes through the USB Serial/JTAG driver, and so does
  // the output once it is installed. Neither makes the frame loop wait: a read
  // takes what has arrived, and with no host reading, a print waits 50 ms
  // once and is then dropped until the host reads again.
  if (g_hooks.command) {
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    cfg.tx_buffer_size = 1024;
    if (usb_serial_jtag_driver_install(&cfg) == ESP_OK) usb_serial_jtag_vfs_use_driver();
  }
  // update() of the next frame overlaps the drawing of the current one
  const bool pipelined = g_hooks.present && cores == 2;

  g_mainTask = xTaskGetCurrentTaskHandle();
  // Pinned to the core app_main does not run on (it runs on core 0)
  if (cores == 2 && xTaskCreatePinnedToCore(workerTask, "draw1", WORKER_STACK_BYTES, nullptr, 5,
                                            &g_workerTask, 1) != pdPASS) {
    halt("worker task not created");
  }
  std::printf("board: %dx%d, %d strips of %d rows, %d core(s); internal RAM free %u, PSRAM free %u\n",
              SCREEN_W, SCREEN_H, (SCREEN_H + g_stripRows - 1) / g_stripRows, g_stripRows, cores,
              (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
              (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

  const int64_t start = esp_timer_get_time();
  int64_t prev = start, logSince = start, updateUs = 0;
  int frames = 0;
  bool first = true;
  g_drawUs[0] = g_drawUs[1] = 0;
  // The input, the console and update() of the application
  const auto update = [&] {
    const int64_t t0 = esp_timer_get_time();
    M5.update();
    if (g_hooks.command) pollConsole();
    app.update((float)(t0 - start) * 1e-6f, first ? 0.0f : (float)(t0 - prev) * 1e-6f,
               Input{pollTouch(), pollButtons()});
    first = false;
    prev = t0;
    updateUs += esp_timer_get_time() - t0;
  };
  // Pipelined, every turn of the loop draws the frame presented; the first
  // one is made here
  if (pipelined) {
    update();
    g_hooks.present();
  }
  for (;;) {
    // The last strip of each queue is still going out when the next frame
    // starts; its first strip takes the other buffer
    if (pipelined) {
      // Core 1 draws the frame presented while core 0 builds the next one
      // and then takes what strips are left
      beginFrame(false);
      xTaskNotifyGive(g_workerTask);
      update();
      drawStrips(0);
      ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
      // No draw() is running now
      g_hooks.present();
    } else {
      update();
      if (g_hooks.present) g_hooks.present();
      beginFrame(false);
      if (cores == 2) xTaskNotifyGive(g_workerTask);
      drawStrips(0);
      if (cores == 2) ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
    frames++;

    const int64_t t2 = esp_timer_get_time();
    if (t2 - logSince >= LOG_INTERVAL_US) {
      const int fps10 = (int)((int64_t)frames * 10000000 / (t2 - logSince));
      std::printf("board: %d.%d fps, us/frame: update %lld, draw core0 %u core1 %u\n", fps10 / 10,
                  fps10 % 10, updateUs / frames, (unsigned)(g_drawUs[0] / frames),
                  (unsigned)(g_drawUs[1] / frames));
      frames = 0;
      updateUs = 0;
      g_drawUs[0] = g_drawUs[1] = 0;
      logSince = t2;
    }
    // A frame that takes no time must not starve the other tasks (Wi-Fi,
    // the idle task) of core 0
    if (!app.noFrameYield) vTaskDelay(1);
  }
}

}  // namespace board
