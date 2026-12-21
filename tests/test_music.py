"""Tests for the music page: players, library and commands."""

from __future__ import annotations

from datetime import timedelta
import json
from types import SimpleNamespace

from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    MockModule,
    async_fire_mqtt_message,
    async_fire_time_changed,
    async_mock_service,
    mock_integration,
)

from custom_components.lvgl_panels.const import DOMAIN
from custom_components.lvgl_panels.pages.common import opaque_key
from homeassistant.config_entries import ConfigEntryState
from homeassistant.core import HomeAssistant, ServiceCall, SupportsResponse
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers import (
    area_registry as ar,
    device_registry as dr,
    entity_registry as er,
)
from homeassistant.util import dt as dt_util

HELLO = {
    "contract": 1,
    "hw": "simulator",
    "fw": "0.0.1",
    "screen": [800, 480],
    "pages": ["music"],
    "languages": ["en"],
}
MUSIC_TOPIC = "lvgl/panel/sim-0001/state/music"
LIBRARY_TOPIC = "lvgl/shared/media/library"
KITCHEN = "media_player.kitchen"
LOUNGE = "media_player.lounge"
UPDATED_AT = dt_util.utc_from_timestamp(1_800_000_000)
PLAYING = {
    "friendly_name": "Lounge",
    "media_title": "Blue in Green",
    "media_artist": "Miles Davis",
    "media_album_name": "Kind of Blue",
    "media_duration": 337,
    "media_position": 12,
    "media_position_updated_at": UPDATED_AT,
    "volume_level": 0.4,
    "is_volume_muted": False,
}
LIBRARY = {
    ("playlist", False): [
        {"name": "Dinner", "uri": "library://playlist/1"},
        {"name": "Focus", "uri": "library://playlist/2"},
    ],
    ("playlist", True): [{"name": "Dinner", "uri": "library://playlist/1"}],
    ("radio", False): [{"name": "Radio 1", "uri": "library://radio/7"}],
    ("radio", True): [{"name": "Radio 1", "uri": "library://radio/7"}],
    ("album", True): [{"name": "Kind of Blue", "uri": "library://album/3"}, {"bad": 1}],
    ("audiobook", False): [
        {"name": "Dune", "uri": "audible://audiobook/B1"},
        {"name": "Emma", "uri": "audible://audiobook/B2"},
    ],
    ("audiobook", True): [{"name": "Dune", "uri": "audible://audiobook/B1"}],
}


def _key(entity_id: str) -> str:
    """Return a Music Assistant player's key, made from its fixed ID."""
    return opaque_key(f"music_assistant:{entity_id.split('.')[1]}")


def _player_topic(entity_id: str) -> str:
    return f"lvgl/shared/media/{_key(entity_id)}/state"


async def _tick(hass: HomeAssistant, seconds: int = 1) -> None:
    async_fire_time_changed(hass, dt_util.utcnow() + timedelta(seconds=seconds))
    await hass.async_block_till_done()


def _published(mqtt_mock, topic: str) -> list:
    return [
        json.loads(call.args[1]) if call.args[1] else None
        for call in mqtt_mock.async_publish.call_args_list
        if call.args[0] == topic
    ]


def _add_music_assistant_entry(hass: HomeAssistant) -> None:
    """Add a loaded Music Assistant entry backed by a stand-in integration."""

    async def unload(hass: HomeAssistant, entry: MockConfigEntry) -> bool:
        return True

    mock_integration(hass, MockModule("music_assistant", async_unload_entry=unload))
    MockConfigEntry(
        domain="music_assistant", entry_id="ma1", state=ConfigEntryState.LOADED
    ).add_to_hass(hass)


def _add_music_assistant(hass: HomeAssistant) -> list[ServiceCall]:
    """Add Music Assistant with a library action."""
    _add_music_assistant_entry(hass)
    calls: list[ServiceCall] = []

    async def get_library(call: ServiceCall) -> dict:
        calls.append(call)
        key = (call.data["media_type"], call.data.get("favorite", False))
        return {"items": LIBRARY.get(key, [])}

    hass.services.async_register(
        "music_assistant",
        "get_library",
        get_library,
        supports_response=SupportsResponse.ONLY,
    )
    return calls


