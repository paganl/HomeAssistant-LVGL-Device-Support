# LVGL Panels for Home Assistant

A platform for wall-mounted touch panels that run an [LVGL](https://lvgl.io) interface on a Raspberry Pi or ESP32 and are driven by Home Assistant.

Panels are thin renderers. A single hub inside Home Assistant (this custom integration) maps entities to small, page-shaped payloads and exchanges them with the panels over MQTT. No panel ever knows an entity ID or holds a Home Assistant token.

The full design is in [docs/architecture.md](docs/architecture.md).

## Status

Early development. This release contains the foundation of the hub:

| Part | State |
| --- | --- |
| Hub: config flow, panel registration, availability, retained config | Working, tested |
| Hub: page view models (climate, music, lights, energy, EV, watch winder) | Not started |
| Hub: commands from panels | Not started |
| Hub: adoption with pairing code | Not started (panels are registered as soon as they announce themselves) |
| Device app and desktop simulator | Not started |

## Prerequisites

- Home Assistant 2025.1 or later.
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

## How panels appear

A panel announces itself on `<base>/panel/<id>/hello`. The hub then:

- Creates a device for the panel, with its hardware model and firmware version.
- Adds a **Connectivity** sensor (from the panel's last-will status topic) and a **Firmware** sensor.
- Publishes the panel's retained config on `<base>/panel/<id>/config`.

Panels are remembered across restarts and show as disconnected until they report in.

## Try it without hardware

`tools/fake_panel.py` pretends to be a panel:

```bash
pip install paho-mqtt
python tools/fake_panel.py --host <broker> --user <user> --password <password>
```

A device named **Panel sim-0001** appears in Home Assistant, and the script prints the config the hub sends back.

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

## Licence

See [LICENSE](LICENSE).
