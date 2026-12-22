# LVGL panel platform for Home Assistant: architecture

Last updated 2026-12-04.

Panels are thin LVGL renderers on ESP32 or Raspberry Pi. A single hub inside Home Assistant maps entities to page-shaped data and exchanges it with panels over MQTT, so no device ever knows an entity ID.

## At a glance

```mermaid
flowchart TB
    HA["Home Assistant<br/>entities, areas, labels, services"]
    HUB["Panel hub (custom integration)<br/>resolves slots, builds view models, routes commands"]
    MQTT["MQTT broker<br/>panel/ID/... per panel, shared/... for all"]
    ESP["ESP32 panel<br/>shared LVGL core + ESP HAL"]
    PI["Raspberry Pi panel<br/>shared LVGL core + Linux HAL"]
    HA <--> HUB
    HUB <--> MQTT
    MQTT <--> ESP
    MQTT <--> PI
```

State flows down from Home Assistant through the hub and broker to the panels; commands flow back up the same path. Devices never connect to Home Assistant.

## Requirements

Every requirement is met by keeping entity knowledge and logic in the hub and rendering on the device.

| Requirement | How it is met |
| --- | --- |
| Separation of concerns | Home Assistant holds data, the hub holds mapping and logic, devices hold rendering. The MQTT contract is the only coupling. |
| Multiple devices | Each panel has its own topic prefix and profile. Adding a panel adds a profile, with no firmware change. |
| Must not load Home Assistant | One listener set in the hub regardless of panel count. Updates are coalesced, sent only on change, and reconnecting panels read retained topics instead of querying. |
| No hard-coded entity IDs or names | Devices know only page slots. The hub resolves slots to entities from areas, labels and domains. |
| Multiple languages | Fixed UI text ships in device language packs keyed by ID. The hub sends keys and raw values; the device translates and formats. |
| Swipeable pages | Climate, music, lights, energy, EV and watch winder are self-contained page modules in an LVGL tileview, enabled and ordered by config. |
| ESP32 and Raspberry Pi | One shared C core with a thin platform layer per target. |

## Layers

Four layers, each with one job. Only the hub talks to Home Assistant, and only the MQTT contract crosses between the hub and the devices.

### Home Assistant

Home Assistant stays the source of truth and is not modified.

- Owns entities, areas, labels and services.
- Entities are tagged with areas and labels (for example a `panel_ev` label) so the hub can discover them rather than be told their IDs.
- Supplies the broker connection through its built-in MQTT integration.

### Panel hub

The hub is a Home Assistant custom integration and the only component that reads state or calls services.

- **Device registry:** records each panel's ID, screen size, language and capabilities, and assigns it a profile.
- **Entity resolution:** turns a profile line such as "climate page for area Living Room" into real entities using the area, label and domain registries.
- **View models:** converts raw state into small page-shaped payloads, such as `climate.zone[0] = {name, current, target, mode}`.
- **Command routing:** receives intents such as `climate.zone[0].set_target 21.5`, validates them and makes the service call.
- **Asset serving:** serves album art resized for each panel over HTTP.

### MQTT broker

The broker carries state and commands and nothing else.

- Retained topics give a reconnecting panel its state without touching Home Assistant.
- Last-will messages provide panel availability.
- Large payloads (album art, firmware) go over HTTP, with MQTT carrying only the URL.

### Device app

One C codebase with two thin platform layers.

- **Shared core:** MQTT client, a small state store, the page framework (LVGL tileview for left/right swipe), the page modules, i18n and the on-screen setup page.
- **Platform layer:** display, touch, network and storage only. ESP32 uses ESP-IDF drivers; Raspberry Pi uses Linux display and input drivers.
- **Transport interface:** the core talks to a small interface (`connect`, `subscribe`, `publish`, `on_message`), so MQTT can be replaced without touching pages.
- **Clock:** each device keeps its own time by NTP. The hub sends only timezone and 12/24-hour format.

## Topic contract

Each panel has a private prefix, and data that is identical for every panel is published once under `shared/`. The rule: if a profile shapes the payload it is per panel, otherwise it is shared.

All topics sit under a configurable base topic (default `lvgl`), so `panel/<id>/config` is `lvgl/panel/<id>/config` on the broker. The base topic is omitted below.

