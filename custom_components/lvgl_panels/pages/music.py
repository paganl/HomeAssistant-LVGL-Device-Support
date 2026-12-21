"""The music page: Music Assistant players, library and commands."""

from __future__ import annotations

import logging
from typing import Any

import voluptuous as vol
from yarl import URL

from homeassistant.components.media_player import (
    ATTR_GROUP_MEMBERS,
    ATTR_MEDIA_ALBUM_NAME,
    ATTR_MEDIA_ARTIST,
    ATTR_MEDIA_CHANNEL,
    ATTR_MEDIA_DURATION,
    ATTR_MEDIA_POSITION,
    ATTR_MEDIA_POSITION_UPDATED_AT,
    ATTR_MEDIA_TITLE,
    ATTR_MEDIA_VOLUME_LEVEL,
    ATTR_MEDIA_VOLUME_MUTED,
    DOMAIN as MEDIA_PLAYER_DOMAIN,
    SERVICE_JOIN,
    SERVICE_UNJOIN,
    MediaPlayerEntityFeature,
)
from homeassistant.config_entries import ConfigEntryState
from homeassistant.const import (
    ATTR_ENTITY_ID,
    ATTR_ENTITY_PICTURE,
    ATTR_SUPPORTED_FEATURES,
    SERVICE_MEDIA_NEXT_TRACK,
    SERVICE_MEDIA_PAUSE,
    SERVICE_MEDIA_PLAY,
    SERVICE_MEDIA_PREVIOUS_TRACK,
    SERVICE_VOLUME_MUTE,
    SERVICE_VOLUME_SET,
    STATE_BUFFERING,
    STATE_PAUSED,
    STATE_PLAYING,
    STATE_UNAVAILABLE,
    STATE_UNKNOWN,
)
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers import entity_registry as er

from ..const import (
    MAX_MUSIC_PLAYERS,
    MUSIC_ART_SIZE,
    MUSIC_ASSISTANT_DOMAIN,
    MUSIC_LIBRARY_LIMIT,
)
from .common import CommandDone, CommandError, entity_area, opaque_key

_LOGGER = logging.getLogger(__name__)

SERVICE_GET_LIBRARY = "get_library"
SERVICE_PLAY_MEDIA = "play_media"
SERVICE_SEARCH = "search"

# Search covers the library and the streaming providers. Each kind returns a
# few items so that every kind gets a look-in on a small screen.
SEARCH_PER_KIND = 6
SEARCH_MIN_LENGTH = 2
SEARCH_MAX_LENGTH = 60
SEARCH_KINDS: tuple[tuple[str, str], ...] = (
    ("artists", "artist"),
    ("albums", "album"),
    ("tracks", "track"),
    ("playlists", "playlist"),
    ("radio", "radio"),
    ("audiobooks", "audiobook"),
)
# How many found items stay playable. Older ones are forgotten.
SEARCH_REMEMBERED = 300

ACTION_REFRESH_LIBRARY = "refresh_library"
ACTION_PLAY_ITEM = "play_item"
ACTION_SEARCH = "search"
ACTION_SET_VOLUME = "set_volume"
ACTION_MUTE = "mute"
ACTION_JOIN = "join"
ACTION_UNJOIN = "unjoin"
# Music Assistant marks its own groups (sync groups, universal groups) with
# this attribute. A group is a player like any other: one to choose, and one
# that others can be put in step with. It is never added to another player.
ATTR_MASS_PLAYER_TYPE = "mass_player_type"
MASS_PLAYER_TYPE_GROUP = "group"
SIMPLE_ACTIONS = {
    "play": SERVICE_MEDIA_PLAY,
    "pause": SERVICE_MEDIA_PAUSE,
    "next": SERVICE_MEDIA_NEXT_TRACK,
    "previous": SERVICE_MEDIA_PREVIOUS_TRACK,
}

# The tabs of the browse view, and the library queries that fill each one.
LIBRARY_TABS: dict[str, list[tuple[str, bool]]] = {
    "favourites": [
        ("playlist", True),
        ("radio", True),
        ("album", True),
        ("audiobook", True),
    ],
    "playlists": [("playlist", False)],
    "radio": [("radio", False)],
    "audiobooks": [("audiobook", False)],
}


