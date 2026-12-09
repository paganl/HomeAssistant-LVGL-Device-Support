"""The energy page: today's totals and live power from the Energy dashboard.

Everything is read from Home Assistant's own Energy configuration, so the
page shows the same sources as the Energy dashboard with nothing to set up.
"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Any

from homeassistant.const import (
    ATTR_UNIT_OF_MEASUREMENT,
    STATE_UNAVAILABLE,
    STATE_UNKNOWN,
    UnitOfEnergy,
    UnitOfPower,
    UnitOfVolume,
)
from homeassistant.core import HomeAssistant
from homeassistant.util import dt as dt_util
from homeassistant.util.unit_conversion import (
    EnergyConverter,
    PowerConverter,
    VolumeConverter,
)
from homeassistant.util.unit_system import METRIC_SYSTEM

# How many decimals a metered total is shown with, by unit.
METER_DECIMALS = {
    UnitOfEnergy.KILO_WATT_HOUR: 1,
    UnitOfVolume.CUBIC_METERS: 2,
}


@dataclass(slots=True)
class EnergySources:
    """The statistics and sensors behind each node of the energy flow."""

    grid_import: list[str] = field(default_factory=list)
    grid_export: list[str] = field(default_factory=list)
    solar: list[str] = field(default_factory=list)
    battery_in: list[str] = field(default_factory=list)
    battery_out: list[str] = field(default_factory=list)
    # Meters that stand apart from the electricity flow.
    gas: list[str] = field(default_factory=list)
    water: list[str] = field(default_factory=list)
    # Live power sensors. Grid: positive when importing. Battery: positive
    # when discharging.
    grid_power: list[str] = field(default_factory=list)
    # Power returned to the grid, where a meter reports it apart, as a
    # positive number: it is taken off the grid's power.
    grid_power_export: list[str] = field(default_factory=list)
    solar_power: list[str] = field(default_factory=list)
    battery_power: list[str] = field(default_factory=list)

    @property
    def configured(self) -> bool:
        """Return whether the Energy dashboard has anything to show."""
        return bool(
            self.grid_import or self.solar or self.battery_out or self.gas or self.water
        )

    @property
    def power_entities(self) -> list[str]:
        """Return every live power sensor."""
        return [
            *self.grid_power,
            *self.grid_power_export,
            *self.solar_power,
            *self.battery_power,
        ]


def sources_from_settings(config: dict[str, Any]) -> EnergySources | None:
    """Return sources chosen in the settings, or None to use the dashboard.

    Each role holds a list of sensors, which are added up: a meter with two
    tariffs has two sensors for import and two for export. Settings saved
    before roles took several sensors hold one entity ID.
    """
    if not any(config.values()):
        return None

    def one(role: str) -> list[str]:
        value = config.get(role)
        if isinstance(value, str):
            return [value]
        return [item for item in value or [] if isinstance(item, str)]

    return EnergySources(
        grid_import=one("grid_import"),
        grid_export=one("grid_export"),
        solar=one("solar"),
        battery_in=one("battery_in"),
        battery_out=one("battery_out"),
        gas=one("gas"),
        water=one("water"),
        grid_power=one("grid_power"),
        grid_power_export=one("grid_power_export"),
        solar_power=one("solar_power"),
        battery_power=one("battery_power"),
    )


async def async_load_sources(hass: HomeAssistant) -> EnergySources:
    """Read the Energy dashboard configuration."""
    sources = EnergySources()
    if "energy" not in hass.config.components:
        return sources
    from homeassistant.components.energy.data import (  # noqa: PLC0415
        async_get_manager,
    )

    manager = await async_get_manager(hass)
    for source in (manager.data or {}).get("energy_sources", []):
        kind = source.get("type")
        if kind == "grid":
            # Home Assistant now keeps one grid source for each meter (a
            # tariff, say), with its import, export and power on the source
            # itself. Older versions kept one source holding lists.
            if source.get("stat_energy_from"):
                sources.grid_import.append(source["stat_energy_from"])
            if source.get("stat_energy_to"):
                sources.grid_export.append(source["stat_energy_to"])
            if source.get("stat_rate"):
                sources.grid_power.append(source["stat_rate"])
            sources.grid_import += [
                f["stat_energy_from"]
                for f in source.get("flow_from", [])
                if f.get("stat_energy_from")
            ]
            sources.grid_export += [
                f["stat_energy_to"]
                for f in source.get("flow_to", [])
                if f.get("stat_energy_to")
            ]
            sources.grid_power += [
                p["stat_rate"] for p in source.get("power", []) if p.get("stat_rate")
            ]
        elif kind == "solar":
            if source.get("stat_energy_from"):
                sources.solar.append(source["stat_energy_from"])
            if source.get("stat_rate"):
                sources.solar_power.append(source["stat_rate"])
        elif kind == "battery":
            # A battery is measured in total, or for each direction.
            sources.battery_out += [
                source[key]
                for key in (
                    "stat_energy_from",
                    "stat_energy_to_home",
                    "stat_energy_to_grid",
                )
                if source.get(key)
            ]
            sources.battery_in += [
                source[key]
                for key in (
                    "stat_energy_to",
                    "stat_energy_from_grid",
                    "stat_energy_from_solar",
                )
                if source.get(key)
            ]
            if source.get("stat_rate"):
                sources.battery_power.append(source["stat_rate"])
        elif kind in ("gas", "water") and source.get("stat_energy_from"):
            getattr(sources, kind).append(source["stat_energy_from"])
    return sources


async def _async_unit_of(hass: HomeAssistant, statistic_id: str) -> str | None:
    """Return the unit a statistic is recorded in.

    A statistic is usually a sensor, whose state says. One that is not (an
    imported statistic) is looked up in the recorder.
    """
    if (state := hass.states.get(statistic_id)) is not None:
        return state.attributes.get(ATTR_UNIT_OF_MEASUREMENT)
    from homeassistant.components.recorder import get_instance  # noqa: PLC0415
    from homeassistant.components.recorder.statistics import (  # noqa: PLC0415
        get_metadata,
    )

    found = await get_instance(hass).async_add_executor_job(
        lambda: get_metadata(hass, statistic_ids={statistic_id})
    )
    return found[statistic_id][1].get("unit_of_measurement") if found else None


async def _async_meter_today(
    hass: HomeAssistant, statistic_ids: list[str], volume_unit: str
) -> dict[str, Any] | None:
    """Return how much a gas or water meter rose since midnight, with its unit.

    Gas is metered either as energy or as volume. Energy is given in kWh and
    volume in the given unit; any other unit is given as recorded. Meters in
    a different kind of unit from the first cannot be added to it and are
    left out.
    """
    if not statistic_ids:
        return None
    from homeassistant.components.recorder import get_instance  # noqa: PLC0415
    from homeassistant.components.recorder.statistics import (  # noqa: PLC0415
        statistic_during_period,
    )

    def shown_unit(unit: str | None) -> str:
        if unit in EnergyConverter.VALID_UNITS:
            return UnitOfEnergy.KILO_WATT_HOUR
        if unit in VolumeConverter.VALID_UNITS:
            return volume_unit
        return unit or ""

    start = dt_util.start_of_local_day()
    total, unit = 0.0, None
    for statistic_id in statistic_ids:
        this_unit = shown_unit(await _async_unit_of(hass, statistic_id))
        if unit is None:
            unit = this_unit
        elif this_unit != unit:
            continue
        result = await get_instance(hass).async_add_executor_job(
            statistic_during_period,
            hass,
            start,
            None,
            statistic_id,
            {"change"},
            {"energy": UnitOfEnergy.KILO_WATT_HOUR, "volume": volume_unit},
        )
        total += result.get("change") or 0.0
    return {
        "value": round(max(total, 0.0), METER_DECIMALS.get(unit or "", 0)),
        "unit": unit or "",
    }


async def _async_change_today(hass: HomeAssistant, statistic_ids: list[str]) -> float:
    """Return how much the given energy statistics rose since midnight, in kWh."""
    if not statistic_ids:
        return 0.0
    from homeassistant.components.recorder import get_instance  # noqa: PLC0415
    from homeassistant.components.recorder.statistics import (  # noqa: PLC0415
        statistic_during_period,
    )

    start = dt_util.start_of_local_day()
    total = 0.0
    for statistic_id in statistic_ids:
        result = await get_instance(hass).async_add_executor_job(
            statistic_during_period,
            hass,
            start,
            None,
            statistic_id,
            {"change"},
            {"energy": "kWh"},
        )
        total += result.get("change") or 0.0
    return total


async def async_build_today(
    hass: HomeAssistant, sources: EnergySources
) -> dict[str, Any]:
    """Build today's energy totals, the figures the Energy dashboard shows."""
    if not sources.configured:
        return {"available": False}
    grid_import = await _async_change_today(hass, sources.grid_import)
    grid_export = await _async_change_today(hass, sources.grid_export)
    solar = await _async_change_today(hass, sources.solar)
    battery_in = await _async_change_today(hass, sources.battery_in)
    battery_out = await _async_change_today(hass, sources.battery_out)
    consumption = grid_import + solar + battery_out - grid_export - battery_in
    metric = hass.config.units is METRIC_SYSTEM
    return {
        "available": True,
        "has_grid": bool(sources.grid_import),
        "gas": await _async_meter_today(
            hass,
            sources.gas,
            UnitOfVolume.CUBIC_METERS if metric else UnitOfVolume.CUBIC_FEET,
        ),
        "water": await _async_meter_today(
            hass, sources.water, UnitOfVolume.LITERS if metric else UnitOfVolume.GALLONS
        ),
        "has_solar": bool(sources.solar),
        "has_battery": bool(sources.battery_out),
        "has_export": bool(sources.grid_export),
        "import_kwh": round(grid_import, 1),
        "export_kwh": round(grid_export, 1),
        "solar_kwh": round(solar, 1),
        "battery_in_kwh": round(battery_in, 1),
        "battery_out_kwh": round(battery_out, 1),
        "consumption_kwh": round(max(consumption, 0.0), 1),
    }