### Per-panel topics

| Topic | Direction | Retained | Carries |
| --- | --- | --- | --- |
| `panel/<id>/status` | Device to hub | Yes | `online` or `offline`, set by last-will |
| `panel/<id>/hello` | Device to hub | No | Contract version, hardware, firmware, screen size, pages, languages, config revision, and the build it takes if it can update itself |
| `panel/<id>/config` | Hub to device | Yes | Pages, slot mappings, shared topics to subscribe to, language, theme, timezone |
| `panel/<id>/state/<page>` | Hub to device | Yes | One view model per page |
| `panel/<id>/cmd` | Device to hub | No | Intents, with a correlation ID |
| `panel/<id>/ack` | Hub to device | No | Command results |
| `panel/<id>/state/display` | Hub to device | Yes | Active display mode: brightness, idle timeout, idle behaviour |
| `panel/<id>/screen/set` | Hub to device | No | Turn the screen on or off: `{"on":false}` |
| `panel/<id>/screen` | Device to hub | Yes | Whether the screen is on, reported on every change |
| `panel/<id>/update` | Hub to device | No | The release to install: version, address and SHA-256 checksum |
| `panel/<id>/update_state` | Device to hub | No | An update that failed: version and a one-word reason |

A panel subscribes to `panel/<its_id>/#` plus the shared topics its config lists. The hub subscribes to `panel/+/cmd`, `panel/+/hello`, `panel/+/status`, `panel/+/update_state` and `panel/+/screen`.

### Shared topics

| Topic | Retained | Carries |
| --- | --- | --- |
| `shared/weather` | Yes | Current conditions and forecast as raw numbers plus a condition key |
| `shared/media/<player>/state` | Yes | Now playing, volume, source, position plus timestamp, art URL |
| `shared/media/<player>/sources` | Yes | Source and preset list |
| `shared/house` | Yes | Home/away mode, alarm state, who is home |
| `shared/energy/live` | Yes | Grid, solar and battery power, throttled |
| `panel/<id>/notify` | No | A notification for one panel; the hub sends to each panel in turn |
| `shared/energy/today` | Yes | Today's import, export, solar and consumption totals |
| `shared/ev/<vehicle>/state` | Yes | State of charge, range, plug and charging state, power, limit, finish time |
| `shared/media/library` | Yes | Favourites, playlists and radio stations from Music Assistant |
| `shared/winder/<key>/state` | Yes | Watch winder running state and programme |

### Contract rules

- **One topic per page, not per value:** a page redraws from one consistent payload. Energy is the exception, with slow totals split from fast live power.
- **Keys, not entity IDs:** `<player>` and every slot name are keys the hub assigns. A player's key is made from its fixed ID (for Music Assistant, the speaker's own), so it survives a change of entity ID or of name.
- **Shared topics are read-only for devices:** commands always go through `panel/<id>/cmd`, even for a shared player, so the hub knows which panel asked.
- **Published only if used:** the hub publishes a shared topic only while at least one panel's config references it.
- **Versioned:** the hello carries the contract version, and the hub rejects versions it does not support.
- **Stable panel ID:** derived from hardware (MAC address on ESP32, machine ID on the Pi). The friendly name and room are assigned in the hub.

## Data flow

The hub publishes only the values panels display, and only when they change. Load scales with the number of displayed entities, not with the size of the Home Assistant install.

### State: Home Assistant to panel

1. **Resolve once:** when a profile loads, the hub works out which entities feed which slots.
2. **Listen narrowly:** the hub registers a state-change listener for exactly that entity set (`async_track_state_change_event`). There is no polling.
3. **Build the view model:** on a change, the hub rebuilds the payload for the affected page, taking only the fields the page needs.
4. **Filter:** if the new payload equals the last one published, it is dropped.
5. **Coalesce:** changes within about 200 ms are merged into one publish, so a scene that flips ten lights becomes one message per panel.
6. **Publish retained:** the hub calls `mqtt.async_publish` with `retain=True`, and the broker delivers it.

### Commands: panel to Home Assistant

1. The panel publishes an intent with a correlation ID on `panel/<id>/cmd`.
2. The hub validates it against the panel's profile and permissions.
3. The hub makes the service call.
4. The resulting state change flows back down the state path, which is the panel's confirmation. A failure is reported on `panel/<id>/ack`.