def _mass_player(hass: HomeAssistant, entity_id: str) -> Any:
    """Return Music Assistant's own record of a player, or None.

    Music Assistant's client is not ours: nothing about it is taken for
    granted, and every caller has a fallback on what Home Assistant says.
    """
    entry = er.async_get(hass).async_get(entity_id)
    if entry is None or entry.platform != MUSIC_ASSISTANT_DOMAIN:
        return None
    for config_entry in hass.config_entries.async_entries(MUSIC_ASSISTANT_DOMAIN):
        if config_entry.entry_id != entry.config_entry_id:
            continue
        try:
            return config_entry.runtime_data.mass.players.get(entry.unique_id)
        except AttributeError:
            return None
    return None


def player_key(hass: HomeAssistant, entity_id: str) -> str:
    """Return the short key a panel knows a player by.

    The key comes from the player's fixed ID, which for Music Assistant is
    the speaker's own. A player that is renamed, in Home Assistant or at its
    maker, keeps its key, so a panel never ends up working another speaker.
    Only a player Home Assistant has no fixed ID for is known by entity ID.
    """
    entry = er.async_get(hass).async_get(entity_id)
    if entry is None:
        return opaque_key(entity_id)
    return opaque_key(f"{entry.platform}:{entry.unique_id}")


def player_name(hass: HomeAssistant, entity_id: str) -> str:
    """Return the name a panel shows for a player.

    Music Assistant's own name for the player comes first, so that a panel
    and Music Assistant always call a speaker the same thing. Otherwise it is
    the name Home Assistant gives the entity.
    """
    name = getattr(_mass_player(hass, entity_id), "name", None)
    if isinstance(name, str) and name.strip():
        return name.strip()
    state = hass.states.get(entity_id)
    return state.name if state else entity_id


def entity_for(hass: HomeAssistant, entity_ids: list[str], key: Any) -> str | None:
    """Return which of a panel's players a key stands for."""
    return next(
        (eid for eid in entity_ids if player_key(hass, eid) == key),
        None,
    )


def group_members(hass: HomeAssistant, entity_id: str) -> list[str]:
    """Return the speakers of one of Music Assistant's own groups.

    Home Assistant lists them on the group's entity. Where it does not, as
    it may while the group is silent, Music Assistant is asked. Any other
    player has no members in this sense.
    """
    state = hass.states.get(entity_id)
    if state is None or not _is_group(state):
        return []
    listed = state.attributes.get(ATTR_GROUP_MEMBERS)
    members = [
        member
        for member in (listed if isinstance(listed, (list, tuple)) else [])
        if isinstance(member, str) and member != entity_id
    ]
    if members:
        return members
    player = _mass_player(hass, entity_id)
    registry = er.async_get(hass)
    for attribute in ("group_members", "group_childs"):
        player_ids = getattr(player, attribute, None)
        if not isinstance(player_ids, (list, tuple, set, frozenset)):
            continue
        found = [
            member
            for player_id in player_ids
            if isinstance(player_id, str)
            and (
                member := registry.async_get_entity_id(
                    MEDIA_PLAYER_DOMAIN, MUSIC_ASSISTANT_DOMAIN, player_id
                )
            )
            and member != entity_id
        ]
        if found:
            return found
    return []


def _entities_of(hass: HomeAssistant, player_ids: Any, skip: str) -> list[str]:
    """Return the entities of Music Assistant player IDs, without one."""
    if not isinstance(player_ids, (list, tuple, set, frozenset)):
        return []
    registry = er.async_get(hass)
    return [
        member
        for player_id in player_ids
        if isinstance(player_id, str)
        and (
            member := registry.async_get_entity_id(
                MEDIA_PLAYER_DOMAIN, MUSIC_ASSISTANT_DOMAIN, player_id
            )
        )
        and member != skip
    ]


