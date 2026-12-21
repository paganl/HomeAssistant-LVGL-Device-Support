"""The playback watchdog: moves a player on when a track fails.

Music Assistant skips an item it cannot load, but a stream that breaks off
part-way, or a speaker that gives up, leaves the player stopped with the rest
of its queue unplayed. The watchdog notices a player that stops by itself
while its queue has more to play, and starts the next item.

It only listens to state changes the hub already receives, and asks Music
Assistant for the queue only after such a stop. It leaves a stop alone when:

- a panel sent a command to that player just before;
- the stop came from an action in Home Assistant (a dashboard, an automation
  or a voice command), which Home Assistant marks on the state;
- the player was paused, was turned off, or its queue has nothing left.

After a few skips in a row it stops trying, since by then it is the provider
or the connection that fails, not one track. A speaker that becomes
unreachable is another matter: nothing is skipped, and it is reported if it
stays away.
"""

from __future__ import annotations

from collections.abc import Awaitable, Callable
import logging
from time import monotonic
from typing import Any

import voluptuous as vol

from homeassistant.components.media_player import (
    ATTR_MEDIA_DURATION,
    ATTR_MEDIA_POSITION,
    ATTR_MEDIA_POSITION_UPDATED_AT,
    ATTR_MEDIA_TITLE,
    DOMAIN as MEDIA_PLAYER_DOMAIN,
)
from homeassistant.const import (
    ATTR_ENTITY_ID,
    SERVICE_MEDIA_NEXT_TRACK,
    STATE_BUFFERING,
    STATE_OFF,
    STATE_PAUSED,
    STATE_PLAYING,
    STATE_STANDBY,
    STATE_UNAVAILABLE,
    STATE_UNKNOWN,
)
from homeassistant.core import CALLBACK_TYPE, Event, HomeAssistant, State, callback
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers.event import async_call_later
from homeassistant.util import dt as dt_util

from ..const import (
    MUSIC_ASSISTANT_DOMAIN,
    WATCHDOG_COMMAND_GRACE_SECONDS,
    WATCHDOG_MAX_SKIPS,
    WATCHDOG_SETTLE_SECONDS,
    WATCHDOG_UNAVAILABLE_SECONDS,
    WATCHDOG_WINDOW_SECONDS,
)

_LOGGER = logging.getLogger(__name__)

SERVICE_GET_QUEUE = "get_queue"
ATTR_ACTIVE_QUEUE = "active_queue"
# A track that stops this close to its end has simply finished.
END_MARGIN_SECONDS = 8
# A group and its speakers share one queue and stop together: within this
# time, only the first of them moves the queue on.
QUEUE_SHARED_SECONDS = 2

# Codes the panel translates itself, so each panel shows its own language.
TRACK_SKIPPED = "music_track_skipped"
PLAYBACK_STOPPED = "music_stopped"
PLAYER_UNAVAILABLE = "music_player_unavailable"
LEFT_GROUP = "music_left_group"

_PLAYING = (STATE_PLAYING, STATE_BUFFERING)
_GONE = (STATE_UNAVAILABLE, STATE_UNKNOWN)
# States a player only reaches on purpose, or that are not a stop at all.
_NOT_A_FAILURE = (*_PLAYING, STATE_PAUSED, STATE_OFF, STATE_STANDBY, *_GONE)

type Report = Callable[[str, str, str | None], Awaitable[None]]


def _by_home_assistant(state: State) -> bool:
    """Return whether a state came from an action taken in Home Assistant.

    Home Assistant marks a state with the user who caused it, or with the
    automation or script that did. A state a player reports by itself has
    neither.
    """
    return state.context.user_id is not None or state.context.parent_id is not None


def _failed_title(state: State) -> str | None:
    """Return the title of the track that was cut short, or None.

    A track that stopped near its end played through: what failed then is
    whatever should have followed, and its name is not known here.
    """
    attrs = state.attributes
    title = attrs.get(ATTR_MEDIA_TITLE)
    duration = attrs.get(ATTR_MEDIA_DURATION)
    position = attrs.get(ATTR_MEDIA_POSITION)
    updated_at = attrs.get(ATTR_MEDIA_POSITION_UPDATED_AT)
    if not isinstance(title, str) or not title:
        return None
    if not isinstance(duration, (int, float)) or duration <= 0:
        return title
    if not isinstance(position, (int, float)):
        return title
    elapsed = float(position)
    if updated_at is not None:
        try:
            elapsed += (dt_util.utcnow() - updated_at).total_seconds()
        except TypeError:
            return title
    return None if elapsed >= duration - END_MARGIN_SECONDS else title


