# ShapoGFX demo3d on the M5Stack Chain Captain (C160)

The official [sgfx-examples](https://github.com/shapoco/sgfx-examples) **demo3d**
(https://shapoco.github.io/sgfx-examples/demo3d/) ported to the **M5Stack Chain
Captain** (C160): ESP32-S3, 240x240 JD9853 SPI panel, no touch, three buttons
A/B/C, 8 MB OCT PSRAM, 16 MB flash.

demo3d shows four 3D scenes (built with custom span shaders, `SHAPOGFX3D_SHADER=1`)
20 seconds each with a fade through white, plus fps and renderer statistics:

| # | Scene |
|---|---|
| 0 | Plant by the window |
| 1 | Snowy mountain |
| 2 | Nightmare city |
| 3 | **Arowana tank (the fish tank)** — sand, rocks, water plants, bubbles, caustics, an arowana |

**Controls on the board:** any of the three buttons (A/B/C) goes to the next
scene at once, as a tap does on the touch boards. The scenes also advance on
their own every 20 s. Over the USB serial console (`app::hooks.command`):

| Command | |
|---|---|
| `show 3 0` | hold scene 3 (arowana tank) at camera take 0 — e.g. `echo "show 3 0" > /dev/ttyACM0` |
| `run` | back to the tour |
| `stats` | print the renderer's statistics now |

The board layer is the same as `jszsj/shapogfx-chain-captain` (adapted from
`starter/m5cores3` of sgfx-examples with M5GFX / M5Unified 0.3.1; Chain
Captain bring-up needs OCT PSRAM). `app/` (demo3d's application, its generated
`app/model/` meshes included) is taken from sgfx-examples for this test; credit
to shapoco. This configuration: `DRAW_CORES = 2`, strips of 20 rows, renderer
arena 104 KB in internal RAM.

## Cloud build (GitHub Actions) and flashing

`.github/workflows/build.yml` (run on push):

| job | what it does | artifact |
|---|---|---|
| `firmware` | `espressif/idf:v5.5.4` container: clones shapo-gfx v1.27.0, `idf.py build` for esp32s3, `idf.py merge-bin` | `firmware` → `merged.bin` (flash at 0x0) + parts + `flasher_args.json` + `size.txt` |
| `preview` | host build, renders PNG frames: plant scene and the arowana tank (`-x "show 3 0"`) | `preview` → PNGs |

```sh
gh run download -R jszsj/shapogfx-demo3d-chain-captain -n firmware -D dist/firmware
esptool --chip esp32s3 --port /dev/ttyACM0 --after hard-reset write-flash 0x0 merged.bin
```

After flashing press **EN/RESET** (the S3 USB-JTAG does not soft-reset on many
setups). Note: the merged image carries its own partition table and overwrites
the NVS area (0x9000) — a previous firmware's WiFi pairing is lost; restore it
with its own flashing page.

## Local use

```sh
export SHAPOGFX_PATH=/path/to/shapo-gfx   # a clone of the library (v1.27.0)
./preview.sh -t 3 out.png
./preview.sh -x "show 3 0" -t 3 tank.png  # arowana tank
./build.sh / ./run.sh [PORT] / ./monitor.sh [PORT]   # ESP-IDF 5.5.4
```

[AGENTS.md](AGENTS.md) has the rules of the application code and the pitfalls of
the board.