def own_speakers(hass: HomeAssistant, entity_id: str) -> list[str]:
    """Return the speakers a Music Assistant group is made of.

    These were chosen in Music Assistant and cannot leave the group: the
    group stands for them. A speaker that was only put in step with the
    group for now is not one of them. Music Assistant says which is which;
    where it does not, every speaker in the group counts as its own.
    """
    static = _entities_of(
        hass,
        getattr(_mass_player(hass, entity_id), "static_group_members", None),
        entity_id,
    )
    return static or group_members(hass, entity_id)


def active_group_of(hass: HomeAssistant, entity_id: str) -> str | None:
    """Return the Music Assistant group a speaker is playing in, if any.

    Music started on such a speaker by itself takes it out of that group,
    while the rest of the group plays on: a panel warns about that.
    """
    for state in hass.states.async_all(MEDIA_PLAYER_DOMAIN):
        if (
            state.entity_id != entity_id
            and _is_group(state)
            and state.state in (STATE_PLAYING, STATE_PAUSED, STATE_BUFFERING)
            and entity_id in group_members(hass, state.entity_id)
        ):
            return state.entity_id
    return None


def resolve(
    hass: HomeAssistant,
    area_id: str | None,
    configured: list[str] | None = None,
    show_group_members: bool = False,
) -> list[str]:
    """Return the players for a panel.

    Players chosen in the panel's settings are used as they are. Otherwise the
    panel is offered every Music Assistant player, its own area first, and
    within an area a group before single speakers, so that the group is the
    player a panel starts on.

    Speakers that one of Music Assistant's groups is made of are left out
    while that group is offered: the group stands for them, and music started
    on one of them by itself would split the group. A panel set to show them
    lists them after all. A speaker that is only in step with a group for
    now stays in the list.
    """
    if configured:
        return list(configured)[:MAX_MUSIC_PLAYERS]
    entries = [
        entry
        for entry in er.async_get(hass).entities.values()
        if entry.domain == MEDIA_PLAYER_DOMAIN
        and entry.platform == MUSIC_ASSISTANT_DOMAIN
        and entry.disabled_by is None
    ]
    groups = {
        entry.entity_id
        for entry in entries
        if (state := hass.states.get(entry.entity_id)) and _is_group(state)
    }
    hidden: set[str] = set()
    if not show_group_members:
        for group in groups:
            hidden.update(own_speakers(hass, group))
        hidden -= groups
    entries = [entry for entry in entries if entry.entity_id not in hidden]
    entries.sort(
        key=lambda entry: (
            area_id is None or entity_area(hass, entry) != area_id,
            entry.entity_id not in groups,
            entry.entity_id,
        )
    )
    return [entry.entity_id for entry in entries[:MAX_MUSIC_PLAYERS]]


def build_panel(hass: HomeAssistant, entity_ids: list[str]) -> dict[str, Any]:
    """Build a panel's music view model: which players it offers, in order."""
    return {
        "players": [
            {"key": player_key(hass, entity_id), "name": player_name(hass, entity_id)}
            for entity_id in entity_ids
        ]
    }


def build_player(
    hass: HomeAssistant,
    entity_id: str,
    requested: str | None = None,
    others: list[str] | None = None,
) -> dict[str, Any]:
    """Build the shared state of one player.

    Radio streams often report no title. While something is playing without
    one, the station's name is used, or else the name of the item last
    started from a panel. A player that is buffering counts as playing.
    `others` are the players that could be put in step with this one.
    """
    state = hass.states.get(entity_id)
    if state is None or state.state in (STATE_UNAVAILABLE, STATE_UNKNOWN):
        return {"available": False}
    attrs = state.attributes
    updated_at = attrs.get(ATTR_MEDIA_POSITION_UPDATED_AT)
    volume = attrs.get(ATTR_MEDIA_VOLUME_LEVEL)
    playing = STATE_PLAYING if state.state == STATE_BUFFERING else state.state
    active = playing in (STATE_PLAYING, STATE_PAUSED)
    return {
        "available": True,
        "state": playing if active else "idle",
        "title": attrs.get(ATTR_MEDIA_TITLE)
        or ((attrs.get(ATTR_MEDIA_CHANNEL) or requested) if active else None),
        "artist": attrs.get(ATTR_MEDIA_ARTIST),
        "album": attrs.get(ATTR_MEDIA_ALBUM_NAME),
        "duration": attrs.get(ATTR_MEDIA_DURATION),
        "position": attrs.get(ATTR_MEDIA_POSITION),
        "position_at": int(updated_at.timestamp()) if updated_at else None,
        "volume": round(volume * 100) if volume is not None else None,
        "muted": bool(attrs.get(ATTR_MEDIA_VOLUME_MUTED)),
        "image": _image_url(hass, entity_id, attrs) if active else None,
        "can_group": _can_group(state),
        "joinable": [
            player_key(hass, other) for other in joinable(hass, entity_id, others or [])
        ],
        "group": [player_key(hass, member) for member in _group_of(hass, state)],
        "leader": _leader_key(hass, state),
    }


