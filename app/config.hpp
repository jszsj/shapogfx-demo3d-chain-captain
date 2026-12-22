#ifndef APP_CONFIG_HPP
#define APP_CONFIG_HPP

// demo3d on the M5Stack Chain Captain (240x240)

// Options of the board layer (components/board/board.hpp): the frame loop
// does not sleep to the next tick after each frame
#define APP_CONFIG_NO_FRAME_YIELD 1
// The renderer's hot scanline loop is in internal RAM (see main/CMakeLists.txt),
// which leaves less heap: the 2D contexts' scratch memory (~17 KB each) goes
// to the PSRAM
#define APP_CONFIG_CONTEXT_ARENAS_IN_PSRAM 1

namespace app {

// Both cores draw, each with a render context of its own
constexpr int DRAW_CORES = 2;
// Rows per strip: 12 strips per frame, four buffers of 9.6 KB in internal RAM
constexpr int STRIP_ROWS = 20;
// The board takes the strips from buffers of its own, through draw()
constexpr bool STREAM = false;
// Seconds between the demo's lines of statistics on the console
constexpr float LOG_SECONDS = 5.0f;

}  // namespace app

#endif
