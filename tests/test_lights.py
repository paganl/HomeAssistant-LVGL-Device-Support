"""Tests for the lights page: rooms, shared room state and commands."""

from __future__ import annotations

from datetime import timedelta
import json

from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    async_fire_mqtt_message,
    async_fire_time_changed,
    async_mock_service,
)

from custom_components.lvgl_panels.const import DOMAIN
from custom_components.lvgl_panels.pages.common import opaque_key
from homeassistant.const import EntityCategory
from homeassistant.core import HomeAssistant
from homeassistant.helpers import (
    area_registry as ar,
    device_registry as dr,
    entity_registry as er,
    label_registry as lr,
)
from homeassistant.util import dt as dt_util

HELLO = {
    "contract": 1,
    "hw": "simulator",
    "fw": "0.0.1",
    "screen": [800, 480],
    "pages": ["lights"],
    "languages": ["en"],
}
LIGHTS_TOPIC = "lvgl/panel/sim-0001/state/lights"
CEILING = "light.lounge_ceiling"
LAMP = "light.lounge_lamp"
KITCHEN = "light.kitchen"
SCENE = "scene.lounge_movie"
COLOUR_LAMP = {
    "friendly_name": "Lamp",
    "brightness": 128,
    "supported_color_modes": ["color_temp", "hs"],
    "color_temp_kelvin": 3000,
    "min_color_temp_kelvin": 2000,
    "max_color_temp_kelvin": 6500,
    "hs_color": (30.4, 80.2),
}


def _room_key(area_id: str) -> str:
    return opaque_key(f"area:{area_id}:sim-0001")


def _room_topic(area_id: str) -> str:
    return f"lvgl/shared/lights/{_room_key(area_id)}/state"


async def _tick(hass: HomeAssistant) -> None:
    async_fire_time_changed(hass, dt_util.utcnow() + timedelta(seconds=1))
    await hass.async_block_till_done()


def _published(mqtt_mock, topic: str) -> list:
    return [
        json.loads(call.args[1]) if call.args[1] else None
        for call in mqtt_mock.async_publish.call_args_list
        if call.args[0] == topic
    ]


async def _setup_panel(hass: HomeAssistant, entry: MockConfigEntry) -> tuple[str, str]:
    """Set up a panel in the lounge; return the lounge and kitchen area IDs."""
    areas = ar.async_get(hass)
    lounge, kitchen = areas.async_create("Lounge"), areas.async_create("Kitchen")
    entity_reg = er.async_get(hass)
    label = lr.async_get(hass).async_create("Sim 0001").label_id
    for domain, name, area, labels in (
        ("light", "lounge_ceiling", lounge, {label}),
        ("light", "lounge_lamp", lounge, {label}),
        ("light", "kitchen", kitchen, {label}),
        ("scene", "lounge_movie", lounge, {label}),
        ("light", "lounge_unlabelled", lounge, set()),
        ("scene", "kitchen_unlabelled", kitchen, set()),
        ("light", "no_area", None, set()),
    ):
        created = entity_reg.async_get_or_create(
            domain, "test", name, suggested_object_id=name
        )
        entity_reg.async_update_entity(
            created.entity_id, area_id=area.id if area else None, labels=labels
        )
    # A light group can hide its members; a labelled one is offered all the same.
    entity_reg.async_update_entity(KITCHEN, hidden_by=er.RegistryEntryHider.INTEGRATION)
    hidden = entity_reg.async_get_or_create(
        "light",
        "test",
        "indicator",
        suggested_object_id="indicator",
        entity_category=EntityCategory.CONFIG,
    )
    entity_reg.async_update_entity(hidden.entity_id, area_id=lounge.id)

    hass.states.async_set(
        CEILING, "off", {"friendly_name": "Ceiling", "supported_color_modes": ["onoff"]}
    )
    hass.states.async_set(LAMP, "on", COLOUR_LAMP)
    hass.states.async_set(
        KITCHEN,
        "on",
        {
            "friendly_name": "Kitchen",
            "brightness": 255,
            "supported_color_modes": ["brightness"],
        },
    )
    hass.states.async_set(SCENE, "unknown", {"friendly_name": "Movie"})

    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    async_fire_mqtt_message(hass, "lvgl/panel/sim-0001/hello", json.dumps(HELLO))
    await hass.async_block_till_done()
    device_reg = dr.async_get(hass)
    device = device_reg.async_get_device(identifiers={(DOMAIN, "sim-0001")})
    device_reg.async_update_device(device.id, area_id=lounge.id)
    await hass.async_block_till_done()
    await _tick(hass)
    return lounge.id, kitchen.id