class PlaybackWatchdog:
    """Skips a failed track, and reports what it did."""

    def __init__(self, hass: HomeAssistant, report: Report) -> None:
        """Initialise the watchdog.

        `report` is called with a player's entity ID, a code and the title
        of a track or None, for the hub to tell the panels that offer it.
        """
        self.hass = hass
        self._report = report
        self.enabled = True
        self._commands: dict[str, float] = {}
        self._skips: dict[str, list[float]] = {}
        self._queue_skips: dict[str, float] = {}
        self._pending: dict[str, CALLBACK_TYPE] = {}

    @callback
    def note_command(self, entity_id: str) -> None:
        """Remember that a panel just worked this player."""
        self._commands[entity_id] = monotonic()

    @callback
    def stop(self) -> None:
        """Drop every check that is still waiting."""
        for cancel in self._pending.values():
            cancel()
        self._pending.clear()

    @callback
    def handle(self, event: Event[Any]) -> None:
        """Look at a change of a player's state."""
        old: State | None = event.data.get("old_state")
        new: State | None = event.data.get("new_state")
        if old is None or new is None:
            return
        entity_id = new.entity_id
        if new.state in (*_PLAYING, STATE_PAUSED) and (
            cancel := self._pending.pop(entity_id, None)
        ):
            # It came back, or carried on, by itself.
            cancel()
        if not self.enabled or old.state not in _PLAYING:
            return
        if new.state in _GONE:
            self._wait(entity_id, WATCHDOG_UNAVAILABLE_SECONDS, self._check_gone)
            return
        if new.state in _NOT_A_FAILURE or _by_home_assistant(new):
            return
        if (
            monotonic() - self._commands.get(entity_id, float("-inf"))
            < WATCHDOG_COMMAND_GRACE_SECONDS
        ):
            return
        title = _failed_title(old)
        self._wait(
            entity_id,
            WATCHDOG_SETTLE_SECONDS,
            lambda eid: self._check_stopped(eid, title),
        )

    @callback
    def _wait(
        self,
        entity_id: str,
        seconds: float,
        check: Callable[[str], Awaitable[None]],
    ) -> None:
        """Check a player again in a moment, once."""
        if cancel := self._pending.pop(entity_id, None):
            cancel()

        async def run(_now: Any) -> None:
            self._pending.pop(entity_id, None)
            await check(entity_id)

        self._pending[entity_id] = async_call_later(self.hass, seconds, run)

    async def _check_gone(self, entity_id: str) -> None:
        """Report a speaker that is still unreachable."""
        state = self.hass.states.get(entity_id)
        if state is None or state.state in _GONE:
            _LOGGER.warning("%s became unreachable while playing", entity_id)
            await self._report(entity_id, PLAYER_UNAVAILABLE, None)

    async def _next_item(self, entity_id: str) -> tuple[str | None, bool]:
        """Return the player's queue ID, and whether more is waiting in it."""
        try:
            response = await self.hass.services.async_call(
                MUSIC_ASSISTANT_DOMAIN,
                SERVICE_GET_QUEUE,
                {ATTR_ENTITY_ID: entity_id},
                blocking=True,
                return_response=True,
            )
        except (HomeAssistantError, vol.Invalid, KeyError) as err:
            # No queue, or not a Music Assistant player: nothing to move on.
            _LOGGER.debug("No queue to read for %s: %s", entity_id, err)
            return None, False
        queue = (response or {}).get(entity_id)
        if not isinstance(queue, dict):
            return None, False
        queue_id = queue.get("queue_id")
        return (
            queue_id if isinstance(queue_id, str) else None,
            isinstance(queue.get("next_item"), dict),
        )

    async def _check_stopped(self, entity_id: str, title: str | None) -> None:
        """Move a player on if it is still stopped with more to play."""
        state = self.hass.states.get(entity_id)
        if state is None or state.state in _NOT_A_FAILURE:
            return
        queue_id, more = await self._next_item(entity_id)
        if not more:
            return
        now = monotonic()
        # Several players can share one queue: a group and its speakers.
        key = queue_id or entity_id
        if now - self._queue_skips.get(key, float("-inf")) < QUEUE_SHARED_SECONDS:
            return
        skips = [
            at
            for at in self._skips.get(entity_id, [])
            if now - at < WATCHDOG_WINDOW_SECONDS
        ]
        if len(skips) >= WATCHDOG_MAX_SKIPS:
            _LOGGER.warning(
                "%s stopped again after %s skips in a row; leaving it stopped",
                entity_id,
                len(skips),
            )
            self._skips.pop(entity_id, None)
            await self._report(entity_id, PLAYBACK_STOPPED, None)
            return
        skips.append(now)
        self._skips[entity_id] = skips
        self._queue_skips[key] = now
        _LOGGER.warning(
            "%s stopped with more in its queue%s; starting the next item",
            entity_id,
            f" (during {title!r})" if title else "",
        )
        try:
            await self.hass.services.async_call(
                MEDIA_PLAYER_DOMAIN,
                SERVICE_MEDIA_NEXT_TRACK,
                {ATTR_ENTITY_ID: entity_id},
                blocking=True,
            )
        except (HomeAssistantError, vol.Invalid) as err:
            _LOGGER.warning("Could not move %s on: %s", entity_id, err)
            await self._report(entity_id, PLAYBACK_STOPPED, None)
            return
        await self._report(entity_id, TRACK_SKIPPED, title)
