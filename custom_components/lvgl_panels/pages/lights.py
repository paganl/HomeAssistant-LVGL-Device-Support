"""The lights page: lights, covers and scenes by room, and commands."""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Any

from homeassistant.components.cover import (
    ATTR_CURRENT_POSITION,
    ATTR_CURRENT_TILT_POSITION,
    ATTR_POSITION,
    ATTR_TILT_POSITION,
    DOMAIN as COVER_DOMAIN,
    CoverEntityFeature,
)
from homeassistant.components.light import (
    ATTR_BRIGHTNESS,
    ATTR_BRIGHTNESS_PCT,
    ATTR_COLOR_TEMP_KELVIN,
    ATTR_HS_COLOR,
    ATTR_MAX_COLOR_TEMP_KELVIN,
    ATTR_MIN_COLOR_TEMP_KELVIN,
    ATTR_SUPPORTED_COLOR_MODES,
    DOMAIN as LIGHT_DOMAIN,
    ColorMode,
)
from homeassistant.components.scene import DOMAIN as SCENE_DOMAIN
from homeassistant.const import (
    ATTR_ENTITY_ID,
    ATTR_SUPPORTED_FEATURES,
    SERVICE_CLOSE_COVER,
    SERVICE_OPEN_COVER,
    SERVICE_SET_COVER_POSITION,
    SERVICE_SET_COVER_TILT_POSITION,
    SERVICE_STOP_COVER,
    SERVICE_TOGGLE,
    SERVICE_TURN_OFF,
    SERVICE_TURN_ON,
    STATE_ON,
    STATE_UNAVAILABLE,
    STATE_UNKNOWN,
)
from homeassistant.core import HomeAssistant
from homeassistant.helpers import (
    area_registry as ar,
    entity_registry as er,
    label_registry as lr,
)
from homeassistant.util import slugify

from ..const import (
    MAX_COVERS_PER_ROOM,
    MAX_LIGHT_ROOMS,
    MAX_LIGHTS_PER_ROOM,
    MAX_SCENES_PER_ROOM,
)
from .common import CommandError, entity_area, opaque_key

COLOR_MODES = {
    ColorMode.HS,
    ColorMode.RGB,
    ColorMode.RGBW,
    ColorMode.RGBWW,
    ColorMode.XY,
}

# A virtual room for lights and scenes that belong to no real room: those
# chosen as favourites in the panel's settings, and labelled ones with no area.
FAVOURITES_ID = "__favourites__"

ACTION_TOGGLE = "toggle"
ACTION_SET_BRIGHTNESS = "set_brightness"
ACTION_SET_COLOR_TEMP = "set_color_temp"
ACTION_SET_COLOR = "set_color"
ACTION_SCENE = "scene"
ACTION_ALL_OFF = "all_off"
# Covers: blinds, shutters, curtains and the like, shown with a room's lights.
ACTION_COVERS_OPEN = "covers_open"
ACTION_COVERS_CLOSE = "covers_close"
COVER_ACTIONS = {
    "cover_open": (SERVICE_OPEN_COVER, CoverEntityFeature.OPEN),
    "cover_close": (SERVICE_CLOSE_COVER, CoverEntityFeature.CLOSE),
    "cover_stop": (SERVICE_STOP_COVER, CoverEntityFeature.STOP),
    "cover_position": (SERVICE_SET_COVER_POSITION, CoverEntityFeature.SET_POSITION),
    "cover_tilt": (
        SERVICE_SET_COVER_TILT_POSITION,
        CoverEntityFeature.SET_TILT_POSITION,
    ),
}


@dataclass(slots=True)
class Room:
    """An area with the lights and covers one panel offers in it."""

    area_id: str
    name: str
    panel_id: str = ""
    lights: list[str] = field(default_factory=list)
    scenes: list[str] = field(default_factory=list)
    covers: list[str] = field(default_factory=list)

    @property
    def shown(self) -> bool:
        """Return whether the room has anything to show: a scene alone is not."""
        return bool(self.lights or self.covers)

    @property
    def uid(self) -> str:
        """Return what identifies this room's state: the area and the panel.

        Two panels can offer different lights in the same area, so a room's
        state belongs to one panel.
        """
        return f"{self.area_id}:{self.panel_id}"

    @property
    def key(self) -> str:
        """Return the opaque key the panel uses for this room."""
        return opaque_key(f"area:{self.uid}")

    @property
    def kind(self) -> str:
        """Return "favourites" for the virtual room, otherwise "room"."""
        return "favourites" if self.area_id == FAVOURITES_ID else "room"


def panel_labels(hass: HomeAssistant, panel_id: str) -> set[str]:
    """Return the IDs of the labels that name a panel.

    A label names a panel when its name is the panel's ID. Case, spaces and
    punctuation are ignored, so `sim-0001` matches a label named `SIM 0001`.
    """
    wanted = slugify(panel_id)
    return {
        label.label_id
        for label in lr.async_get(hass).labels.values()
        if slugify(label.name) == wanted
    }