### Special cases

- **Startup:** the hub publishes a full snapshot for every page of every known panel, so retained topics are never stale.
- **Panel reconnect:** nothing happens in Home Assistant. The broker hands over the retained payloads.
- **Shared entities:** if two panels show the same thermostat, one listener fires and the hub publishes to both.
- **Noisy sources:** each slot has a minimum interval (2 to 5 seconds for energy). Media position is sent as position plus timestamp so the panel animates progress locally.
- **Unavailable entities:** the view model carries `available: false` so the panel greys the widget out.
- **Removed panels or pages:** the hub clears the retained topic by publishing an empty payload.

Home Assistant's built-in `mqtt_statestream` is not used: it mirrors raw entity state under entity IDs, which would put entity knowledge back on the device.

## Registration

Registration is an announce-and-adopt handshake: the device introduces itself, the user approves it in Home Assistant, and the hub sends its config.

### First boot

1. **Provision:** the device gets its bootstrap config (see Device setup).
2. **Connect:** the device connects with a last-will of `offline` on `panel/<id>/status`, then publishes `online` there.
3. **Announce:** the device publishes its hello on every connect.
4. **Adopt:** the hub does not recognise the ID, so the panel appears in Home Assistant as a discovered device. The user gives it a name, area, profile and language. Meanwhile the panel shows a waiting screen with a short pairing code, which the user confirms in Home Assistant.
5. **Configure:** the hub publishes `panel/<id>/config` with pages, slot mappings, shared topics, language and theme.
6. **Run:** the device applies the config, subscribes to the listed topics and renders from retained state.

```json
{ "contract": 1, "hw": "rpi-7in", "fw": "0.3.0",
  "screen": [800, 480],
  "pages": ["climate", "music", "lights", "energy", "ev"],
  "languages": ["en", "fr", "de"], "config_rev": "a41f" }
```

### What the hello is for

- **Contract version:** if the hub does not support it, the hub replies with an error config and the panel shows "update required".
- **Screen size and page list:** the hub offers only profiles the hardware can render.
- **Languages:** the adoption form lists only languages the firmware ships.
- **Config revision:** if it matches what the hub holds, the hub sends nothing.

### Later boots

Provisioning and adoption are skipped. The device keeps its last config in flash, so it draws its pages immediately while the connection comes up, and the retained config on the broker corrects it if anything changed.

### In Home Assistant

Each adopted panel is a device in the device registry with entities for online status, firmware version, backlight level and current page. Automations can drive panels through the hub's command path, for example dimming all panels at night.

### Removal

Deleting the panel in Home Assistant makes the hub clear its retained topics and forget the ID. If the device connects again, it appears as new.

## Device setup

Setup happens on the panel's own touchscreen, so devices do not need a permanent web service. The only local configuration is what is required to reach the hub.

### Bootstrap config