def _can_group(state: Any) -> bool:
    """Return whether a player can play in step with others."""
    features = state.attributes.get(ATTR_SUPPORTED_FEATURES) or 0
    return bool(features & MediaPlayerEntityFeature.GROUPING)


def _is_group(state: Any) -> bool:
    """Return whether a player is one of Music Assistant's own groups."""
    return state.attributes.get(ATTR_MASS_PLAYER_TYPE) == MASS_PLAYER_TYPE_GROUP


def _mass_can_group_with(hass: HomeAssistant, entity_id: str) -> set[str] | None:
    """Return the players Music Assistant lets this one group with.

    Music Assistant knows which players can play in step: those of one
    make, or that share an audio protocol. Home Assistant only says whether
    a player can lead a group at all. None is returned when Music Assistant
    cannot be asked, for a player of another integration for one.
    """
    allowed = getattr(_mass_player(hass, entity_id), "can_group_with", None)
    if not isinstance(allowed, (set, frozenset, list, tuple)):
        return None
    registry = er.async_get(hass)
    return {
        other
        for player_id in allowed
        if isinstance(player_id, str)
        and (
            other := registry.async_get_entity_id(
                MEDIA_PLAYER_DOMAIN, MUSIC_ASSISTANT_DOMAIN, player_id
            )
        )
    }


def joinable(hass: HomeAssistant, entity_id: str, others: list[str]) -> list[str]:
    """Return which of the other players can be put in step with this one.

    This player is the one chosen on the panel: a single speaker, or one of
    Music Assistant's groups, which is a player like any other. It must be
    able to take others along. Never offered are:

    - the speakers a chosen group is made of: they play with it already;
    - another of Music Assistant's groups: a group does not follow a player.

    Music Assistant then says which players can follow. For a group that it
    says nothing for, those that can follow one of the group's own speakers
    can. Where it cannot be asked, any player that can be grouped is offered.
    """
    state = hass.states.get(entity_id)
    if (
        state is None
        or state.state in (STATE_UNAVAILABLE, STATE_UNKNOWN)
        or not _can_group(state)
    ):
        return []
    own = own_speakers(hass, entity_id)
    allowed = _mass_can_group_with(hass, entity_id)
    if not allowed and own:
        of_speakers = [_mass_can_group_with(hass, speaker) for speaker in own]
        if any(found is not None for found in of_speakers):
            allowed = set().union(*(found or set() for found in of_speakers))
    found = []
    for other in others:
        other_state = hass.states.get(other)
        if (
            other == entity_id
            or other in own
            or other_state is None
            or other_state.state in (STATE_UNAVAILABLE, STATE_UNKNOWN)
            or _is_group(other_state)
        ):
            continue
        if other in allowed if allowed is not None else _can_group(other_state):
            found.append(other)
    return found