def _watts(hass: HomeAssistant, entity_ids: list[str]) -> float | None:
    """Return the summed power of the sensors in watts, or None if none report."""
    total, found = 0.0, False
    for entity_id in entity_ids:
        state = hass.states.get(entity_id)
        if state is None or state.state in (STATE_UNAVAILABLE, STATE_UNKNOWN):
            continue
        try:
            value = float(state.state)
        except ValueError:
            continue
        unit = state.attributes.get(ATTR_UNIT_OF_MEASUREMENT) or UnitOfPower.WATT
        if unit in PowerConverter.VALID_UNITS:
            value = PowerConverter.convert(value, unit, UnitOfPower.WATT)
        total += value
        found = True
    return total if found else None


def build_live(hass: HomeAssistant, sources: EnergySources) -> dict[str, Any]:
    """Build live power in watts, where the Energy dashboard has power sensors."""
    grid = _watts(hass, sources.grid_power)
    returned = _watts(hass, sources.grid_power_export)
    if returned is not None:
        grid = (grid or 0.0) - returned
    solar = _watts(hass, sources.solar_power)
    battery = _watts(hass, sources.battery_power)
    if grid is None and solar is None and battery is None:
        return {"available": False}
    home = (grid or 0.0) + (solar or 0.0) + (battery or 0.0)
    return {
        "available": True,
        "grid_w": round(grid) if grid is not None else None,
        "solar_w": round(solar) if solar is not None else None,
        "battery_w": round(battery) if battery is not None else None,
        "home_w": round(max(home, 0.0)),
    }
