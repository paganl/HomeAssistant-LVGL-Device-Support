# LVGL Panels for Home Assistant

A platform for wall-mounted touch panels that run an [LVGL](https://lvgl.io) interface on a Raspberry Pi or ESP32 and are driven by Home Assistant.

Panels are thin renderers. A single hub inside Home Assistant (this custom integration) maps entities to small, page-shaped payloads and exchanges them with the panels over MQTT. No panel ever knows an entity ID or holds a Home Assistant token.

The full design is in [docs/architecture.md](docs/architecture.md).

![Music page with album art](docs/images/music-art-en.png)

## What a panel shows

A panel is a set of pages you swipe between, under a status bar with the clock, the weather, a notification bell and the connection state.

| Page | What it does |
| --- | --- |
| [Climate](#climate-page) | Up to four zones: target temperature, mode, and off |
| [Music](#music-page) | Music Assistant players: what is playing with its cover, browse, search, and speakers playing together |
| [Lights](#lights-page) | The lights, covers and scenes labelled for this panel, room by room |
| [Energy](#energy-page) | Solar, grid, battery, gas and water from the Energy dashboard |
| [Car](#car-page) | Battery, range, charging, start and stop |
| [Watch winder](#watch-winder-page) | Turns, cycles, schedule, start and stop |

Around the pages:

- **[Idle screen](#weather-and-idle-screen):** a clock with the weather after two minutes without touch, in a day and a night layout.
- **[Notifications](#notifications):** banners from Home Assistant over any page.
- **[Empty pages are hidden](#pages-with-nothing-to-show)** until they have something to show.
- **Language:** English or Dutch. The hub picks Home Assistant's language if the panel has it, else English.

To get going: [install the integration](#installation), then [run a panel](#run-a-panel).

## Status

In daily use on one Raspberry Pi with the official 7-inch touchscreen. Still young: expect changes between versions.

| Part | State |
| --- | --- |
| Hub: setup, panel registration, availability, settings (global and per panel) | Working, tested |
| Hub: climate, lights, car and watch winder pages | Working, tested |
| Hub: music page (players, library, search, album art address) | Working, tested; in use with Music Assistant |
| Hub: playing in several rooms (speaker groups) | Working in tests; new, and little tried with real speakers |
| Hub: energy page (from the Energy dashboard, with gas and water) | Working, tested against stand-in statistics; in use |
| Hub: weather, display settings, notifications | Working, tested |
| Hub: adoption with pairing code | Not started (panels are registered as soon as they announce themselves) |
| Device app: all pages, idle screen, notifications, English and Dutch | Working |
| Device app: desktop simulator | Runs on macOS and Linux |
| Device app: Raspberry Pi (full screen at boot, touch, backlight, rotation) | Running on a Pi with the official 7-inch touchscreen at 800 x 480; other screens untried |
| Device app: ESP32 platform layer | An ESPHome component for the Guition JC3248W535 (320 x 480), running on the board, with every page laid out for its small screen |
| Device app: updates over the air | A Raspberry Pi panel follows the integration's version by itself, with rollback; not yet tried on a Pi. ESP32 panels are updated from ESPHome |

## Prerequisites

- Home Assistant 2025.4 or later.
- The [MQTT integration](https://www.home-assistant.io/integrations/mqtt/) set up and connected to a broker.

## Installation

### HACS

1. In HACS, open the menu and choose **Custom repositories**.
2. Add `https://github.com/paganl/HomeAssistant-LVGL-Device-Support` with the type **Integration**.
3. Find **LVGL Panels** in HACS and download it.
4. Restart Home Assistant.

### Manual

1. Copy `custom_components/lvgl_panels` into the `custom_components` folder of your Home Assistant configuration.
2. Restart Home Assistant.

### Set up the hub

1. Go to **Settings > Devices & services > Add integration**.
2. Search for **LVGL Panels**.
3. Enter the base topic (default `lvgl`). All panel topics live under it.

Only one hub can be set up. Setup fails with a clear message if the MQTT integration is not connected.

## Run a panel

### On a Raspberry Pi

For a Pi running Raspberry Pi OS (Bookworm or later) with a touchscreen. Not for a Pi running Home Assistant OS.

```bash
sudo apt install -y git
git clone https://github.com/paganl/HomeAssistant-LVGL-Device-Support.git
cd HomeAssistant-LVGL-Device-Support/device
sudo platform/pi/install.sh
sudo nano /etc/lvgl-panel.env      # set PANEL_HOST, PANEL_USER, PANEL_PASSWORD
sudo reboot
```

The script builds the panel and installs a service, `lvgl-panel`, that starts it full screen at boot. The panel then appears in Home Assistant under the integration, where you [configure it](#panel-entries-each-panels-own-configure-button).

[device/README.md](device/README.md#raspberry-pi) has the rest: turning off a desktop or browser that starts on the screen now, a picture that is upside down, touch that does not respond, and removal.

### On your computer

The simulator opens the panel in an 800 x 480 window and talks to your broker like real hardware. See [device/README.md](device/README.md).

### Updating

The integration and the panel app are released together, under one version number.

- **Integration:** update **LVGL Panels** in HACS and restart Home Assistant.
- **Raspberry Pi panel:** nothing to do. About half a minute after Home Assistant has started, the hub tells each Pi panel on an older version to fetch the release of the integration's version from GitHub. The panel shows "Updating the panel", restarts on the new version within a minute or two and keeps its settings. Each Pi panel has a **Firmware** update entity that shows both versions and the progress.
- **ESP32 panel:** press Install in ESPHome.

What to know about Pi updates:

- **Internet:** the Pi downloads from github.com itself.
- **Rollback:** if the new version does not reach Home Assistant within a minute, the panel goes back to the version it had. Home Assistant then shows a repair notice with the reason, and does not try again until it restarts or you press **Install** on the panel's Firmware update.
- **Systems:** releases hold builds for 64-bit Raspberry Pi OS Bookworm and Trixie. A panel on another system gets the repair notice and is updated by hand, as below.
- **One-time step:** a panel installed before version 0.2.0 needs the script below run once, which adds the updater.
- **Scope:** only the panel app is updated, not the Pi's operating system, and not the updater itself.

To install what is in your checkout instead, for a version that has no release or a change of your own:

```bash
cd ~/HomeAssistant-LVGL-Device-Support && git pull
cd device && sudo platform/pi/install.sh
```

The script rebuilds, keeps `/etc/lvgl-panel.env` and restarts the panel. Adjust the first line if you cloned somewhere else. The hub never takes a panel back to an older version, so a panel built this way stays as it is until the integration is newer.

### Releasing a version

1. Set the same new version in `custom_components/lvgl_panels/manifest.json` and `device/core/version.h`.
2. Merge that into `main`.

The **Release** workflow then builds the panel for each system and publishes the GitHub release `v<version>`, tag included, with the builds and their checksums. HACS offers the release as the new version of the integration, and Pi panels follow it. There is nothing to tag by hand.

A merge that does not change the version publishes nothing: its changes go out with the next version. Pushing a tag or creating the release on GitHub's website still works, but only for the version that is in the code; a tag for any other version fails with a message saying so.

## Settings

There are two places for settings, and they do different jobs.

### Global entries: the integration's Configure button

**Settings > Devices & services > LVGL Panels > Configure** holds entries that are the same for every panel:

| Menu | What you choose | If left empty |
| --- | --- | --- |
| **Weather** | The weather entity, and optionally a rain forecast sensor | A weather entity with the `LVGL panel` label, else the first one. Without a rain sensor, rain comes from the weather entity's hourly forecast |
| **Music** | Whether the hub skips a track that fails (see [When a track fails](#when-a-track-fails)) | On |
| **Energy** | Sensors for grid, solar and battery energy, live power, and gas and water meters | Home Assistant's Energy dashboard is used |
| **Car** | One entity for each value on the car page, plus start and stop charging | The page asks you to choose them |
| **Watch winder** | One entity for each value on the watch winder page, plus start and stop | The page asks you to choose them |

### Panel entries: each panel's own Configure button

Every panel that connects appears in the list under the integration, with its own **Configure** button. There you set, for that panel alone:

| Setting | Meaning | Default |
| --- | --- | --- |
| Thermostats | The zones on the climate page, in order | From the panel's area and the label |
| Music players | The players on the music page, in order. The first is the one the panel starts on | Every Music Assistant player, own room first, groups before single speakers |
| Also list the speakers of a group | Lists the speakers of a Music Assistant group as players too. Only applies when no music players are chosen | Off: the group stands for its speakers |
| Rooms on the lights page | Which rooms with labelled lights are offered, in order | Every room with labelled lights, own room first |
| Favourite lights and scenes | Shown together as a Favourites room | None |
| Screen timeout | Seconds without touch before the clock and weather screen; 0 keeps the pages up. The screen stays on the pages while this panel is playing music, and the count starts afresh when the music stops or is paused | 120 |
| Sleep timer | Seconds on the clock and weather screen before the screen turns off; 0 never | 0 |
| Brightness by day | Used while the sun is up | 80% |
| Brightness at night | Used while the sun is down | 20% |

Saving restarts the hub and republishes everything. Deleting a panel from the list forgets it and clears its topics; it reappears if it connects again.

## How panels appear

A panel announces itself on `<base>/panel/<id>/hello`. The hub then:

- Creates a device for the panel, with its hardware model and firmware version.
- Adds a **Connectivity** sensor (from the panel's last-will status topic) and a **Firmware** sensor.
- Adds the [screen controls](#screen-controls): a **Screen** light, an **Automatic brightness** switch and a **Screen saver** select.
- Publishes the panel's retained config on `<base>/panel/<id>/config`.

Panels are remembered across restarts and show as disconnected until they report in.

## Climate page

A panel that lists the `climate` page gets a retained view model on `<base>/panel/<id>/state/climate`. You choose what it shows with standard Home Assistant features, not entity IDs:

1. **Assign the panel's device to an area.** Thermostats in that area become the panel's first zones.
2. **Add thermostats from other rooms** by giving them a label named `LVGL panel` (label ID `lvgl_panel`).

Up to four zones are sent. Each zone carries an opaque `key` instead of an entity ID:

```json
{"unit":"°C","zones":[{"key":"3f9a1c2e","name":"Living room","available":true,
  "current":20.5,"target":21.0,"min":7,"max":30,"step":0.5,"mode":"heat",
  "modes":["off","heat"],"action":"heating","preset":"home",
  "presets":["home","away"],"humidity":48}]}
```

Changes within 200 ms are merged into one message, and nothing is sent if the view model did not change.

A panel changes things by publishing an intent on `<base>/panel/<id>/cmd`:

```json
{"id":"c1","page":"climate","action":"set_target","key":"3f9a1c2e","value":21.5}
```

On the panel, the plus and minus buttons send `set_target`. The mode at the top of the dial opens a list of the zone's modes and sends `set_mode`; the power button beside it sends `set_mode` with `off`, or, when the zone is off, with the first of heat, auto, heat/cool and cool that the zone has. The power button appears only for zones that have an off mode. Presets are not on the panel yet.

![Choosing a mode](docs/images/climate-modes-en.png)

Actions are `set_target`, `set_mode` and `set_preset`. The hub checks that the key belongs to one of that panel's zones and that the value is allowed, makes the service call, and replies on `<base>/panel/<id>/ack` with `{"id":"c1","ok":true}` or `{"id":"c1","ok":false,"error":"out_of_range"}`.

## Music page

The music page works through Home Assistant's [Music Assistant integration](https://www.home-assistant.io/integrations/music_assistant), which must be set up. A panel that lists the `music` page is offered every Music Assistant player (up to eight), with players in the panel's own area first and, within an area, groups before single speakers.

- **Groups made in Music Assistant** are players of their own. While a panel offers such a group, the speakers in it are left off that panel's list: music started on one of them by itself takes it out of the group, and the rest of the group plays on with something else. Turn on **Also list the speakers of a group** for a panel to list them anyway. When music is then started on a speaker whose group is playing, the panel says that the speaker left its group.
- **Names** are Music Assistant's own names for the players, so a panel and Music Assistant call a speaker the same thing.
- **Keys** are made from each player's fixed ID, not from its entity ID or its name. A speaker that is renamed in its maker's app, in Music Assistant or in Home Assistant stays the same player to a panel. A player chosen in a panel's settings is followed when its entity ID is changed. A group that is deleted and made again is a new player and has to be chosen again.
- **Paused** is shown as paused: the title greys out and a badge says so, where the equaliser has come to rest.

| Topic | Carries |
| --- | --- |
| `<base>/panel/<id>/state/music` | The players this panel offers, in order: `{"players":[{"key","name"}]}` |
| `<base>/shared/media/<player key>/state` | One player's state, published once for all panels: `state`, `title`, `artist`, `album`, `duration`, `position`, `position_at`, `volume`, `muted`, `available`, `image`, `can_group`, `group`, `leader` |
| `<base>/shared/media/library` | `favourites`, `playlists`, `radio` and `audiobooks`, each a list of `{"key","name","kind"}` (up to 200). Anything beyond that is reached with search |

The library is read with Music Assistant's `get_library` action when the hub starts, every 30 minutes, and when a panel asks. Favourites are the favourite playlists, radio stations, albums and audiobooks. Audiobooks come from whichever sources Music Assistant has for them, such as Audible or Audiobookshelf; Music Assistant resumes a book where it was left.

Intents use `"page":"music"` and the player's key:

| Action | Value |
| --- | --- |
| `play`, `pause`, `next`, `previous` | none |
| `set_volume` | 0 to 100 |
| `mute` | `true` or `false` |
| `play_item` | an item key from the library or from search results. The item replaces the player's queue and starts at once |
| `join`, `unjoin` | the key of another of the panel's players, to add to this player's group or take out of it |
| `refresh_library` | none |
| `search` | the text to search for, 2 to 60 characters. No player key is needed |

The ack for `play_item` carries the item's name in `message`, and the panel shows it, so you can see which item the hub started. A stream that reports no title shows the name of the item that was started.

The page follows the music: when a player starts and the one on show is not playing, the panel shows the one that started. This covers music started from the Music Assistant app, a voice assistant or an automation. A player that is playing is never replaced on screen this way; choose another from the player list. The list shows what each player is playing.

A stream with no title shows the station name when the player reports one, else the name of the item started from a panel, else "Playing".

### Search

The browse view has a keyboard button that opens search: a text box, an on-screen keyboard, and the results.

![Music search](docs/images/music-search-en.png)

- The panel asks the hub after a short pause in typing, or at once when the tick key is pressed. The tick also puts the keyboard away so the whole list shows; tap the text box to bring it back.
- The hub calls Music Assistant's `search` action, which covers the library and the streaming providers, for up to six each of artists, albums, tracks, playlists, radio stations and audiobooks.
- Results are sent once, only to the panel that asked, on `<base>/panel/<id>/search`:

  ```json
  {"query":"miles d","results":[{"key":"a1b2c3d4","name":"Kind of Blue","sub":"Miles Davis","kind":"album"}]}
  ```

- The pills above the results filter by kind on the panel; no new search is made.
- Tapping a result plays it on the selected player, like any other item. The hub remembers the last 300 items found, so an old result can still be played.

The keyboard is the graphics library's own, with letters, digits and common punctuation. Names with accented letters show a box for each letter the panel's font lacks.

### Playing in several rooms

Speakers can be made to play the same music in step, as with "Group members" in Music Assistant.

![Players and their group](docs/images/music-group-en.png)

- Choosing a player and grouping players are two separate views, so a touch on a player in the list only ever chooses it.
- Open the player list and touch "Group speakers". The view is headed by the speaker that leads the group. "Players in group" are those playing in step with it; "Players" are those that could join. Touch a row to add that speaker or take it out.
- If the player on show follows another speaker, the view shows that leader's group, with the player on show in it, so it can be taken out.
- The tick changes when Home Assistant reports the new group, usually within a second. Until then the box shows that the change is under way.
- The view of what is playing shows the size of the group beside the player's name, for example "Living room +1".
- A panel can group only the players it offers.
- A group made in Music Assistant is a player like any other. With it chosen, the view offers the other players to play in step with it, and to take out again. The speakers the group is made of are not listed: they always play with it. Another group is never offered, as a group follows nobody.

How it works:

1. Each player's state carries `can_group` (the player can take others along), `joinable` (the keys of the players that can be put in step with it), `group` (the keys of the players in step with it now, without the speakers a Music Assistant group is made of) and `leader` (the key of the player it follows, if it follows another).
2. `join` and `unjoin` become Home Assistant's `media_player.join` and `media_player.unjoin`. If the player on show itself follows another, the newcomer joins that group's leader.
3. Which speakers can play together is up to Music Assistant: as a rule only speakers of the same kind. If it refuses, the panel shows its message.

Whether a Music Assistant group can take other players along is up to Music Assistant and the kind of group. Where it cannot, the view is not offered for that group.

### When a track fails

Music Assistant skips an item it cannot load. A stream that breaks off part-way, or a speaker that gives up, leaves the player stopped with the rest of its queue unplayed. The hub watches for that:

1. A player that was playing stops, and is neither paused nor turned off.
2. The hub waits three seconds, so that a change of track or of group is not taken for a failure.
3. If the player is still stopped, the hub asks Music Assistant for its queue (`music_assistant.get_queue`). With nothing left to play, the queue has simply finished.
4. Otherwise the hub starts the next item and tells the panels that offer the player: the title of the track that was cut short, and "Could not be played. Skipped to the next."
5. After three skips within two minutes the player is left stopped, with a warning: by then it is the provider or the connection that fails, not one track.

What is never treated as a failure:

- a stop within 15 seconds of a command a panel sent to that player;
- a stop caused by an action in Home Assistant (a dashboard, an automation or a voice command), which Home Assistant marks on the state;
- a pause, a player that is turned off, and a player that was paused before it stopped.

A stop pressed in Music Assistant's own app cannot be told apart from a failure, so the music carries on with the next item; pause it there instead, or turn the watchdog off under **Configure > Music**. A speaker that becomes unreachable while playing is not skipped: if it stays away for 20 seconds, the panels say that it cannot be reached.

The watchdog adds no polling. It looks at state changes the hub already receives for the music page, and only asks for the queue after such a stop.

### Which panel sent a command

To Home Assistant and to Music Assistant every panel is the hub, so their logs cannot say which panel paused the music. The hub keeps its own record of the last 100 commands: the time, the panel, the page, the action, what it was aimed at and whether it worked. What was typed into a search is not kept.

- **Download it:** Settings > Devices & services > LVGL Panels > the three dots > Download diagnostics. The list is under `commands`, newest last.
- **In the log:** each command is also written to Home Assistant's log at info level, as `Panel <id> sent music.pause for Group Living Room`.

The record is kept in memory and is empty after Home Assistant restarts.

### Album art

The now-playing view shows the cover of what is playing as the backdrop of the page. The cover stands on the left, as tall as the page, and dissolves to the right into a faint, blurred copy of itself that fills the rest of the page, so it has no edge. The equaliser stands over it. Without a cover the page shows a card with the drawn disc.

![Album art](docs/images/music-art-en.png)

The panel fetches the picture itself, so Home Assistant does no work for it and no picture travels over MQTT:

1. The hub adds `image` to the player's state: the address of the cover, or `null`. It uses the player's own address for the picture. For Music Assistant that is its server's picture service, which needs no login; the hub asks it for a 512-pixel JPEG (the service accepts only a few fixed sizes) by setting `size` and `fmt` in the address.
2. The panel fetches that address, decodes the JPEG or PNG and takes the middle square. From it the panel makes the backdrop once per cover: the cover at the height of the page, and the blurred copy behind the rest. A dark cover is brightened for the copy so that it still colours the page.

What this needs and where it stops:

- **Panels must be able to reach the Music Assistant server** (by default port 8095) over HTTP, and the web for covers that streaming services host themselves.
- **Home Assistant's own proxied picture address is never sent to a panel.** It carries an access token and works only through Home Assistant. A player whose only picture is that one shows the disc.
- **The picture is fetched once per cover**, in the background; the title changes first and the cover follows. A cover that cannot be fetched leaves the disc and is not retried until the track changes. The reason is written to the panel's log.
- **Not shown:** covers in the browse lists and in search results.
- The Raspberry Pi and simulator builds have this when libcurl is present at build time; a build without it leaves the disc. An ESP32 build would need its own fetcher.

Not built yet: filtering playlists by provider.

### Feedback on the panel

Every intent is acknowledged on `<base>/panel/<id>/ack`. The panel shows a short message at the bottom of the screen when an intent is refused or fails (with Home Assistant's own error text where there is one), when no acknowledgement arrives within five seconds (thirty for music, where starting a stream can take a while), and when it is not connected. The hub also writes each refusal and failure to the Home Assistant log.

## Lights page

The lights page shows only the lights, covers (blinds, shutters, curtains) and scenes you give a label named after the panel. It shows one room at a time, opens on the panel's own room and has a switcher to the other rooms, so a panel is not limited to the room it hangs in.

To add lights to a panel:

1. Find the panel's ID: it is in the name of the panel's device in Home Assistant (for example `sim-0001`), and the panel shows it on the lights page while it has no lights.
2. In **Settings → Areas, labels & zones → Labels**, create a label with that ID as its name. Case, spaces and punctuation do not matter: `Sim 0001` matches too.
3. Give the label to each light, cover and scene the panel should show.

A light can carry the labels of several panels. A panel with no labelled lights shows none.

A light group made as a helper is a light like any other: give the group the label to show it as one light. The group's members show too if they carry the label, even when the group hides them from Home Assistant's dashboards. The older `group.` entities are not lights and are not shown.

![Lights page](docs/images/lights-en.png)

- **Rooms:** each Home Assistant area with labelled lights or covers (up to eight rooms, with twelve lights, eight covers and four scenes each). The panel's own area comes first.
- **Favourites:** lights and scenes chosen as favourites in the panel's settings appear together as a "Favourites" room, second in the list, whether or not they carry the label. Labelled lights that are in no area appear there too.
- **Tap** a light to toggle it. **Press and hold** a light to open brightness, warmth and, for colour bulbs, colour and colour strength.
- **Scenes** in the room appear as buttons along the top, next to **All off**.
- **Covers** in the room stand after its lights, each with open, stop and close and how far open it is. The button for the direction a cover is moving in is lit. Touch the tile itself for a position slider, and a tilt slider for blinds that have one; a cover that only opens and closes has no such view. The two arrows beside **All off** open or close every cover in the room. A room with covers and no lights is offered too.
- A room with more tiles than fit can be scrolled.

![A cover's own view](docs/images/cover-en.png)

| Topic | Carries |
| --- | --- |
| `<base>/panel/<id>/state/lights` | The rooms this panel offers, in order: `{"rooms":[{"key","name","kind"}]}` |
| `<base>/shared/lights/<room key>/state` | One room's lights, covers and scenes, as offered to one panel. The room key is different for each panel |

Each light carries `key`, `name`, `available`, `on`, `brightness` (1 to 100), `supports` (`brightness`, `color_temp`, `color`), `color_temp`, `min_temp`, `max_temp` (kelvin) and `hs`.

Intents use `"page":"lights"`:

| Action | Key | Value |
| --- | --- | --- |
| `toggle` | light | none |
| `set_brightness` | light | 0 to 100 (0 turns the light off) |
| `set_color_temp` | light | kelvin, within the light's range |
| `set_color` | light | `[hue 0-360, saturation 0-100]` |
| `scene` | scene | none |
| `all_off` | room | none |
| `cover_open`, `cover_close`, `cover_stop` | cover | none |
| `cover_position`, `cover_tilt` | cover | 0 (closed) to 100 (open) |
| `covers_open`, `covers_close` | room | none |

Each cover carries `key`, `name`, `available`, `state` (`open`, `closed`, `opening`, `closing`), `position` and `tilt` (0 to 100, or `null`) and `supports` (`position`, `stop`, `tilt`). An intent the cover does not support is refused with `not_supported`.

## Car page

![Car page](docs/images/car-en.png)

The page shows the battery level as a ring with the charge limit marked, and a drawing of the car whose battery fills to the same level. When the car is plugged in the charger and cable appear, and while it charges the energy is shown moving along the cable. Below are charging power, the charge limit and when charging finishes, with start and stop. Choose the entity behind each value under the integration's **Configure > Car**. If only a start entity is chosen and it is a switch, stop turns that switch off.

One retained message on `<base>/shared/ev/state` carries `soc_pct`, `range`, `range_unit`, `status`, `plugged`, `charging`, `power_w`, `limit_pct`, `finish_at` (a timestamp) or `finish_min` (minutes left), `can_start` and `can_stop`. Intents use `"page":"ev"` with the action `start` or `stop`.

## Notifications

A panel shows a notification as a banner over whatever is on screen. A bell in the status bar counts the ones not yet read and opens a list of the last ten. Each one in the list has a button that removes it, and **Clear all** empties the list. The idle screen keeps showing the unread ones after the banner has gone, until the list has been opened.

![A notification](docs/images/notification-en.png)

There are three ways to send one:

- **A notify entity for each panel** (for example `notify.panel_sim_0001`) and **one for all panels** (`notify.all_panels`). Use them with the standard `notify.send_message` action, with a message and an optional title.
- **The `lvgl_panels.send_notification` action**, which adds a level:

  | Field | Meaning |
  | --- | --- |
  | `message` | The text to show (required, up to 240 characters) |
  | `title` | A short heading (up to 60 characters) |
  | `level` | `info` (default), `warning` or `alert` |
  | `device_id` | The panels to show it on; leave out for all panels |

  ```yaml
  action: lvgl_panels.send_notification
  data:
    title: Water leak
    message: Moisture detected under the kitchen sink
    level: alert
  ```

- **Car alerts**, sent by the hub itself when the car is plugged in and when charging starts, finishes or stops before the charge limit. Turn them off under **Configure > Car**. Each panel shows them in its own language.
- **Music alerts**, sent by the hub to the panels that offer a player: a track that was skipped (`music_track_skipped`), playback left stopped after several failures (`music_stopped`), a speaker that cannot be reached (`music_player_unavailable`) and a speaker that left its group (`music_left_group`). The title is the track or the player; the text is the panel's own, in its language.

How a panel treats each level:

| Level | Banner | Sleeping screen |
| --- | --- | --- |
| `info`, `warning` | Disappears after eight seconds, or when tapped | Woken by day. At night the screen stays off and the notification waits in the list |
| `alert` | Stays until tapped | Always woken |

A woken screen turns off again after its usual sleep time. Night is when the sun is below the horizon, as for brightness.

Notifications are sent once on `<base>/panel/<id>/notify` and are not retained, so a panel that is offline at that moment does not receive them. The list is kept in the panel's memory and is empty after a restart. There is no sound and there are no buttons on a notification.

```json
{"id":"n7","level":"alert","wake":true,"title":"Water leak","message":"Moisture detected under the kitchen sink"}
```

The hub's own notifications carry a `code` (for example `car_charging_finished` or `music_track_skipped`) instead of text, which the panel translates. A music code may come with a `title`.

## Display behaviour

Each panel's screen timeout, sleep timer and brightness are published on `<base>/panel/<id>/state/display`:

```json
{"night":false,"brightness":80,"auto":true,"saver":"auto","idle_after_s":120,"sleep_after_s":0}
```

Brightness switches between the day and night values at sunrise and sunset, unless it was set from Home Assistant (`auto` is then false). The first touch on a sleeping screen only wakes it. The simulator has no backlight, so it darkens the picture instead.

### Screen controls

Each panel, Raspberry Pi or ESP32, has three entities for its screen. They are unavailable while the panel is offline.

| Entity | What it does |
| --- | --- |
| **Screen** (light) | Off turns the screen off, on turns it back on. Its brightness sets the screen's brightness, 1 to 100%. |
| **Automatic brightness** (switch) | On: the brightness follows the panel's day and night levels. Off: the brightness set from Home Assistant holds, through day and night. |
| **Screen saver** (select) | Which idle screen shows: Automatic (by day and night), Clock and weather, Ring clock, or None, which keeps the pages up. |

- **Brightness is one or the other:** setting the Screen's brightness turns Automatic brightness off. Turning it back on returns to the day or night level.
- **Screen off:** a touch on the panel turns the screen on again, and the Screen entity follows: its state is what the panel reports. An automation can use that to notice someone at the panel.
- **Ring clock:** needs energy data and a screen at least 480 wide; without them the clock and weather show instead.
- **Kept:** the brightness and the screen saver choice survive restarts of the panel and of Home Assistant.

The hub turns the screen on or off with `{"on":false}` on `<base>/panel/<id>/screen/set` (not retained). The panel reports its screen on `<base>/panel/<id>/screen` (retained), also when a touch or the sleep timer changes it.

### Information screen

![Information screen](docs/images/info-en.png)

A hidden screen for whoever looks after the panel. Tap the top right corner of the screen three times within two seconds, on any page. It closes with the X, or by itself after a minute.

- **Panel:** name in Home Assistant, ID, hardware, the panel's version beside the hub's (the integration's) and whether the two are in sync, and how long it has been running. A Raspberry Pi also shows the outcome of its last update, an ESP32 its free memory.
- **Network:** Wi-Fi or wired, the network's name, signal strength, IP address, MAC address and host name.
- **Home Assistant:** whether the panel is connected, the broker, for how long, how often it reconnected and when data last arrived.
- **Screen:** the brightness and whether it is the day level, the night level or set from Home Assistant (HA), the screen saver, and the two timers.
- **Data updated:** when each kind of data last arrived. Most data is only sent when it changes, so an old time is not a fault by itself; the times turn amber when the panel is not connected.

## Watch winder page

![Watch winder page](docs/images/winder-en.png)

The page shows today's turns against the daily target, clockwise and counter-clockwise counts, the current cycle, the next cycle and interval, the schedule, and start and stop. Choose the entity behind each value under the integration's **Configure > Watch winder**; a value with no entity is shown as `--`, and the start and stop buttons only appear if an entity is chosen for them.

One retained message on `<base>/shared/winder/state` carries `status`, `running`, `turns_today`, `turns_target`, `turns_cw`, `turns_ccw`, `cycle_turns`, `cycle_target`, `next_cycle`, `interval`, `schedule_start`, `schedule_end`, `can_start` and `can_stop`. Intents use `"page":"winder"` with the action `start` or `stop`; a button entity is pressed, anything else is turned on.

## Energy page

The energy page is laid out like Home Assistant's energy distribution card, three columns by three rows: solar and gas along the top, the grid and the home in the middle, the battery and water along the bottom. It reads the same sources as the Energy dashboard, so there is nothing to configure: set up the Energy dashboard in Home Assistant and the page fills in.

![Energy page](docs/images/energy-en.png)

- **Sources:** the grid, solar, battery, gas and water entries of the Energy dashboard, or the sensors chosen under the integration's **Configure > Energy**. Solar and battery only appear if they are configured.
- **Today:** totals since midnight from Home Assistant's long-term statistics, refreshed every 5 minutes on `<base>/shared/energy/today`.
- **Now:** live power on `<base>/shared/energy/live`, at most once every 5 seconds. It needs power sensors in the Energy dashboard's configuration; without them the "Now" list is left out.
- **Circles:** each shows today's energy and, with live power, the power now in larger type. For the grid and the battery an arrow says which way the power is going.
- **Lines:** a line that is carrying power now is drawn in its source's colour, with a dot travelling along it. Without live power, the lines used at any point today are marked.
- **Home ring:** the ring round the home is divided by where today's energy came from: the sun, the grid and the battery.
- **Gas and water:** today's use, in smaller circles joined to the home when the Energy dashboard has a gas or water source, and listed under "Today". Gas metered as energy is shown in kWh; gas metered as volume in m³ (ft³ on a US-customary system); water in litres (gallons). The panel writes m³ as "m3". With several gas meters, those in a different kind of unit from the first are left out, as energy and volume cannot be added.
- **Using your own sensors:** filling any field under **Configure > Energy** replaces the Energy dashboard for every source, so gas and water must then be chosen there too. Each field takes several sensors, which are added up.
- **A meter with two tariffs** (a Dutch smart meter, for example): the Energy dashboard handles it when both tariffs are added there as grid consumption, and both return tariffs as return to grid. With your own sensors, choose both tariff totals for grid import and both for grid export. Use the meter's running totals, not daily utility meters.
- **Power used and returned as two sensors:** choose the power used as grid power and the power returned as "Grid power returned"; the panel shows the difference.
- **Not shown:** individual devices.

## Weather and idle screen

Every panel shows the weather in its status bar and on its idle screen, which appears after two minutes without touch. The idle screen has two layouts.

The idle screen stays away while the panel itself is playing music: that is, while the player the music page is set to is playing. A player the page only switched to because music started on it elsewhere does not count, until it is worked from the panel (play, pause, volume, or choosing something to play). When the music stops, the idle screen appears as usual. A screen that is set to go dark still goes dark.

**By day:** a large clock and the date, the weather, and the chance of rain for the next four hours. Each bar's fill is in true proportion (a full bar is 100%), with a sliver for any chance above nothing so a small one still shows. On the right are up to three lines on what matters now: what is playing, the newest unread notification (with the number of other unread ones, such as +2), and the car's charge. The background follows the sky: blue on a clear day, slate under cloud.

![Idle screen by day](docs/images/idle-en.png)

**At night, when there is energy data:** a clock inside a ring that fills with the seconds, beside a card that changes every eight seconds between the unread notifications, the weather, what is playing, today's energy and the car. A card is skipped while it has nothing to show. A notification that comes in turns the card to the notifications at once, where it stays for twenty seconds. Without energy data the day layout is used at night too, in night colours. Night is when the sun is below the horizon, as for brightness.

![Idle screen at night](docs/images/idle-night-en.png)

Both keep moving so that nothing burns in: the content drifts slowly all the time, and at night the clock and the card swap sides every five minutes.

The hub publishes one retained message on `<base>/shared/weather`:

```json
{"available":true,"condition":"rainy","is_day":true,"temp":11.5,"unit":"°C",
  "high":14,"low":6,"rain_next_hours":[{"at":1796403600,"mm":0.3,"probability":40,"temp":11}]}
```

- **Which weather entity:** a weather entity with the `LVGL panel` label is used; without one, the hub takes the first weather entity alphabetically.
- **Rain bars:** the next four hours come from the entity's hourly forecast, starting with the current hour. Bar height is the chance of rain, with the forecast temperature under each hour. If the forecast has no chance of rain, the height shows the amount instead. If the integration has no hourly forecast, the bars are left out.
- **Rain from a sensor:** some weather integrations, Buienradar among them, have no hourly forecast, so the bars would be missing. Choose a **rain forecast sensor** under **Configure > Weather** instead: a sensor whose `data` attribute holds Buienradar's rain text (`077|10:05 000|10:10 ...`, one value for every five minutes of the next two hours), such as the one from the Neerslag App integration. The hub turns it into four bars of half an hour each, with the heaviest rain in each half hour in millimetres an hour. This data has no chance of rain, so the bars show the amount (a full bar is 4 mm an hour) under the heading "Rain, mm an hour". If the sensor has no usable data, the hourly forecast is used.
- **High and low:** from the daily forecast, when the integration has one.
- **Updates:** when the weather entity or the rain sensor changes, at sunrise and sunset, and every 10 minutes.

## Pages with nothing to show

A page is left out of the swipe order, and loses its dot, while it has nothing to show: the car page until the car is set up, the lights page until a light carries this panel's label, and so on. It comes back by itself as soon as it has something. If every page is empty the first one stays, with its hint.

The panel decides this from the state it receives, so nothing needs configuring.

## Device app and simulator

The panel app lives in [`device/`](device/README.md): a core shared by every kind of panel, and a thin layer for each platform. The Raspberry Pi and the desktop simulator run the same program.

![Climate page](docs/images/climate-en.png)

![Music page](docs/images/music-en.png)

## Try it without hardware

`tools/fake_panel.py` pretends to be a panel:

```bash
pip install paho-mqtt
python tools/fake_panel.py --host <broker> --user <user> --password <password>
```

A device named **Panel sim-0001** appears in Home Assistant, and the script prints everything the hub sends back: the config, then the climate view model once the device is in an area with a thermostat.

To send an intent, add `--set-target <key> <temperature>` with a key from the printed view model.

## Removal

1. To remove one panel, open its device page and choose **Delete**. The hub forgets the panel and clears its retained config from the broker.
2. To remove the hub, go to **Settings > Devices & services > LVGL Panels**, open the menu and choose **Delete**.
3. If installed through HACS, remove **LVGL Panels** in HACS, then restart Home Assistant. If installed manually, delete `custom_components/lvgl_panels` and restart.

## Development

```bash
pip install -r requirements_test.txt
ruff check . && ruff format --check .
pytest --cov
```

The integration tracks the Home Assistant [integration quality scale](https://developers.home-assistant.io/docs/core/integration-quality-scale/) and targets Bronze. Rule status is in `custom_components/lvgl_panels/quality_scale.yaml`.

## Credits

The panel's icons are from [Material Design Icons](https://pictogrammers.com/library/mdi/) by Pictogrammers, used under the Apache License 2.0. `tools/make_icon_font.py` renders the chosen icons into the fonts in `device/core/fonts/`.

Covers are decoded with [stb_image](https://github.com/nothings/stb) by Sean Barrett, which is in the public domain, and fetched with [libcurl](https://curl.se/libcurl/).

## Licence

See [LICENSE](LICENSE).