def _leader(hass: HomeAssistant, state: Any) -> str | None:
    """Return the player this one follows, if it follows another.

    Music Assistant names it: the player it is in step with, or the group it
    is playing in. Otherwise it is the first of the players Home Assistant
    lists as playing together.
    """
    if _is_group(state):
        return None
    player = _mass_player(hass, state.entity_id)
    for attribute in ("synced_to", "active_group"):
        followed = _entities_of(
            hass, [getattr(player, attribute, None)], state.entity_id
        )
        if followed:
            return followed[0]
    members = state.attributes.get(ATTR_GROUP_MEMBERS)
    if not _group_of(hass, state) or members[0] == state.entity_id:
        return None
    return members[0] if members[0] in _group_of(hass, state) else None


def _leader_key(hass: HomeAssistant, state: Any) -> str | None:
    """Return the key of the player this one follows, if it follows another."""
    leader = _leader(hass, state)
    return player_key(hass, leader) if leader else None


def _group_of(hass: HomeAssistant, state: Any) -> list[str]:
    """Return the other players that were put in step with this one.

    For one of Music Assistant's groups these are the speakers added to it
    for now, not the ones it is made of. No group is ever among them.
    """
    members = state.attributes.get(ATTR_GROUP_MEMBERS)
    if not isinstance(members, (list, tuple)):
        return []
    own = own_speakers(hass, state.entity_id) if _is_group(state) else []
    return [
        member
        for member in members
        if isinstance(member, str)
        and member != state.entity_id
        and member not in own
        and not ((other := hass.states.get(member)) and _is_group(other))
    ]


def _image_url(hass: HomeAssistant, entity_id: str, attrs: Any) -> str | None:
    """Return an address a panel can fetch the cover from, or None.

    The player's own address for the picture is used: for Music Assistant
    that is its server, which needs no login. Home Assistant's proxied
    address is never passed on, as it carries an access token and only works
    through Home Assistant. Music Assistant's picture service is asked for a
    small JPEG, so that a panel never has to shrink a large picture.
    """
    component = hass.data.get(MEDIA_PLAYER_DOMAIN)
    entity = component.get_entity(entity_id) if component is not None else None
    url = getattr(entity, "media_image_url", None) or attrs.get(ATTR_ENTITY_PICTURE)
    if not isinstance(url, str) or not url.startswith(("http://", "https://")):
        return None
    try:
        parsed = URL(url)
    except ValueError:
        return None
    if "/imageproxy" in parsed.path:
        parsed = parsed.update_query(size=str(MUSIC_ART_SIZE), fmt="jpg")
    return str(parsed)


def _artist_of(item: dict[str, Any]) -> str:
    """Return the name of an item's first artist, or an empty string."""
    artists = item.get("artists")
    if isinstance(artists, list) and artists and isinstance(artists[0], dict):
        name = artists[0].get("name")
        if isinstance(name, str):
            return name
    return ""