- Wi-Fi network and password (the Pi uses the OS network setup; an ESP32 panel gets them, and the broker's, from its ESPHome configuration).
- Broker address and port, discoverable by mDNS on most home networks.
- Broker username and password.

Everything else (name, room, pages, language, theme) comes from the hub after adoption.

### Setup options

| Approach | For | Against | Status |
| --- | --- | --- | --- |
| On-screen setup (LVGL keyboard) | No extra service or attack surface; same code on both platforms | Typing a long Wi-Fi password on a small screen is tedious | Primary |
| Temporary setup portal (device hotspot with one web form) | Easy typing from a phone; familiar on ESP32 | A second setup UI to maintain; ESP32-specific in practice | Optional, ESP32 only |
| Always-on web service | Browser diagnostics and firmware upload | Permanent RAM cost on ESP32; an open port on every panel; duplicates the hub | Not built |

### Rules

- The on-screen setup page lives in the shared core and appears whenever the device has no bootstrap config or cannot connect.
- The hotspot portal, if built, runs only while the device is unprovisioned and shuts down once it connects.
- Diagnostics, restart, backlight and firmware updates go through the hub and MQTT, so they are managed in Home Assistant.
- A hidden gesture (a long press on a corner) reopens the setup page, which is the way in when MQTT is broken.

## Security

Panels hold no Home Assistant token and can act only through intents the hub validates. The remaining exposure is the broker.

- **No Home Assistant credentials on devices:** a compromised panel cannot call services directly.
- **Hub validation:** every command is checked against the panel's profile, so a panel can only control what its pages show. Per-panel permissions can restrict further, for example a child's room panel cannot change the living room volume.
- **Broker ACL:** panels get read on `shared/#` and read/write only under their own prefix.
- **Pairing code:** adoption requires confirming a code shown on the panel, so a rogue device cannot be adopted by mistake.

### Broker credentials

| Option | For | Against |
| --- | --- | --- |
| One shared panel account | Simplest to set up | Any panel could read or write another panel's prefix; the pairing code is the only protection |
| Per-device accounts | Each panel is confined to its own prefix by the broker | Someone must create each account, by hand or by the hub if the broker allows it |

The plan is to start with the shared account plus pairing code, and move to per-device accounts if panels ever sit on an untrusted network.

## Pages

Six swipeable pages sit inside a common frame. Each page reads one or two topics and sends intents; none knows an entity ID. First languages are English and Dutch.

### Common frame

- **Status bar:** time and date (device clock), outdoor temperature and condition icon (`shared/weather`), house mode (`shared/house`), connection state. Tapping the weather opens the weather panel.
- **Page area:** an LVGL tileview with left/right swipe and page-indicator dots. Page order comes from config, and a page with no data is hidden.
- **Idle screen:** a clock plus the weather panel, used as the screen saver; a touch returns to the last page.
- **Overlays:** notifications from `panel/<id>/notify`, an offline banner when the broker is unreachable, and the setup page.

### The pages

| Page | Shows | Actions | Reads |
| --- | --- | --- | --- |
| Climate | The panel's own room large (current, target, mode, humidity, heating or cooling now), plus up to three other zones as small tiles | Raise or lower target by 0.5, change mode, change preset | `panel/<id>/state/climate` |
| Music | A player picker; browse tabs for Favourites, Playlists and Radio; now playing with art, track, progress, volume and an animated equaliser | Pick player, pick an item to play, play, pause, next, previous, volume, mute | `shared/media/<player>/state` and `shared/media/library` |
| Lights | One room at a time with a room switcher (only lights carrying a label named after the panel; own room first, then a favourites room chosen in the panel's settings), up to twelve light tiles and four scene buttons per room | Toggle, set brightness, activate scene, all off; long press opens brightness, colour temperature and, for colour bulbs, a colour picker | `panel/<id>/state/lights` and `shared/lights/<room>/state` |
| Energy | The layout of Home Assistant's energy distribution card: solar, grid, battery and home nodes joined by animated flow lines, with today's kWh and live power, drawn with the panel's own icons | None (read-only) | `shared/energy/live` and `shared/energy/today` |
| EV | Charge level, range, plugged and charging status, charge power. A status change (plugged in, charging started, finished, fault) raises a notification on panels | Start or stop charging, if the profile enables it | `shared/ev/<vehicle>/state` |
| Watch winder | Running or stopped, current programme (turns per day, direction), time remaining or next run | Start, stop, and choose programme where the device supports it | `shared/winder/<key>/state` |

### View model fields

| Page | Fields per item |
| --- | --- |
| Climate | `zones[]`: `key`, `name`, `current`, `target`, `min`, `max`, `step`, `mode`, `modes[]`, `action`, `preset`, `presets[]`, `humidity`, `available` |
| Music | player state: `state`, `title`, `artist`, `album`, `art_url`, `position`, `position_at`, `duration`, `volume`, `muted`, `available`, `can_group`, `group[]`, `leader`, `joinable[]` (the players that can be put in step with it; for a Music Assistant group never the speakers it is made of, and never another group); library: `favourites[]`, `playlists[]`, `radio[]`, each item `key`, `name`, `kind`, `provider`, `art_url` |
| Lights | `lights[]`: `key`, `name`, `on`, `brightness`, `color_temp`, `hs`, `supports[]`, `available`; `scenes[]`: `key`, `name` |
| Energy | live: `grid_w`, `solar_w`, `battery_w`, `battery_pct`, `home_w`; today: `import_kwh`, `export_kwh`, `solar_kwh`, `consumption_kwh` |
| EV | `soc_pct`, `range_km`, `plugged`, `charging`, `status`, `power_w`, `limit_pct`, `finish_at`, `available` |
| Watch winder | `running`, `programme`, `programmes[]`, `turns_per_day`, `direction`, `remaining_s`, `next_run_at`, `available` |
| Weather | `condition`, `is_day`, `temp`, `high`, `low`, `rain_next_hours[4]`: `at`, `mm`, `probability` |
| Display | `night`, `brightness`, `auto` (false when the brightness was set from Home Assistant), `saver` (`auto`, `clock`, `ring`, `none`), `idle_after_s`, `sleep_after_s` |

### Page rules

- **Raw values only:** the hub sends numbers and keys (`mode: "heat"`); the device translates labels and formats units for its language.
- **Names come from Home Assistant:** room, light and scene names are sent as text in the Home Assistant language and are not translated by the device.
- **Capability-driven widgets:** a control is drawn only if the view model says it is supported (`supports[]`, `modes[]`), so one page design serves different hardware.
- **Optimistic updates:** a control shows the new value at once and reverts if the state topic does not confirm it within a few seconds.
- **Layout baseline:** pages are designed for 800 x 480 landscape first and must reflow for smaller ESP32 screens.

### Music with Music Assistant

The music page works through Home Assistant's [Music Assistant integration](https://www.home-assistant.io/integrations/music_assistant), so the panel never talks to the Music Assistant server itself.

1. **Pick a player:** the page lists the Music Assistant players the profile allows, with the panel's own room first and groups before single speakers. A group made in Music Assistant stands for its speakers, which are left off the list unless the panel is set to show them.
2. **Pick what to play:** three tabs, Favourites, Playlists and Radio. Playlists can be filtered by provider.
3. **Now playing:** art, title, artist, progress, volume and transport controls, with the equaliser animating while the player is playing.

- **Library:** the hub calls [`music_assistant.get_library`](https://www.home-assistant.io/actions/music_assistant.get_library/) for playlists and radio, and again with the favourites filter, then publishes the result once on `shared/media/library`. It refreshes on a timer and when a panel asks.
- **Playing an item:** the panel sends the item's key and the player's key; the hub calls [`music_assistant.play_media`](https://www.home-assistant.io/actions/music_assistant.play_media/) with the item's Music Assistant URI.
- **List size:** each list is capped (for example 50 items) so the payload stays small enough for an ESP32. Search is out of scope for the first version.
- **Watchdog:** the hub moves a player on when it stops by itself with items left in its queue, and reports it to the panels that offer the player as a notification with a code. It reacts to state changes the hub already receives, and reads the queue with `music_assistant.get_queue` only after such a stop. Stops caused by a panel or by an action in Home Assistant are left alone. After three skips in a row it gives up.
- **Command record:** every command arrives on `panel/<id>/cmd`, so the hub knows which panel asked. It keeps the last 100 in memory and offers them in its diagnostics, since Home Assistant and Music Assistant see every panel as the hub.
- **Equaliser:** purely decorative. The device animates the bars itself while `state` is `playing` and freezes them when paused; no audio data is sent.
- **Not built yet:** album and station art, filtering playlists by provider, and the separate sources topic. The current build offers every Music Assistant player to every panel, own room first.
- **Album and station art:** the hub serves a resized image over HTTP, as for now-playing art.

### Weather panel and idle screen

The weather panel is one reusable component: a large condition icon, the temperature, and four vertical bars for rain over the next four hours. With a clock beside it, it is the screen saver.

- **Condition icon:** one illustrated icon per Home Assistant weather condition (sunny, partly cloudy, rainy, snowy, fog and so on), with day and night variants chosen by `is_day`. Icons ship in the firmware; the hub sends only the condition key.
- **Rain bars:** one bar per hour for the next four hours, starting with the current hour. Height shows the chance of rain, printed above the bar, with the hour and forecast temperature below. Forecasts without a chance of rain fall back to the amount on a fixed scale.
- **Data:** the hub requests the hourly forecast from the configured weather entity and publishes the next four hours in `shared/weather`. This needs a weather integration that provides hourly forecasts.
- **Idle layout:** by day a large clock over the weather, the chance of rain and a few lines on what matters now; at night, when there is energy data, a clock in a ring beside a card that changes. To avoid burn-in the content drifts continuously.
- **Elsewhere:** the status bar shows the small icon and temperature; tapping it opens the full weather panel.

### Display behaviour

Brightness and screen state follow display modes that the hub selects and the device applies. The rules live in Home Assistant, so any condition Home Assistant knows can drive them.

| Setting | Meaning | Example: day | Example: night |
| --- | --- | --- | --- |
| `brightness` | Backlight level while in use | 80% | 15% |
| `idle_after_s` | Seconds without touch before going idle | 120 | 30 |
| `idle` | What idle shows: the clock and weather screen, a dimmed version of it, or screen off | Clock and weather | Screen off |
| `wake` | What wakes the panel | Touch | Touch |

- **Modes per panel:** each profile defines its modes (day and night to start; more can be added, such as away or sleep).
- **Triggers:** a mode is selected by sunrise and sunset, by fixed times, or by any Home Assistant entity, for example house mode or a bedroom sleep switch.
- **Delivery:** the hub publishes the active mode on `panel/<id>/state/display`; the device applies it and fades between levels.
- **Offline fallback:** the device keeps the last mode it received and a built-in default, so it still dims if the hub is unreachable.
- **Manual override:** each panel's backlight is also exposed in Home Assistant, so an automation or the user can override the mode until the next trigger.
- **First touch:** when the screen is off or idle, the first touch only wakes it and is not passed to the page.

## Raspberry Pi software

The panel is one native binary on Raspberry Pi OS Lite, drawing straight to the display with no desktop. The Pi is the first target, since no ESP32 hardware has been chosen yet.

| Layer | Choice | Why |
| --- | --- | --- |
| Operating system | Raspberry Pi OS Lite, 64-bit | No desktop, X or Wayland to boot, maintain or secure |
| Display | LVGL's Linux DRM driver, with the framebuffer driver as fallback | Draws directly to the screen |
| Touch | LVGL's evdev input driver | Reads the touchscreen as a standard Linux input device |
| UI | LVGL, built into the binary | Same library and page code as ESP32 |
| MQTT client | libmosquitto or Eclipse Paho C | Sits behind the transport interface; ESP32 uses ESP-IDF's client instead |
| JSON | cJSON | Also ships with ESP-IDF, so parsing code is shared |
| HTTP | libcurl | Album art and update downloads |
| Images | LVGL's built-in JPEG and PNG decoders | Same decoding path on both platforms |
| Fonts | Fonts pre-converted with LVGL's font tool, covering English and Dutch | Identical rendering on both platforms |
| Service | A systemd unit with automatic restart and watchdog | Starts at boot and recovers from crashes |
| Time | systemd-timesyncd | NTP without extra packages |
| Network | NetworkManager, with Avahi for mDNS broker discovery | The on-screen setup page can drive Wi-Fi through it |
| Backlight | The kernel backlight interface under `/sys/class/backlight` | Dimming and idle screen |
| Build | CMake; cross-compiled or built on the Pi | One build system for the core |

A desktop simulator build (LVGL on SDL2) runs the same core on a PC against the real broker, so pages can be developed without any panel hardware.

## Firmware updates

The integration and the panel app are released together under one version. Pi panels follow the integration's version by themselves, with automatic rollback. ESP32 panels are updated by ESPHome.

### Raspberry Pi

The panel app is updated on its own; the operating system is not reimaged.

1. **Release:** pushing a tag `v<version>` makes GitHub Actions build the panel for each supported system and publish a GitHub release with one archive per system (`lvgl-panel-<version>-<system>.tar.gz`) and a `SHA256SUMS` file.
2. **Hello:** a panel that can update itself names the build it takes in its hello (`ota`, for example `linux-arm64-bookworm`).
3. **Target:** the target is always the integration's own version. When a panel that is online runs an older one, the hub reads the release's checksums from GitHub and publishes version, address and checksum on `panel/<id>/update`. It does this by itself, 30 seconds after it sees the panel, and again when **Install** is pressed.
4. **Download:** the panel hands the request to a small updater on the Pi that runs as root. It accepts only addresses under this repository's releases, downloads to `/opt/lvgl-panel/releases/<version>` and verifies the checksum.
5. **Switch:** the updater points the `current` symlink at the new release and restarts the service.
6. **Health check:** the new version must receive its config from the hub within 60 seconds. If it does not, the updater switches back, and the panel reports the failure on `panel/<id>/update_state`.

- **In Home Assistant:** each Pi panel has an update entity showing its version against the integration's, and the progress. A failed update raises a repair notice and is not repeated until Home Assistant restarts or Install is pressed, so a bad release cannot restart a panel in a loop.
- **Never backwards:** a panel newer than the integration is left alone.
- **Why GitHub and not the hub:** Home Assistant then stores and serves no binaries, and HACS and the panels take the same release. The cost is that the Pi needs internet access.
- **Why not in the retained config:** a target the panel sees on every connect would be retried after every rollback. A message that is not retained is acted on once.
- **Trust:** the request arrives over MQTT, so the updater does not trust it: it downloads only from the release address built into it, over HTTPS, and the panel's user cannot write to the installed versions.
- **Not updated this way:** the updater and the service files, which the install script places. The operating system's security patches come from its own unattended upgrades.
- **Not chosen:** full-image A/B updates (RAUC, Mender). They also protect the OS, but they are heavy for a home panel and can be added later.

### ESP32

ESPHome's OTA only updates firmware built with ESPHome, so using it means making ESPHome the ESP32 platform layer.

| Option | For | Against |
| --- | --- | --- |
| ESPHome as the ESP32 platform layer, with the shared core packaged as an ESPHome external component | OTA, Wi-Fi provisioning and Home Assistant update entities come for free | ESPHome owns the build; the core must fit its component model; data still flows over MQTT, not the native API |
| Plain ESP-IDF firmware | Full control; same CMake build as the Pi | OTA must be built with ESP-IDF's own OTA support, driven by the same `fw_target` as the Pi |

Decided: ESPHome as the platform layer, in `device/platform/esp32/`. A panel is one YAML file in the ESPHome dashboard, which fetches the component from this repository when it builds and installs it over the air. ESPHome supplies Wi-Fi, the clock and updates; the display and touch drivers and the MQTT client are the panel's own, on ESP-IDF, which ESPHome builds on. The panel does not use ESPHome's LVGL or its native API for data.

## Decisions and open questions

All decisions below are proposed in discussion and none has been explicitly confirmed yet.

| Decision | Proposed | Alternative considered | Cost of the proposal |
| --- | --- | --- | --- |
| Transport | MQTT through a broker | The hub's own WebSocket endpoint, with devices connecting straight to the integration | A broker must run; commands need a correlation ID and ack |
| Hub placement | Home Assistant custom integration | A separate add-on | Runs inside Home Assistant's process, so it must stay lightweight |
| Where layout lives | Pages compiled into firmware, configured by data | The server describes every widget | A new page type needs a firmware release |
| Topic structure | Per-panel prefix plus shared topics | Per-panel only | Two topic families to document and secure |
| Device setup | On-screen, no permanent web service | Always-on web service per device | Text entry on the touchscreen |
| Broker credentials | Shared account plus pairing code | Per-device accounts | Weaker isolation between panels |

Rejected outright: devices using the Home Assistant WebSocket API directly (needs entity IDs and tokens on the device), the ESPHome native API (entity-centric and no shared code with the Pi), and HTTP polling.

### Entity settings

Entities can be chosen in Home Assistant instead of being discovered, at two levels. Global entries (weather, energy, car, watch winder) are set once on the integration. Panel entries (thermostats, music players, light rooms, favourite lights) and display behaviour (screen timeout, sleep timer, day and night brightness) are set on each panel, which is a sub-entry of the hub with its own Configure button. Empty fields fall back to discovery from the panel's area and the `lvgl_panel` label. Devices still never see an entity ID.

### Open questions

- [x] Is there already an MQTT broker running alongside Home Assistant?
- [x] Which ESP32 board and screen size to buy? The first is a Guition JC3248W535: ESP32-S3, 3.5 inch, 320 x 480 portrait.
- [ ] Decided: the first firmware ships English and Dutch.
- [x] ESP32 updates: ESPHome as the platform layer, or plain ESP-IDF? ESPHome, for updates over the air and one place to manage devices; data still flows over MQTT.
- [ ] What is the payload schema for each page? This is the next piece of design, since both halves build against it.

