# Panel device app

The app that runs on a panel. One shared core in C draws the interface with [LVGL](https://lvgl.io) and speaks the MQTT contract; a thin platform layer per target supplies the display, touch and network.

| Folder | What it is |
| --- | --- |
| `core/` | Shared by every platform: contract handling, the common frame, pages, translations |
| `platform/sim/` | Desktop simulator: an SDL2 window and a real MQTT connection |
| `platform/headless/` | Renders the panel to an image with sample data; no display or broker needed |
| `lv_conf.h` | LVGL configuration |

Raspberry Pi and ESP32 platform layers are not written yet.

## What works

- The common frame: clock, connection state, swipeable pages with page dots.
- The climate page: the panel's own room with target controls, plus up to three other zones.
- The music page: choose a player, browse favourites, playlists and radio, and control what is playing. The equaliser is decoration and moves only while music plays.
- English and Dutch, chosen by the hub.
- Registration: last-will status, hello, retained config, and intents with optimistic updates.

Lights, energy, car and watch winder show a placeholder. The music page has no album art yet.

## Simulator on macOS

```bash
brew install cmake ninja pkg-config sdl2 mosquitto
cd device
cmake -S . -B build -G Ninja
cmake --build build
```

LVGL and cJSON are downloaded by CMake on the first configure.

See the interface with sample data, no broker needed:

```bash
./build/panel_sim --demo
./build/panel_sim --demo --lang nl
```

Run it as a real panel against your broker:

```bash
./build/panel_sim --host <broker> --user <user> --password <password>
```

It registers with the hub as `sim-0001` (change with `--panel-id`). In Home Assistant, assign that device to an area that has a thermostat and the climate page fills in. The mouse acts as a finger: click to tap, drag to swipe between pages.

| Option | Default | Meaning |
| --- | --- | --- |
| `--host` | `localhost` | Broker address |
| `--port` | `1883` | Broker port |
| `--user`, `--password` | none | Broker credentials |
| `--base-topic` | `lvgl` | Must match the hub's base topic |
| `--panel-id` | `sim-0001` | The panel's ID |
| `--demo` | off | Sample data instead of a broker |
| `--lang` | `en` | Language in demo mode |

## Simulator on Linux

```bash
sudo apt install cmake ninja-build pkg-config libsdl2-dev libmosquitto-dev
```

Then build and run as on macOS.

## Headless renderer

Draws a page to a BMP file with sample data. It has no dependencies beyond a C compiler and CMake, so it is what CI uses.

```bash
cmake -S . -B build -G Ninja -DPANEL_BUILD_SIM=OFF
cmake --build build
./build/panel_headless --lang nl --page 0 --out climate.bmp
./build/panel_headless --page 1 --music-view 1 --out browse.bmp
```

`--page` is the page's position (0 climate, 1 music). `--music-view` opens a view of the music page: 0 now playing, 1 browse, 2 players.

## Known limits

- **Fonts:** LVGL's built-in fonts cover basic Latin only. Names from Home Assistant with accents (for example "Café") show a missing glyph until a wider font is added.
- **Touch feel and speed** can only be judged on real hardware.

## Adding a platform

A platform creates the LVGL display and input device, then implements two functions and forwards three events (see `core/panel.h`):

- `publish` and `subscribe` in a `panel_transport_t`.
- `panel_on_connected`, `panel_on_disconnected` and `panel_on_message`.

It must also register the last-will returned by `panel_status_topic()` before connecting.