def resolve(
    hass: HomeAssistant,
    panel_id: str,
    area_id: str | None,
    areas: list[str] | None = None,
    favourite_ids: list[str] | None = None,
) -> list[Room]:
    """Return the rooms a panel offers.

    Only lights, covers and scenes carrying a label named after the panel are
    offered, grouped by room: the panel's own room first, then the others by
    name. Rooms chosen in the panel's settings limit and order that list.
    Favourites chosen in the settings, and labelled lights that are in no
    room, form a favourites room.
    """
    area_reg = ar.async_get(hass)
    labels = panel_labels(hass, panel_id)
    rooms: dict[str, Room] = {}
    favourites = Room(FAVOURITES_ID, "", panel_id)
    for entry in er.async_get(hass).entities.values():
        if (
            entry.domain not in (LIGHT_DOMAIN, SCENE_DOMAIN, COVER_DOMAIN)
            or entry.disabled_by is not None
            or entry.entity_category is not None
        ):
            continue
        # A hidden light is still offered: a light group can hide its
        # members, and the label is the choice that counts here.
        targets: list[Room] = []
        if favourite_ids and entry.entity_id in favourite_ids:
            targets.append(favourites)
        if labels & entry.labels:
            entity_area_id = entity_area(hass, entry)
            area = area_reg.async_get_area(entity_area_id) if entity_area_id else None
            if area is not None:
                targets.append(
                    rooms.setdefault(area.id, Room(area.id, area.name, panel_id))
                )
            elif not targets:
                targets.append(favourites)
        for room in targets:
            {
                LIGHT_DOMAIN: room.lights,
                SCENE_DOMAIN: room.scenes,
                COVER_DOMAIN: room.covers,
            }[entry.domain].append(entry.entity_id)
    if areas:
        ordered = [rooms[a] for a in areas if a in rooms and rooms[a].shown]
    else:
        ordered = sorted(
            (room for room in rooms.values() if room.shown),
            key=lambda room: (room.area_id != area_id, room.name.casefold()),
        )
    if favourites.shown:
        own = 1 if ordered and ordered[0].area_id == area_id else 0
        ordered.insert(own, favourites)
    del ordered[MAX_LIGHT_ROOMS:]
    for room in ordered:
        room.lights = sorted(room.lights)[:MAX_LIGHTS_PER_ROOM]
        room.scenes = sorted(room.scenes)[:MAX_SCENES_PER_ROOM]
        room.covers = sorted(room.covers)[:MAX_COVERS_PER_ROOM]
    return ordered


def build_panel(rooms: list[Room]) -> dict[str, Any]:
    """Build a panel's lights view model: which rooms it offers, in order."""
    return {
        "rooms": [
            {"key": room.key, "name": room.name, "kind": room.kind} for room in rooms
        ]
    }


def _build_light(hass: HomeAssistant, entity_id: str) -> dict[str, Any]:
    state = hass.states.get(entity_id)
    if state is None or state.state in (STATE_UNAVAILABLE, STATE_UNKNOWN):
        return {
            "key": opaque_key(entity_id),
            "name": state.name if state else entity_id,
            "available": False,
        }
    attrs = state.attributes
    modes = set(attrs.get(ATTR_SUPPORTED_COLOR_MODES) or [])
    supports = []
    if modes - {ColorMode.ONOFF, ColorMode.UNKNOWN}:
        supports.append("brightness")
    if ColorMode.COLOR_TEMP in modes:
        supports.append("color_temp")
    if modes & COLOR_MODES:
        supports.append("color")
    brightness = attrs.get(ATTR_BRIGHTNESS)
    hs = attrs.get(ATTR_HS_COLOR)
    return {
        "key": opaque_key(entity_id),
        "name": state.name,
        "available": True,
        "on": state.state == STATE_ON,
        "brightness": max(1, round(brightness * 100 / 255)) if brightness else None,
        "supports": supports,
        "color_temp": attrs.get(ATTR_COLOR_TEMP_KELVIN),
        "min_temp": attrs.get(ATTR_MIN_COLOR_TEMP_KELVIN),
        "max_temp": attrs.get(ATTR_MAX_COLOR_TEMP_KELVIN),
        "hs": [round(hs[0]), round(hs[1])] if hs else None,
    }


def _build_cover(hass: HomeAssistant, entity_id: str) -> dict[str, Any]:
    state = hass.states.get(entity_id)
    if state is None or state.state in (STATE_UNAVAILABLE, STATE_UNKNOWN):
        return {
            "key": opaque_key(entity_id),
            "name": state.name if state else entity_id,
            "available": False,
        }
    attrs = state.attributes
    features = attrs.get(ATTR_SUPPORTED_FEATURES) or 0
    supports = [
        name
        for name, feature in (
            ("position", CoverEntityFeature.SET_POSITION),
            ("stop", CoverEntityFeature.STOP),
            ("tilt", CoverEntityFeature.SET_TILT_POSITION),
        )
        if features & feature
    ]
    return {
        "key": opaque_key(entity_id),
        "name": state.name,
        "available": True,
        # open, closed, opening or closing
        "state": state.state,
        # 0 is closed and 100 is open, as in Home Assistant
        "position": attrs.get(ATTR_CURRENT_POSITION),
        "tilt": attrs.get(ATTR_CURRENT_TILT_POSITION),
        "supports": supports,
    }


