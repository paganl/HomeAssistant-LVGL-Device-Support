"""Tests for the energy page: Energy dashboard sources, totals and live power."""

from __future__ import annotations

from datetime import timedelta
import json
from unittest.mock import AsyncMock, patch

from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    async_fire_mqtt_message,
    async_fire_time_changed,
)

from custom_components.lvgl_panels.pages import energy
from homeassistant.core import HomeAssistant
from homeassistant.util import dt as dt_util

HELLO = {
    "contract": 1,
    "hw": "simulator",
    "fw": "0.0.1",
    "screen": [800, 480],
    "pages": ["energy"],
    "languages": ["en"],
}
TODAY = "lvgl/shared/energy/today"
LIVE = "lvgl/shared/energy/live"
SOURCES = energy.EnergySources(
    grid_import=["sensor.import"],
    grid_export=["sensor.export"],
    solar=["sensor.solar"],
    battery_in=["sensor.battery_in"],
    battery_out=["sensor.battery_out"],
    grid_power=["sensor.grid_power"],
    solar_power=["sensor.solar_power"],
    battery_power=["sensor.battery_power"],
)
CHANGES = {
    "sensor.import": 6.04,
    "sensor.export": 1.5,
    "sensor.solar": 8.26,
    "sensor.battery_in": 2.0,
    "sensor.battery_out": 1.2,
}


async def _tick(hass: HomeAssistant, seconds: int = 1) -> None:
    async_fire_time_changed(hass, dt_util.utcnow() + timedelta(seconds=seconds))
    await hass.async_block_till_done()


def _published(mqtt_mock, topic: str) -> list:
    return [
        json.loads(call.args[1])
        for call in mqtt_mock.async_publish.call_args_list
        if call.args[0] == topic
    ]


async def _change(hass: HomeAssistant, statistic_ids: list[str]) -> float:
    return sum(CHANGES[statistic_id] for statistic_id in statistic_ids)


async def _setup(
    hass: HomeAssistant, entry: MockConfigEntry, pages: list[str] | None = None
) -> None:
    hass.states.async_set("sensor.grid_power", "0.35", {"unit_of_measurement": "kW"})
    hass.states.async_set("sensor.solar_power", "2400", {"unit_of_measurement": "W"})
    hass.states.async_set("sensor.battery_power", "-500", {"unit_of_measurement": "W"})
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    hello = HELLO | ({"pages": pages} if pages else {})
    async_fire_mqtt_message(hass, "lvgl/panel/sim-0001/hello", json.dumps(hello))
    await hass.async_block_till_done()
    await _tick(hass)