class MusicLibrary:
    """Favourites, playlists and radio stations fetched from Music Assistant."""

    def __init__(self, hass: HomeAssistant) -> None:
        """Initialise an empty library."""
        self.hass = hass
        self._uris: dict[str, tuple[str, str, str]] = {}
        # Items found by a search, so that a panel can play one by its key.
        self._found: dict[str, tuple[str, str, str]] = {}
        # The item last started on each player from a panel, by entity ID.
        self.requested: dict[str, str] = {}

    def uri_for(self, key: str) -> tuple[str, str, str] | None:
        """Return the (URI, media type, name) behind an item key."""
        return self._uris.get(key) or self._found.get(key)

    async def async_search(self, query: Any) -> dict[str, Any]:
        """Search Music Assistant and return the results for a panel.

        Artists come first, then albums, tracks, playlists, radio stations
        and audiobooks. Each result carries the artist's name where the
        item has one.
        """
        if not isinstance(query, str):
            raise CommandError("invalid_value")
        query = query.strip()
        if not SEARCH_MIN_LENGTH <= len(query) <= SEARCH_MAX_LENGTH:
            raise CommandError("invalid_value")
        entries = [
            entry
            for entry in self.hass.config_entries.async_entries(MUSIC_ASSISTANT_DOMAIN)
            if entry.state is ConfigEntryState.LOADED
        ]
        if not entries:
            raise CommandError("not_configured")
        response = await self.hass.services.async_call(
            MUSIC_ASSISTANT_DOMAIN,
            SERVICE_SEARCH,
            {
                "config_entry_id": entries[0].entry_id,
                "name": query,
                "limit": SEARCH_PER_KIND,
            },
            blocking=True,
            return_response=True,
        )
        results: list[dict[str, str]] = []
        for group, kind in SEARCH_KINDS:
            items = (response or {}).get(group)
            for item in items if isinstance(items, list) else []:
                if not (
                    isinstance(item, dict)
                    and isinstance(item.get("uri"), str)
                    and isinstance(item.get("name"), str)
                ):
                    continue
                key = opaque_key(item["uri"])
                self._found.pop(key, None)
                self._found[key] = (item["uri"], kind, item["name"])
                results.append(
                    {
                        "key": key,
                        "name": item["name"],
                        "sub": _artist_of(item),
                        "kind": kind,
                    }
                )
        while len(self._found) > SEARCH_REMEMBERED:
            del self._found[next(iter(self._found))]
        return {"query": query, "results": results}

    async def async_refresh(self) -> dict[str, Any]:
        """Fetch the library and return its view model."""
        model: dict[str, Any] = {tab: [] for tab in LIBRARY_TABS}
        entries = [
            entry
            for entry in self.hass.config_entries.async_entries(MUSIC_ASSISTANT_DOMAIN)
            if entry.state is ConfigEntryState.LOADED
        ]
        if not entries:
            return model
        uris: dict[str, tuple[str, str, str]] = {}
        for tab, queries in LIBRARY_TABS.items():
            for media_type, favourite in queries:
                for item in await self._async_query(
                    entries[0].entry_id, media_type, favourite
                ):
                    key = opaque_key(item["uri"])
                    if key in uris and any(i["key"] == key for i in model[tab]):
                        continue
                    uris[key] = (item["uri"], media_type, item["name"])
                    model[tab].append(
                        {"key": key, "name": item["name"], "kind": media_type}
                    )
            del model[tab][MUSIC_LIBRARY_LIMIT:]
        self._uris = uris
        return model

    async def _async_query(
        self, entry_id: str, media_type: str, favourite: bool
    ) -> list[dict[str, str]]:
        """Run one library query and return its usable items."""
        # Only the documented, required options are sent: an option one media
        # type rejects would otherwise empty that tab. Sorting happens here.
        data: dict[str, Any] = {
            "config_entry_id": entry_id,
            "media_type": media_type,
            "limit": MUSIC_LIBRARY_LIMIT,
        }
        if favourite:
            data["favorite"] = True
        try:
            response = await self.hass.services.async_call(
                MUSIC_ASSISTANT_DOMAIN,
                SERVICE_GET_LIBRARY,
                data,
                blocking=True,
                return_response=True,
            )
        except (HomeAssistantError, vol.Invalid) as err:
            _LOGGER.warning("Could not read the %s library: %s", media_type, err)
            return []
        items = (response or {}).get("items")
        usable = [
            {"uri": item["uri"], "name": item["name"]}
            for item in (items if isinstance(items, list) else [])
            if isinstance(item, dict)
            and isinstance(item.get("uri"), str)
            and isinstance(item.get("name"), str)
        ]
        _LOGGER.debug(
            "Music Assistant returned %s %s item(s)%s, %s usable",
            len(items) if isinstance(items, list) else 0,
            media_type,
            " (favourites)" if favourite else "",
            len(usable),
        )
        return sorted(usable, key=lambda item: item["name"].casefold())