async def test_rooms_for_panel(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """The panel is offered the lights carrying its label, its own room first."""
    lounge, kitchen = await _setup_panel(hass, config_entry)

    assert _published(mqtt_mock, LIGHTS_TOPIC)[-1] == {
        "rooms": [
            {"key": _room_key(lounge), "name": "Lounge", "kind": "room"},
            {"key": _room_key(kitchen), "name": "Kitchen", "kind": "room"},
        ]
    }
    room = _published(mqtt_mock, _room_topic(lounge))[-1]
    assert room["scenes"] == [{"key": opaque_key(SCENE), "name": "Movie"}]
    assert room["lights"] == [
        {
            "key": opaque_key(CEILING),
            "name": "Ceiling",
            "available": True,
            "on": False,
            "brightness": None,
            "supports": [],
            "color_temp": None,
            "min_temp": None,
            "max_temp": None,
            "hs": None,
        },
        {
            "key": opaque_key(LAMP),
            "name": "Lamp",
            "available": True,
            "on": True,
            "brightness": 50,
            "supports": ["brightness", "color_temp", "color"],
            "color_temp": 3000,
            "min_temp": 2000,
            "max_temp": 6500,
            "hs": [30, 80],
        },
    ]
    kitchen_room = _published(mqtt_mock, _room_topic(kitchen))[-1]
    assert kitchen_room["lights"][0]["supports"] == ["brightness"]
    assert kitchen_room["lights"][0]["brightness"] == 100
    payloads = [call.args[1] for call in mqtt_mock.async_publish.call_args_list]
    assert not any("light." in payload for payload in payloads)


async def test_only_labelled_lights_are_offered(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Removing the panel's label removes a light; a room with none goes too."""
    lounge, kitchen = await _setup_panel(hass, config_entry)
    entity_reg = er.async_get(hass)
    entity_reg.async_update_entity(KITCHEN, labels=set())
    entity_reg.async_update_entity(CEILING, labels={"some_other_label"})
    await hass.async_block_till_done()
    await _tick(hass)

    rooms = _published(mqtt_mock, LIGHTS_TOPIC)[-1]["rooms"]
    assert [room["name"] for room in rooms] == ["Lounge"]
    room = _published(mqtt_mock, _room_topic(lounge))[-1]
    assert [light["name"] for light in room["lights"]] == ["Lamp"]
    assert _published(mqtt_mock, _room_topic(kitchen))[-1] is None


async def test_labelled_light_without_a_room(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A labelled light in no room is offered in the favourites room."""
    await _setup_panel(hass, config_entry)
    label = next(iter(lr.async_get(hass).labels))
    hass.states.async_set("light.no_area", "on", {"friendly_name": "Stairs"})
    er.async_get(hass).async_update_entity("light.no_area", labels={label})
    await hass.async_block_till_done()
    await _tick(hass)

    rooms = _published(mqtt_mock, LIGHTS_TOPIC)[-1]["rooms"]
    assert [room["kind"] for room in rooms] == ["room", "favourites", "room"]
    favourites = _published(mqtt_mock, _room_topic("__favourites__"))[-1]
    assert [light["name"] for light in favourites["lights"]] == ["Stairs"]


async def test_label_created_later(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Without a label named after the panel there are no lights."""
    await _setup_panel(hass, config_entry)
    labels = lr.async_get(hass)
    labels.async_update(next(iter(labels.labels)), name="Something else")
    await hass.async_block_till_done()
    await _tick(hass)
    assert _published(mqtt_mock, LIGHTS_TOPIC)[-1] == {"rooms": []}

    labels.async_update(next(iter(labels.labels)), name="sim-0001")
    await hass.async_block_till_done()
    await _tick(hass)
    assert len(_published(mqtt_mock, LIGHTS_TOPIC)[-1]["rooms"]) == 2


async def test_changes_are_shared_and_deduplicated(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A light change republishes only its room, once."""
    lounge, kitchen = await _setup_panel(hass, config_entry)
    mqtt_mock.async_publish.reset_mock()

    hass.states.async_set(LAMP, "off", COLOUR_LAMP)
    hass.states.async_set(LAMP, "off", COLOUR_LAMP | {"effect": "none"})
    await hass.async_block_till_done()
    await _tick(hass)
    published = _published(mqtt_mock, _room_topic(lounge))
    assert len(published) == 1
    assert published[0]["lights"][1]["on"] is False
    assert not _published(mqtt_mock, _room_topic(kitchen))

    hass.states.async_set(KITCHEN, "unavailable")
    await hass.async_block_till_done()
    await _tick(hass)
    assert _published(mqtt_mock, _room_topic(kitchen))[-1]["lights"] == [
        {"key": opaque_key(KITCHEN), "name": "kitchen", "available": False}
    ]


async def test_dropped_room_is_cleared(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A room that loses its last light loses its retained state."""
    lounge, kitchen = await _setup_panel(hass, config_entry)
    mqtt_mock.async_publish.reset_mock()
    er.async_get(hass).async_remove(KITCHEN)
    await hass.async_block_till_done()
    await _tick(hass)
    assert _published(mqtt_mock, _room_topic(kitchen)) == [None]
    assert len(_published(mqtt_mock, LIGHTS_TOPIC)[-1]["rooms"]) == 1


async def _command(hass: HomeAssistant, mqtt_mock, **command) -> dict:
    mqtt_mock.async_publish.reset_mock()
    async_fire_mqtt_message(
        hass,
        "lvgl/panel/sim-0001/cmd",
        json.dumps({"id": "c1", "page": "lights", "key": opaque_key(LAMP)} | command),
    )
    await hass.async_block_till_done()
    acks = _published(mqtt_mock, "lvgl/panel/sim-0001/ack")
    assert len(acks) == 1
    return acks[0]


async def test_commands_call_services(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Valid intents become service calls."""
    lounge, _ = await _setup_panel(hass, config_entry)
    toggle = async_mock_service(hass, "light", "toggle")
    turn_on = async_mock_service(hass, "light", "turn_on")
    turn_off = async_mock_service(hass, "light", "turn_off")
    scene_on = async_mock_service(hass, "scene", "turn_on")

    assert await _command(hass, mqtt_mock, action="toggle") == {"id": "c1", "ok": True}
    assert toggle[0].data == {"entity_id": LAMP}

    assert (await _command(hass, mqtt_mock, action="set_brightness", value=40))["ok"]
    assert turn_on[0].data == {"entity_id": LAMP, "brightness_pct": 40}

    assert (await _command(hass, mqtt_mock, action="set_brightness", value=0))["ok"]
    assert turn_off[0].data == {"entity_id": LAMP}

    assert (await _command(hass, mqtt_mock, action="set_color_temp", value=4000))["ok"]
    assert turn_on[1].data == {"entity_id": LAMP, "color_temp_kelvin": 4000}

    assert (await _command(hass, mqtt_mock, action="set_color", value=[200, 90]))["ok"]
    assert turn_on[2].data == {"entity_id": LAMP, "hs_color": [200, 90]}

    ack = await _command(hass, mqtt_mock, action="scene", key=opaque_key(SCENE))
    assert ack["ok"]
    assert scene_on[0].data == {"entity_id": SCENE}

    ack = await _command(hass, mqtt_mock, action="all_off", key=_room_key(lounge))
    assert ack["ok"]
    assert turn_off[1].data == {"entity_id": [CEILING, LAMP]}


async def test_commands_are_validated(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Intents for unknown lights or with bad values are refused."""
    await _setup_panel(hass, config_entry)
    calls = async_mock_service(hass, "light", "turn_on")

    cases = [
        ({"action": "toggle", "key": opaque_key("light.no_area")}, "unknown_key"),
        ({"action": "scene", "key": opaque_key(LAMP)}, "unknown_key"),
        ({"action": "all_off", "key": "nope"}, "unknown_key"),
        ({"action": "set_brightness", "value": 101}, "out_of_range"),
        ({"action": "set_brightness", "value": "bright"}, "invalid_value"),
        ({"action": "set_brightness", "value": True}, "invalid_value"),
        ({"action": "set_color_temp", "value": 9000}, "out_of_range"),
        ({"action": "set_color", "value": [400, 50]}, "out_of_range"),
        ({"action": "set_color", "value": 5}, "invalid_value"),
        ({"action": "explode"}, "unknown_action"),
    ]
    for command, error in cases:
        ack = await _command(hass, mqtt_mock, **command)
        assert ack == {"id": "c1", "ok": False, "error": error}
    assert not calls

    hass.states.async_set(LAMP, "unavailable")
    assert (await _command(hass, mqtt_mock, action="toggle"))["error"] == "unavailable"


async def test_remove_clears_lights_state(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Forgetting the only panel clears its lights topics and room states."""
    lounge, _ = await _setup_panel(hass, config_entry)
    mqtt_mock.async_publish.reset_mock()
    await config_entry.runtime_data.async_forget_panel("sim-0001")
    await _tick(hass)
    assert _published(mqtt_mock, LIGHTS_TOPIC) == [None]
    assert _published(mqtt_mock, _room_topic(lounge)) == [None]