async def _setup_panel(hass: HomeAssistant, entry: MockConfigEntry) -> None:
    """Set up the hub with a panel in the lounge and two players."""
    area = ar.async_get(hass).async_create("Lounge")
    entity_reg = er.async_get(hass)
    for name in ("kitchen", "lounge"):
        entity_reg.async_get_or_create(
            "media_player", "music_assistant", name, suggested_object_id=name
        )
    entity_reg.async_get_or_create(
        "media_player", "cast", "tv", suggested_object_id="tv"
    )
    entity_reg.async_update_entity(LOUNGE, area_id=area.id)
    hass.states.async_set(LOUNGE, "playing", PLAYING)
    hass.states.async_set(KITCHEN, "idle", {"friendly_name": "Kitchen"})

    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    async_fire_mqtt_message(hass, "lvgl/panel/sim-0001/hello", json.dumps(HELLO))
    await hass.async_block_till_done()
    device_reg = dr.async_get(hass)
    device = device_reg.async_get_device(identifiers={(DOMAIN, "sim-0001")})
    device_reg.async_update_device(device.id, area_id=area.id)
    await hass.async_block_till_done()
    await _tick(hass)


async def test_players_for_panel(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """The panel is offered Music Assistant players, its own room first."""
    await _setup_panel(hass, config_entry)

    assert _published(mqtt_mock, MUSIC_TOPIC)[-1] == {
        "players": [
            {"key": _key(LOUNGE), "name": "Lounge"},
            {"key": _key(KITCHEN), "name": "Kitchen"},
        ]
    }
    assert _published(mqtt_mock, _player_topic(LOUNGE))[-1] == {
        "available": True,
        "state": "playing",
        "title": "Blue in Green",
        "artist": "Miles Davis",
        "album": "Kind of Blue",
        "duration": 337,
        "position": 12,
        "position_at": 1_800_000_000,
        "volume": 40,
        "muted": False,
        "image": None,
        "can_group": False,
        "joinable": [],
        "group": [],
        "leader": None,
    }
    assert _published(mqtt_mock, _player_topic(KITCHEN))[-1]["state"] == "idle"
    payloads = [call.args[1] for call in mqtt_mock.async_publish.call_args_list]
    assert not any("media_player." in payload for payload in payloads)


async def test_player_state_is_shared_and_deduplicated(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A player change is published once, however many panels show it."""
    await _setup_panel(hass, config_entry)
    async_fire_mqtt_message(hass, "lvgl/panel/sim-0002/hello", json.dumps(HELLO))
    await hass.async_block_till_done()
    await _tick(hass)
    mqtt_mock.async_publish.reset_mock()

    hass.states.async_set(LOUNGE, "paused", PLAYING)
    hass.states.async_set(LOUNGE, "paused", PLAYING | {"other": 1})
    await hass.async_block_till_done()
    await _tick(hass)
    published = _published(mqtt_mock, _player_topic(LOUNGE))
    assert len(published) == 1
    assert published[0]["state"] == "paused"

    hass.states.async_set(KITCHEN, "unavailable")
    await hass.async_block_till_done()
    await _tick(hass)
    assert _published(mqtt_mock, _player_topic(KITCHEN))[-1] == {"available": False}


async def test_playback_started_elsewhere(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Playback started outside the panel is published, with a usable title."""
    await _setup_panel(hass, config_entry)
    mqtt_mock.async_publish.reset_mock()

    hass.states.async_set(KITCHEN, "buffering", {"friendly_name": "Kitchen"})
    await hass.async_block_till_done()
    await _tick(hass)
    state = _published(mqtt_mock, _player_topic(KITCHEN))[-1]
    assert state["state"] == "playing"
    assert state["title"] is None

    hass.states.async_set(
        KITCHEN,
        "playing",
        {"friendly_name": "Kitchen", "media_channel": "NPO Radio 2"},
    )
    await hass.async_block_till_done()
    await _tick(hass)
    state = _published(mqtt_mock, _player_topic(KITCHEN))[-1]
    assert state["state"] == "playing"
    assert state["title"] == "NPO Radio 2"


async def test_cover_address(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """A panel is given an address it can fetch the cover from itself."""
    await _setup_panel(hass, config_entry)

    async def image(picture: str | None, state: str = "playing") -> str | None:
        attrs = {"friendly_name": "Kitchen", "media_title": picture or "none"}
        if picture:
            attrs["entity_picture"] = picture
        hass.states.async_set(KITCHEN, state, attrs)
        await hass.async_block_till_done()
        await _tick(hass)
        return _published(mqtt_mock, _player_topic(KITCHEN))[-1]["image"]

    # Music Assistant's picture service is asked for a small JPEG.
    assert (
        await image("http://10.0.0.3:8095/imageproxy/abc123?size=512&fmt=png")
        == "http://10.0.0.3:8095/imageproxy/abc123?size=512&fmt=jpg"
    )
    # A picture elsewhere on the web is passed on as it is.
    assert (
        await image("https://i.example.com/cover/640.jpg")
        == "https://i.example.com/cover/640.jpg"
    )
    # Home Assistant's own proxied address carries a token and is not passed on.
    assert await image("/api/media_player_proxy/x?token=secret&cache=1") is None
    assert await image(None) is None
    # Nothing is playing: no cover.
    assert await image("https://i.example.com/cover/640.jpg", "idle") is None


async def test_cover_address_from_the_player(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """The player's own address is preferred to the one Home Assistant shows."""
    await _setup_panel(hass, config_entry)

    class Component:
        def get_entity(self, entity_id: str):
            entity = type("Entity", (), {})()
            entity.media_image_url = "http://10.0.0.3:8095/imageproxy/fromplayer"
            return entity if entity_id == KITCHEN else None

    hass.data["media_player"] = Component()
    hass.states.async_set(
        KITCHEN,
        "playing",
        {
            "friendly_name": "Kitchen",
            "entity_picture": "/api/media_player_proxy/x?token=secret",
        },
    )
    await hass.async_block_till_done()
    await _tick(hass)
    state = _published(mqtt_mock, _player_topic(KITCHEN))[-1]
    assert (
        state["image"] == "http://10.0.0.3:8095/imageproxy/fromplayer?size=512&fmt=jpg"
    )
    assert "token" not in json.dumps(state)


async def test_dropped_player_is_cleared(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A player no panel offers any more loses its retained state."""
    await _setup_panel(hass, config_entry)
    mqtt_mock.async_publish.reset_mock()
    er.async_get(hass).async_remove(KITCHEN)
    await hass.async_block_till_done()
    await _tick(hass)
    assert _published(mqtt_mock, _player_topic(KITCHEN)) == [None]
    assert len(_published(mqtt_mock, MUSIC_TOPIC)[-1]["players"]) == 1


async def test_library(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """Favourites, playlists and radio are published once for all panels."""
    calls = _add_music_assistant(hass)
    await _setup_panel(hass, config_entry)

    library = _published(mqtt_mock, LIBRARY_TOPIC)[-1]
    assert [item["name"] for item in library["playlists"]] == ["Dinner", "Focus"]
    assert [item["name"] for item in library["radio"]] == ["Radio 1"]
    assert [(i["name"], i["kind"]) for i in library["favourites"]] == [
        ("Dinner", "playlist"),
        ("Radio 1", "radio"),
        ("Kind of Blue", "album"),
        ("Dune", "audiobook"),
    ]
    assert [item["name"] for item in library["audiobooks"]] == ["Dune", "Emma"]
    assert "://" not in json.dumps(library)
    assert all(call.data["config_entry_id"] == "ma1" for call in calls)

    count = len(calls)
    await _tick(hass, seconds=31 * 60)
    assert len(calls) > count


async def test_library_without_music_assistant(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Without Music Assistant the library is empty rather than missing."""
    await _setup_panel(hass, config_entry)
    assert _published(mqtt_mock, LIBRARY_TOPIC)[-1] == {
        "favourites": [],
        "playlists": [],
        "radio": [],
        "audiobooks": [],
    }


async def test_library_error_is_survived(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A failing library action gives an empty library."""
    _add_music_assistant_entry(hass)

    async def fail(call: ServiceCall) -> dict:
        raise HomeAssistantError("boom")

    hass.services.async_register(
        "music_assistant", "get_library", fail, supports_response=SupportsResponse.ONLY
    )
    await _setup_panel(hass, config_entry)
    assert _published(mqtt_mock, LIBRARY_TOPIC)[-1]["playlists"] == []


async def _command(hass: HomeAssistant, mqtt_mock, **command) -> dict:
    mqtt_mock.async_publish.reset_mock()
    async_fire_mqtt_message(
        hass,
        "lvgl/panel/sim-0001/cmd",
        json.dumps({"id": "c1", "page": "music", "key": _key(LOUNGE)} | command),
    )
    await hass.async_block_till_done()
    acks = _published(mqtt_mock, "lvgl/panel/sim-0001/ack")
    assert len(acks) == 1
    return acks[0]


async def test_commands_call_services(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Valid intents become service calls."""
    _add_music_assistant(hass)
    await _setup_panel(hass, config_entry)
    services = {
        name: async_mock_service(hass, "media_player", name)
        for name in (
            "media_play",
            "media_pause",
            "media_next_track",
            "media_previous_track",
            "volume_set",
            "volume_mute",
        )
    }
    play_media = async_mock_service(hass, "music_assistant", "play_media")

    for action, service in (
        ("play", "media_play"),
        ("pause", "media_pause"),
        ("next", "media_next_track"),
        ("previous", "media_previous_track"),
    ):
        assert await _command(hass, mqtt_mock, action=action) == {
            "id": "c1",
            "ok": True,
        }
        assert services[service][0].data == {"entity_id": LOUNGE}

    assert (await _command(hass, mqtt_mock, action="set_volume", value=55))["ok"]
    assert services["volume_set"][0].data == {
        "entity_id": LOUNGE,
        "volume_level": 0.55,
    }
    assert (await _command(hass, mqtt_mock, action="mute", value=True))["ok"]
    assert services["volume_mute"][0].data == {
        "entity_id": LOUNGE,
        "is_volume_muted": True,
    }

    item = opaque_key("library://radio/7")
    assert (await _command(hass, mqtt_mock, action="play_item", value=item))["ok"]
    assert play_media[0].data == {
        "entity_id": LOUNGE,
        "media_id": "library://radio/7",
        "media_type": "radio",
        "enqueue": "replace",
    }
    ack = _published(mqtt_mock, "lvgl/panel/sim-0001/ack")[0]
    assert ack == {"id": "c1", "ok": True, "message": "Radio 1"}

    # A stream with no title shows the station that was asked for.
    hass.states.async_set(LOUNGE, "playing", PLAYING | {"media_title": None})
    await hass.async_block_till_done()
    await _tick(hass)
    assert _published(mqtt_mock, _player_topic(LOUNGE))[-1]["title"] == "Radio 1"


SEARCH_TOPIC = "lvgl/panel/sim-0001/search"
FOUND = {
    "artists": [{"name": "Miles Davis", "uri": "spotify://artist/1"}],
    "albums": [
        {
            "name": "Kind of Blue",
            "uri": "spotify://album/2",
            "artists": [{"name": "Miles Davis"}],
        },
        {"name": "No address"},
    ],
    "tracks": [
        {
            "name": "Blue in Green",
            "uri": "spotify://track/3",
            "artists": [{"name": "Miles Davis"}, {"name": "Bill Evans"}],
        }
    ],
    "playlists": [],
    "radio": None,
    "podcasts": [{"name": "Not offered", "uri": "spotify://podcast/9"}],
}


async def test_search(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """A search returns results to the panel that asked, and they can be played."""
    _add_music_assistant(hass)
    await _setup_panel(hass, config_entry)
    calls: list[ServiceCall] = []

    async def search(call: ServiceCall) -> dict:
        calls.append(call)
        return FOUND

    hass.services.async_register(
        "music_assistant", "search", search, supports_response=SupportsResponse.ONLY
    )
    play_media = async_mock_service(hass, "music_assistant", "play_media")

    assert await _command(hass, mqtt_mock, action="search", value="  miles d ") == {
        "id": "c1",
        "ok": True,
    }
    assert calls[0].data == {"config_entry_id": "ma1", "name": "miles d", "limit": 6}
    sent = [
        call
        for call in mqtt_mock.async_publish.call_args_list
        if call.args[0] == SEARCH_TOPIC
    ]
    assert len(sent) == 1
    assert sent[0].args[3] is False
    found = json.loads(sent[0].args[1])
    assert found["query"] == "miles d"
    assert [(r["name"], r["sub"], r["kind"]) for r in found["results"]] == [
        ("Miles Davis", "", "artist"),
        ("Kind of Blue", "Miles Davis", "album"),
        ("Blue in Green", "Miles Davis", "track"),
    ]
    assert "://" not in sent[0].args[1]

    ack = await _command(
        hass, mqtt_mock, action="play_item", value=found["results"][2]["key"]
    )
    assert ack == {"id": "c1", "ok": True, "message": "Blue in Green"}
    assert play_media[0].data["media_id"] == "spotify://track/3"
    assert play_media[0].data["media_type"] == "track"


async def test_search_is_validated(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A search needs a usable query and Music Assistant."""
    await _setup_panel(hass, config_entry)
    ack = await _command(hass, mqtt_mock, action="search", value="miles")
    assert ack["error"] == "not_configured"

    _add_music_assistant(hass)
    for value in ("m", " ", 5, None, "x" * 61):
        ack = await _command(hass, mqtt_mock, action="search", value=value)
        assert ack["error"] == "invalid_value"
    assert not _published(mqtt_mock, SEARCH_TOPIC)


async def test_commands_are_validated(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Intents for other players, unknown items or bad values are refused."""
    _add_music_assistant(hass)
    await _setup_panel(hass, config_entry)
    calls = async_mock_service(hass, "media_player", "volume_set")

    cases = [
        ({"action": "play", "key": opaque_key("media_player.tv")}, "unknown_key"),
        ({"action": "set_volume", "value": 150}, "out_of_range"),
        ({"action": "set_volume", "value": "loud"}, "invalid_value"),
        ({"action": "set_volume", "value": True}, "invalid_value"),
        ({"action": "mute", "value": 1}, "invalid_value"),
        ({"action": "play_item", "value": "nope"}, "unknown_item"),
        ({"action": "play_item", "value": 5}, "unknown_item"),
        ({"action": "dance"}, "unknown_action"),
    ]
    for command, error in cases:
        ack = await _command(hass, mqtt_mock, **command)
        assert ack == {"id": "c1", "ok": False, "error": error}
    assert not calls

    hass.states.async_set(LOUNGE, "unavailable")
    assert (await _command(hass, mqtt_mock, action="play"))["error"] == "unavailable"


async def test_refresh_library_command(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A panel can ask for the library to be fetched again."""
    calls = _add_music_assistant(hass)
    await _setup_panel(hass, config_entry)
    count = len(calls)
    LIBRARY[("radio", False)].append({"name": "Radio 2", "uri": "library://radio/8"})
    try:
        ack = await _command(hass, mqtt_mock, action="refresh_library")
    finally:
        LIBRARY[("radio", False)].pop()
    assert ack["ok"]
    assert len(calls) > count
    names = [i["name"] for i in _published(mqtt_mock, LIBRARY_TOPIC)[-1]["radio"]]
    assert names == ["Radio 1", "Radio 2"]


async def test_remove_clears_music_state(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Forgetting the only panel clears its music topics and player states."""
    await _setup_panel(hass, config_entry)
    mqtt_mock.async_publish.reset_mock()
    await config_entry.runtime_data.async_forget_panel("sim-0001")
    await _tick(hass)
    assert _published(mqtt_mock, MUSIC_TOPIC) == [None]
    assert _published(mqtt_mock, _player_topic(LOUNGE)) == [None]


GROUPING = 524288  # MediaPlayerEntityFeature.GROUPING


async def test_group_is_reported(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """A player says whether it can be grouped, and with which players it is."""
    await _setup_panel(hass, config_entry)
    state = _published(mqtt_mock, _player_topic(LOUNGE))[-1]
    assert state["can_group"] is False
    assert state["group"] == []

    mqtt_mock.async_publish.reset_mock()
    hass.states.async_set(
        LOUNGE,
        "playing",
        PLAYING | {"supported_features": GROUPING, "group_members": [LOUNGE, KITCHEN]},
    )
    await hass.async_block_till_done()
    await _tick(hass)
    state = _published(mqtt_mock, _player_topic(LOUNGE))[-1]
    assert state["can_group"] is True
    assert state["group"] == [_key(KITCHEN)]
    assert state["leader"] is None

    # The kitchen follows: its group is led by the lounge, which is listed first.
    hass.states.async_set(
        KITCHEN,
        "playing",
        {"friendly_name": "Kitchen", "group_members": [LOUNGE, KITCHEN]},
    )
    await hass.async_block_till_done()
    await _tick(hass)
    state = _published(mqtt_mock, _player_topic(KITCHEN))[-1]
    assert state["group"] == [_key(LOUNGE)]
    assert state["leader"] == _key(LOUNGE)


async def test_join_and_unjoin(hass: HomeAssistant, mqtt_mock, config_entry) -> None:
    """A panel adds one of its players to another's group, and takes it out."""
    _add_music_assistant(hass)
    await _setup_panel(hass, config_entry)
    join = async_mock_service(hass, "media_player", "join")
    unjoin = async_mock_service(hass, "media_player", "unjoin")
    kitchen = _key(KITCHEN)

    # Neither player says it can be grouped.
    ack = await _command(hass, mqtt_mock, action="join", value=kitchen)
    assert ack == {"id": "c1", "ok": False, "error": "unsupported"}

    hass.states.async_set(LOUNGE, "playing", PLAYING | {"supported_features": GROUPING})
    hass.states.async_set(
        KITCHEN, "idle", {"friendly_name": "Kitchen", "supported_features": GROUPING}
    )
    await hass.async_block_till_done()
    assert (await _command(hass, mqtt_mock, action="join", value=kitchen))["ok"]
    assert join[0].data == {"entity_id": LOUNGE, "group_members": [KITCHEN]}

    assert (await _command(hass, mqtt_mock, action="unjoin", value=kitchen))["ok"]
    assert unjoin[0].data == {"entity_id": KITCHEN}

    # Only the panel's own players, and never a player with itself.
    for value in (opaque_key("media_player.tv"), _key(LOUNGE), 5, None):
        ack = await _command(hass, mqtt_mock, action="join", value=value)
        assert ack == {"id": "c1", "ok": False, "error": "unknown_key"}
    assert len(join) == 1


async def test_joinable_players_without_music_assistant(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Where Music Assistant cannot be asked, players that can be grouped are offered."""
    await _setup_panel(hass, config_entry)
    assert _published(mqtt_mock, _player_topic(LOUNGE))[-1]["joinable"] == []

    hass.states.async_set(LOUNGE, "playing", PLAYING | {"supported_features": GROUPING})
    await hass.async_block_till_done()
    await _tick(hass)
    # The kitchen cannot be grouped itself.
    assert _published(mqtt_mock, _player_topic(LOUNGE))[-1]["joinable"] == []

    # A change to the kitchen changes what the lounge can take into its group.
    hass.states.async_set(
        KITCHEN, "idle", {"friendly_name": "Kitchen", "supported_features": GROUPING}
    )
    await hass.async_block_till_done()
    await _tick(hass)
    assert _published(mqtt_mock, _player_topic(LOUNGE))[-1]["joinable"] == [
        _key(KITCHEN)
    ]

    # One of Music Assistant's own groups is a player to choose, not to add.
    hass.states.async_set(
        KITCHEN,
        "idle",
        {
            "friendly_name": "Kitchen",
            "supported_features": GROUPING,
            "mass_player_type": "group",
        },
    )
    await hass.async_block_till_done()
    await _tick(hass)
    assert _published(mqtt_mock, _player_topic(LOUNGE))[-1]["joinable"] == []


async def test_music_assistant_group_is_not_a_member(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """A group set up in Music Assistant is a player, not a member of a group."""
    await _setup_panel(hass, config_entry)
    unjoin = async_mock_service(hass, "media_player", "unjoin")
    # The kitchen is one of Music Assistant's groups, with the lounge in it.
    hass.states.async_set(
        KITCHEN,
        "idle",
        {
            "friendly_name": "Kitchen",
            "supported_features": GROUPING,
            "mass_player_type": "group",
            "group_members": [LOUNGE],
        },
    )
    hass.states.async_set(
        LOUNGE,
        "playing",
        PLAYING | {"supported_features": GROUPING, "group_members": [KITCHEN, LOUNGE]},
    )
    await hass.async_block_till_done()
    await _tick(hass)
    # The lounge is what the group is made of: not in step with it for now,
    # and not on offer to be.
    group = _published(mqtt_mock, _player_topic(KITCHEN))[-1]
    assert group["group"] == []
    assert group["can_group"] is True
    assert group["joinable"] == []
    lounge = _published(mqtt_mock, _player_topic(LOUNGE))[-1]
    assert lounge["group"] == []
    assert lounge["leader"] is None
    assert lounge["joinable"] == []

    # It cannot be taken out of the group it is made of, either way round.
    ack = await _command(hass, mqtt_mock, action="unjoin", value=_key(KITCHEN))
    assert ack["ok"] is False and ack["error"] == "unsupported"
    ack = await _command(
        hass, mqtt_mock, key=_key(KITCHEN), action="unjoin", value=_key(LOUNGE)
    )
    assert ack["ok"] is False and ack["error"] == "unsupported"
    assert not unjoin


class _MassPlayers:
    """Stand-in for the players Music Assistant's client knows."""

    def __init__(self, can_group_with: dict[str, set[str]]) -> None:
        self.can_group_with = can_group_with

    def get(self, player_id: str) -> SimpleNamespace | None:
        if player_id not in self.can_group_with:
            return None
        return SimpleNamespace(can_group_with=self.can_group_with[player_id])


async def test_music_assistant_says_who_can_join(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Music Assistant decides which players can follow one that leads."""
    _add_music_assistant_entry(hass)
    ma_entry = hass.config_entries.async_get_entry("ma1")
    players = _MassPlayers({"lounge": {"kitchen", "gone"}, "kitchen": set()})
    ma_entry.runtime_data = SimpleNamespace(mass=SimpleNamespace(players=players))
    entity_reg = er.async_get(hass)
    for name in ("kitchen", "lounge", "study"):
        entity_reg.async_get_or_create(
            "media_player",
            "music_assistant",
            name,
            suggested_object_id=name,
            config_entry=ma_entry,
        )
    hass.states.async_set(
        "media_player.study",
        "idle",
        {"friendly_name": "Study", "supported_features": GROUPING},
    )
    await _setup_panel(hass, config_entry)
    join = async_mock_service(hass, "media_player", "join")

    # The lounge can lead. The kitchen can follow it without being able to
    # lead a group itself; the study, which could lead one, cannot follow.
    hass.states.async_set(LOUNGE, "playing", PLAYING | {"supported_features": GROUPING})
    await hass.async_block_till_done()
    await _tick(hass)
    assert _published(mqtt_mock, _player_topic(LOUNGE))[-1]["joinable"] == [
        _key(KITCHEN)
    ]
    assert _published(mqtt_mock, _player_topic(KITCHEN))[-1]["joinable"] == []

    assert (await _command(hass, mqtt_mock, action="join", value=_key(KITCHEN)))["ok"]
    assert join[0].data == {"entity_id": LOUNGE, "group_members": [KITCHEN]}

    ack = await _command(
        hass, mqtt_mock, action="join", value=_key("media_player.study")
    )
    assert ack["ok"] is False and ack["error"] == "unsupported"

    # Music Assistant's client is not as expected: fall back on the players
    # that can be grouped themselves.
    ma_entry.runtime_data = None
    hass.states.async_set(LOUNGE, "paused", PLAYING | {"supported_features": GROUPING})
    await hass.async_block_till_done()
    await _tick(hass)
    assert _published(mqtt_mock, _player_topic(LOUNGE))[-1]["joinable"] == [
        _key("media_player.study")
    ]


async def test_join_goes_to_the_leader(
    hass: HomeAssistant, mqtt_mock, config_entry
) -> None:
    """Asked of a player that follows another, the newcomer joins the leader."""
    _add_music_assistant(hass)
    await _setup_panel(hass, config_entry)
    join = async_mock_service(hass, "media_player", "join")
    hass.states.async_set(
        "media_player.study",
        "playing",
        {"friendly_name": "Study", "supported_features": GROUPING},
    )
    hass.states.async_set(
        LOUNGE,
        "playing",
        PLAYING
        | {
            "supported_features": GROUPING,
            "group_members": ["media_player.study", LOUNGE],
        },
    )
    hass.states.async_set(
        KITCHEN, "idle", {"friendly_name": "Kitchen", "supported_features": GROUPING}
    )
    await hass.async_block_till_done()
    assert (await _command(hass, mqtt_mock, action="join", value=_key(KITCHEN)))["ok"]
    assert join[0].data == {
        "entity_id": "media_player.study",
        "group_members": [LOUNGE, KITCHEN],
    }