def build_room(hass: HomeAssistant, room: Room) -> dict[str, Any]:
    """Build the shared state of one room."""
    scenes = []
    for entity_id in room.scenes:
        state = hass.states.get(entity_id)
        scenes.append(
            {"key": opaque_key(entity_id), "name": state.name if state else entity_id}
        )
    return {
        "lights": [_build_light(hass, entity_id) for entity_id in room.lights],
        "scenes": scenes,
        "covers": [_build_cover(hass, entity_id) for entity_id in room.covers],
    }


def _number(value: Any, low: float, high: float) -> float:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise CommandError("invalid_value")
    if not low <= value <= high:
        raise CommandError("out_of_range")
    return value


async def async_handle_command(
    hass: HomeAssistant, rooms: list[Room], command: dict[str, Any]
) -> None:
    """Validate a lights intent against the panel's rooms and carry it out."""
    key = command.get("key")
    action = command.get("action")
    value = command.get("value")

    if action == ACTION_ALL_OFF:
        room = next((room for room in rooms if room.key == key), None)
        if room is None:
            raise CommandError("unknown_key")
        await hass.services.async_call(
            LIGHT_DOMAIN, SERVICE_TURN_OFF, {ATTR_ENTITY_ID: room.lights}, blocking=True
        )
        return
    if action in (ACTION_COVERS_OPEN, ACTION_COVERS_CLOSE):
        room = next((room for room in rooms if room.key == key), None)
        if room is None or not room.covers:
            raise CommandError("unknown_key")
        await hass.services.async_call(
            COVER_DOMAIN,
            SERVICE_OPEN_COVER if action == ACTION_COVERS_OPEN else SERVICE_CLOSE_COVER,
            {ATTR_ENTITY_ID: room.covers},
            blocking=True,
        )
        return
    if action in COVER_ACTIONS:
        cover = next(
            (eid for room in rooms for eid in room.covers if opaque_key(eid) == key),
            None,
        )
        if cover is None:
            raise CommandError("unknown_key")
        state = hass.states.get(cover)
        if state is None or state.state in (STATE_UNAVAILABLE, STATE_UNKNOWN):
            raise CommandError("unavailable")
        service, feature = COVER_ACTIONS[action]
        if not (state.attributes.get(ATTR_SUPPORTED_FEATURES) or 0) & feature:
            raise CommandError("not_supported")
        data: dict[str, Any] = {ATTR_ENTITY_ID: cover}
        if action == "cover_position":
            data[ATTR_POSITION] = round(_number(value, 0, 100))
        elif action == "cover_tilt":
            data[ATTR_TILT_POSITION] = round(_number(value, 0, 100))
        await hass.services.async_call(COVER_DOMAIN, service, data, blocking=True)
        return
    if action == ACTION_SCENE:
        scene = next(
            (eid for room in rooms for eid in room.scenes if opaque_key(eid) == key),
            None,
        )
        if scene is None:
            raise CommandError("unknown_key")
        await hass.services.async_call(
            SCENE_DOMAIN, SERVICE_TURN_ON, {ATTR_ENTITY_ID: scene}, blocking=True
        )
        return

    entity_id = next(
        (eid for room in rooms for eid in room.lights if opaque_key(eid) == key), None
    )
    if entity_id is None:
        raise CommandError("unknown_key")
    state = hass.states.get(entity_id)
    if state is None or state.state in (STATE_UNAVAILABLE, STATE_UNKNOWN):
        raise CommandError("unavailable")
    attrs = state.attributes
    data = {ATTR_ENTITY_ID: entity_id}
    service = SERVICE_TURN_ON

    if action == ACTION_TOGGLE:
        service = SERVICE_TOGGLE
    elif action == ACTION_SET_BRIGHTNESS:
        level = _number(value, 0, 100)
        if level == 0:
            service = SERVICE_TURN_OFF
        else:
            data[ATTR_BRIGHTNESS_PCT] = level
    elif action == ACTION_SET_COLOR_TEMP:
        data[ATTR_COLOR_TEMP_KELVIN] = round(
            _number(
                value,
                attrs.get(ATTR_MIN_COLOR_TEMP_KELVIN) or 1000,
                attrs.get(ATTR_MAX_COLOR_TEMP_KELVIN) or 10000,
            )
        )
    elif action == ACTION_SET_COLOR:
        if not isinstance(value, list) or len(value) != 2:
            raise CommandError("invalid_value")
        data[ATTR_HS_COLOR] = [_number(value[0], 0, 360), _number(value[1], 0, 100)]
    else:
        raise CommandError("unknown_action")

    await hass.services.async_call(LIGHT_DOMAIN, service, data, blocking=True)