async def test_today_and_live(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """Today's totals and live power are published once for all panels."""
    with (
        patch.object(energy, "async_load_sources", AsyncMock(return_value=SOURCES)),
        patch.object(energy, "_async_change_today", _change),
    ):
        await _setup(hass, config_entry)

        assert _published(mqtt_mock, TODAY)[-1] == {
            "available": True,
            "has_grid": True,
            "gas": None,
            "water": None,
            "has_solar": True,
            "has_battery": True,
            "has_export": True,
            "import_kwh": 6.0,
            "export_kwh": 1.5,
            "solar_kwh": 8.3,
            "battery_in_kwh": 2.0,
            "battery_out_kwh": 1.2,
            "consumption_kwh": 12.0,
        }
        assert _published(mqtt_mock, LIVE)[-1] == {
            "available": True,
            "grid_w": 350,
            "solar_w": 2400,
            "battery_w": -500,
            "home_w": 2250,
        }
        payloads = [call.args[1] for call in mqtt_mock.async_publish.call_args_list]
        assert not any("sensor." in payload for payload in payloads)


async def test_live_power_is_throttled(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Rapid power changes give one publish per interval."""
    with (
        patch.object(energy, "async_load_sources", AsyncMock(return_value=SOURCES)),
        patch.object(energy, "_async_change_today", _change),
    ):
        await _setup(hass, config_entry)
        mqtt_mock.async_publish.reset_mock()

        for watts in ("2500", "2600", "2700"):
            hass.states.async_set(
                "sensor.solar_power", watts, {"unit_of_measurement": "W"}
            )
        hass.states.async_set("sensor.battery_power", "unavailable")
        hass.states.async_set("sensor.grid_power", "oops")
        await hass.async_block_till_done()
        await _tick(hass, seconds=2)
        assert not _published(mqtt_mock, LIVE)

        await _tick(hass, seconds=6)
        published = _published(mqtt_mock, LIVE)
        assert len(published) == 1
        assert published[0] == {
            "available": True,
            "grid_w": None,
            "solar_w": 2700,
            "battery_w": None,
            "home_w": 2700,
        }


async def test_totals_are_refreshed(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Today's totals are fetched again on a timer."""
    with (
        patch.object(energy, "async_load_sources", AsyncMock(return_value=SOURCES)),
        patch.object(energy, "_async_change_today", _change),
    ):
        await _setup(hass, config_entry)
        with patch.dict(CHANGES, {"sensor.solar": 9.0}):
            await _tick(hass, seconds=6 * 60)
        assert _published(mqtt_mock, TODAY)[-1]["solar_kwh"] == 9.0


async def test_energy_not_configured(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Without an Energy dashboard the page is told there is nothing to show."""
    await _setup(hass, config_entry)
    assert _published(mqtt_mock, TODAY)[-1] == {"available": False}
    assert _published(mqtt_mock, LIVE)[-1] == {"available": False}


async def test_panel_without_energy_page(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Energy is not published when no panel shows the page."""
    with patch.object(
        energy, "async_load_sources", AsyncMock(return_value=SOURCES)
    ) as load:
        await _setup(hass, config_entry, pages=["climate"])
        await _tick(hass, seconds=6 * 60)
    load.assert_not_called()
    assert not _published(mqtt_mock, TODAY)


async def test_sources_from_energy_dashboard(hass: HomeAssistant) -> None:
    """The Energy dashboard's configuration is turned into sources."""
    assert not (await energy.async_load_sources(hass)).configured

    hass.config.components.add("energy")
    manager = type("Manager", (), {})()
    manager.data = {
        "energy_sources": [
            {
                "type": "grid",
                "flow_from": [{"stat_energy_from": "sensor.import"}],
                "flow_to": [{"stat_energy_to": "sensor.export"}],
                "power": [{"stat_rate": "sensor.grid_power"}, {}],
            },
            {
                "type": "solar",
                "stat_energy_from": "sensor.solar",
                "stat_rate": "sensor.solar_power",
            },
            {"type": "solar", "stat_energy_from": "sensor.solar_2"},
            {
                "type": "battery",
                "stat_energy_from": "sensor.battery_out",
                "stat_energy_to": "sensor.battery_in",
                "stat_rate": "sensor.battery_power",
            },
            {"type": "gas", "stat_energy_from": "sensor.gas"},
            {"type": "water", "stat_energy_from": "sensor.water"},
            {"type": "water", "stat_energy_from": "sensor.water_2"},
            {"type": "water"},
        ]
    }
    with patch(
        "homeassistant.components.energy.data.async_get_manager",
        AsyncMock(return_value=manager),
    ):
        sources = await energy.async_load_sources(hass)
    assert sources.configured
    assert sources.grid_import == ["sensor.import"]
    assert sources.grid_export == ["sensor.export"]
    assert sources.solar == ["sensor.solar", "sensor.solar_2"]
    assert sources.battery_in == ["sensor.battery_in"]
    assert sources.battery_out == ["sensor.battery_out"]
    assert sources.gas == ["sensor.gas"]
    assert sources.water == ["sensor.water", "sensor.water_2"]
    assert sources.power_entities == [
        "sensor.grid_power",
        "sensor.solar_power",
        "sensor.battery_power",
    ]

    # Newer Home Assistant: one grid source for each meter, and a battery
    # measured for each direction.
    manager.data = {
        "energy_sources": [
            {
                "type": "grid",
                "stat_energy_from": "sensor.tariff_1",
                "stat_energy_to": "sensor.returned_1",
                "stat_rate": "sensor.grid_power",
            },
            {
                "type": "grid",
                "stat_energy_from": "sensor.tariff_2",
                "stat_energy_to": "sensor.returned_2",
            },
            {"type": "grid", "stat_energy_from": None, "stat_energy_to": None},
            {
                "type": "battery",
                "stat_energy_to_home": "sensor.battery_home",
                "stat_energy_from_solar": "sensor.battery_solar",
            },
        ]
    }
    with patch(
        "homeassistant.components.energy.data.async_get_manager",
        AsyncMock(return_value=manager),
    ):
        sources = await energy.async_load_sources(hass)
    assert sources.grid_import == ["sensor.tariff_1", "sensor.tariff_2"]
    assert sources.grid_export == ["sensor.returned_1", "sensor.returned_2"]
    assert sources.grid_power == ["sensor.grid_power"]
    assert sources.battery_out == ["sensor.battery_home"]
    assert sources.battery_in == ["sensor.battery_solar"]

    manager.data = None
    with patch(
        "homeassistant.components.energy.data.async_get_manager",
        AsyncMock(return_value=manager),
    ):
        assert not (await energy.async_load_sources(hass)).configured


def test_settings_saved_as_one_sensor() -> None:
    """Settings from before roles took several sensors still work."""
    sources = energy.sources_from_settings(
        {"grid_import": "sensor.old", "gas": ["sensor.gas_1", "sensor.gas_2"]}
    )
    assert sources is not None
    assert sources.grid_import == ["sensor.old"]
    assert sources.gas == ["sensor.gas_1", "sensor.gas_2"]
    assert energy.sources_from_settings({}) is None


async def test_change_today_reads_statistics(hass: HomeAssistant) -> None:
    """Today's change is summed from the recorder's statistics."""
    assert await energy._async_change_today(hass, []) == 0.0

    calls = []

    def statistic(hass, start, end, statistic_id, types, units):
        calls.append((statistic_id, start, end, types, units))
        return {"change": 2.5} if statistic_id == "sensor.a" else {"change": None}

    class Recorder:
        async def async_add_executor_job(self, func, *args):
            return func(*args)

    with (
        patch(
            "homeassistant.components.recorder.get_instance", return_value=Recorder()
        ),
        patch(
            "homeassistant.components.recorder.statistics.statistic_during_period",
            statistic,
        ),
    ):
        total = await energy._async_change_today(hass, ["sensor.a", "sensor.b"])
    assert total == 2.5
    assert calls[0][1] == dt_util.start_of_local_day()
    assert calls[0][3:] == ({"change"}, {"energy": "kWh"})


async def test_gas_and_water_meters(hass: HomeAssistant) -> None:
    """Gas and water are totalled in a unit that suits what the meter records."""
    assert await energy._async_meter_today(hass, [], "m³") is None

    hass.states.async_set("sensor.gas_m3", "100", {"unit_of_measurement": "m³"})
    hass.states.async_set("sensor.gas_kwh", "100", {"unit_of_measurement": "kWh"})
    hass.states.async_set("sensor.water", "100", {"unit_of_measurement": "L"})
    hass.states.async_set("sensor.odd", "100", {"unit_of_measurement": "pulses"})
    changes = {
        "sensor.gas_m3": 3.456,
        "sensor.gas_kwh": 38.25,
        "sensor.water": 311.6,
        "sensor.imported": 7.0,
        "sensor.odd": 12.0,
    }
    calls = []

    def statistic(hass, start, end, statistic_id, types, units):
        calls.append((statistic_id, units))
        return {"change": changes[statistic_id]}

    class Recorder:
        async def async_add_executor_job(self, func, *args):
            return func(*args)

    def metadata(hass, statistic_ids):
        return {"sensor.imported": (1, {"unit_of_measurement": "L"})}

    with (
        patch(
            "homeassistant.components.recorder.get_instance", return_value=Recorder()
        ),
        patch(
            "homeassistant.components.recorder.statistics.statistic_during_period",
            statistic,
        ),
        patch("homeassistant.components.recorder.statistics.get_metadata", metadata),
    ):
        meter = energy._async_meter_today
        assert await meter(hass, ["sensor.gas_m3"], "m³") == {
            "value": 3.46,
            "unit": "m³",
        }
        assert await meter(hass, ["sensor.gas_kwh"], "m³") == {
            "value": 38.2,
            "unit": "kWh",
        }
        # A second meter in another kind of unit cannot be added to the first.
        assert await meter(hass, ["sensor.gas_m3", "sensor.gas_kwh"], "m³") == {
            "value": 3.46,
            "unit": "m³",
        }
        # A statistic that is not a sensor is looked up in the recorder.
        assert await meter(hass, ["sensor.water", "sensor.imported"], "L") == {
            "value": 319,
            "unit": "L",
        }
        assert await meter(hass, ["sensor.odd"], "L") == {
            "value": 12,
            "unit": "pulses",
        }
    assert calls[0] == ("sensor.gas_m3", {"energy": "kWh", "volume": "m³"})
