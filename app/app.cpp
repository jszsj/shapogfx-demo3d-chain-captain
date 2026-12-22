// demo3d behind the interface of app.hpp: the demo itself is demo3d.cpp and
// the scenes next to it.
//
// Commands (app::hooks.command: -x of the preview, ?x= of the web page, the
// serial console of a board):
//   show INDEX [TAKE]   hold scene INDEX at its camera move TAKE (default 0)
//   run                 back to showing the scenes in turn, from the first
//   stats               print the renderer's statistics now

#include "app.hpp"

#include <cstdio>
#include <cstring>

#include "demo3d.hpp"
#include "pointer_events.hpp"

namespace app {

namespace g2 = shapoco::gfx2d;

namespace {

// The renderer's arena: a target short of RAM names a smaller one in its
// config.hpp (#define DEMO3D_ARENA_BYTES)
#ifdef DEMO3D_ARENA_BYTES
constexpr size_t ARENA_BYTES = DEMO3D_ARENA_BYTES;
#else
constexpr size_t ARENA_BYTES = demo3d::Demo::ARENA_BYTES;
#endif

demo3d::Demo demo;
bool ready = false;
PointerEvents pointerEvents;
float statsSince = 0.0f;

void printStats() {
  const auto &r = demo.stats();
  std::printf("demo3d: %s, %.1f fps; arena %u / %u, %d triangles, spans %d / %d, dropped %d + %d\n", demo.sceneName(),
              (double)demo.fps(), (unsigned)r.arenaUsed, (unsigned)r.arenaSize, r.triCount, r.spanPeak,
              r.spanCapacity, r.triDropped, r.spanDropped);
}

void command(const char *line) {
  int index = 0, take = 0;
  if (std::sscanf(line, "show %d %d", &index, &take) >= 1 && index >= 0 && index < demo.sceneCount()) {
    demo.show(index, take, true);
  } else if (!std::strncmp(line, "run", 3)) {
    demo.show(0, 0, false);
  } else if (!std::strncmp(line, "stats", 5)) {
    printStats();
  } else {
    std::printf("demo3d: unknown command: %s\n", line);
  }
}

}  // namespace

void setup(int width, int height) {
  void *arena = platform::alloc(ARENA_BYTES, platform::Memory::FAST);
  ready = arena && demo.init(width, height, arena, ARENA_BYTES, DRAW_CORES);
  if (!ready) {
    std::printf("demo3d: init failed (memory)\n");
    return;
  }
  hooks.command = command;
  if (STREAM) {
    // The renderer takes the strips from the board's queue itself
    hooks.beginStream = [](g2::StripQueue &queue) { return demo.beginStream(queue); };
    hooks.drawStream = [](g2::Graphics2D &g, int core) { demo.drawStream(g, core); };
  }
}

void update(const Frame &frame) {
  if (!ready) return;
  const Pointer &p = frame.pointer;
  if (pointerEvents.next(p) == PointerEvents::DOWN) demo.pointerDown(p.x, p.y);
  // This board (M5Stack Chain Captain) has no touch panel: a press of any of
  // its three buttons goes to the next scene, as a tap does
  static uint16_t prevButtons = 0;
  const uint16_t down = frame.buttons & ~prevButtons;
  prevButtons = frame.buttons;
  if (down & (BUTTON_A | BUTTON_B | BUTTON_X | BUTTON_Y)) demo.pointerDown(p.x, p.y);
  demo.update(frame.time);
  if (LOG_SECONDS > 0 && frame.time - statsSince >= LOG_SECONDS) {
    statsSince = frame.time;
    printStats();
  }
}

void draw(g2::Graphics2D &g, int y, int rows, int core) {
  (void)rows;
  if (!ready) return;
  g.resetTransform();  // the demo places itself by the first row of the strip
  demo.draw(g, y, core);
}

}  // namespace app