async def async_handle_command(
    hass: HomeAssistant,
    entity_ids: list[str],
    library: MusicLibrary,
    command: dict[str, Any],
) -> CommandDone | None:
    """Validate a music intent against the panel's players and carry it out.

    Returns the name of the item that was started, for the panel to show.
    """
    entity_id = entity_for(hass, entity_ids, command.get("key"))
    if entity_id is None:
        raise CommandError("unknown_key")
    state = hass.states.get(entity_id)
    if state is None or state.state in (STATE_UNAVAILABLE, STATE_UNKNOWN):
        raise CommandError("unavailable")

    action = command.get("action")
    value = command.get("value")
    domain = MEDIA_PLAYER_DOMAIN
    data: dict[str, Any] = {ATTR_ENTITY_ID: entity_id}

    if action in SIMPLE_ACTIONS:
        service = SIMPLE_ACTIONS[action]
    elif action == ACTION_SET_VOLUME:
        if isinstance(value, bool) or not isinstance(value, (int, float)):
            raise CommandError("invalid_value")
        if not 0 <= value <= 100:
            raise CommandError("out_of_range")
        service, data[ATTR_MEDIA_VOLUME_LEVEL] = SERVICE_VOLUME_SET, value / 100
    elif action == ACTION_MUTE:
        if not isinstance(value, bool):
            raise CommandError("invalid_value")
        service, data[ATTR_MEDIA_VOLUME_MUTED] = SERVICE_VOLUME_MUTE, value
    elif action == ACTION_PLAY_ITEM:
        item = library.uri_for(value) if isinstance(value, str) else None
        if item is None:
            raise CommandError("unknown_item")
        uri, media_type, name = item
        _LOGGER.info("Playing %s %r (%s) on %s", media_type, name, uri, entity_id)
        # "replace" clears the queue and starts this item now. Left to its
        # default, Music Assistant may add the item behind what is playing.
        await hass.services.async_call(
            MUSIC_ASSISTANT_DOMAIN,
            SERVICE_PLAY_MEDIA,
            {
                ATTR_ENTITY_ID: entity_id,
                "media_id": uri,
                "media_type": media_type,
                "enqueue": "replace",
            },
            blocking=True,
        )
        library.requested[entity_id] = name
        return CommandDone(name)
    elif action in (ACTION_JOIN, ACTION_UNJOIN):
        # The value is the key of another of the panel's players: the one to
        # add to this player's group, or to take out of it.
        other = next(
            (
                eid
                for eid in entity_ids
                if eid != entity_id and player_key(hass, eid) == value
            ),
            None,
        )
        if not isinstance(value, str) or other is None:
            raise CommandError("unknown_key")
        other_state = hass.states.get(other)
        if other_state is None or other_state.state in (
            STATE_UNAVAILABLE,
            STATE_UNKNOWN,
        ):
            raise CommandError("unavailable")
        if action == ACTION_UNJOIN:
            # A group is not in step with anything, and the speakers a group
            # is made of cannot leave it.
            if _is_group(other_state) or other in own_speakers(hass, entity_id):
                raise CommandError("unsupported")
            service, data = SERVICE_UNJOIN, {ATTR_ENTITY_ID: other}
        else:
            # A player that already follows another is not a leader: the
            # newcomer joins the group's leader, which is listed first.
            leader = _leader(hass, state) or entity_id
            if leader == other or hass.states.get(leader) is None:
                leader = entity_id
            if other not in joinable(hass, leader, [other]):
                _LOGGER.info("%s cannot take %s into its group", leader, other)
                raise CommandError("unsupported")
            # Those already in step with the leader stay; the speakers a
            # group is made of are not named, they are part of it anyway.
            leader_state = hass.states.get(leader)
            own = own_speakers(hass, leader)
            group = [
                member
                for member in dict.fromkeys(
                    [
                        *_group_of(hass, leader_state),
                        *(
                            [entity_id, *_group_of(hass, state)]
                            if leader != entity_id
                            else []
                        ),
                    ]
                )
                if member != leader and member not in own
            ]
            service = SERVICE_JOIN
            data = {
                ATTR_ENTITY_ID: leader,
                ATTR_GROUP_MEMBERS: [*group, *([other] if other not in group else [])],
            }
    else:
        raise CommandError("unknown_action")

    if action in ("next", "previous"):
        # The panel no longer knows what is playing by name.
        library.requested.pop(entity_id, None)
    if action in (ACTION_JOIN, ACTION_UNJOIN):
        _LOGGER.info("Calling %s.%s with %s", domain, service, data)
    await hass.services.async_call(domain, service, data, blocking=True)
    return None
