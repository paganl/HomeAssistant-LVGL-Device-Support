"""Updates for panels that can replace their own program (Raspberry Pi).

The integration and the panel app are released together, under one version.
The hub brings every such panel to its own version: after the integration is
updated, each older panel is told which release to fetch from GitHub. The
panel downloads it, checks it against the checksum sent here, switches to it
and reports back with its hello; if the new version does not come back, the
panel returns to the one it had and says why.

ESP32 panels are updated by ESPHome and take no part in this.
"""

from __future__ import annotations

import asyncio
from datetime import timedelta
import json
import logging
import re
from typing import TYPE_CHECKING, Any

from aiohttp import ClientError
from awesomeversion import AwesomeVersion, AwesomeVersionException

from homeassistant.components import mqtt
from homeassistant.core import CALLBACK_TYPE, HomeAssistant, callback
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers import issue_registry as ir
from homeassistant.helpers.aiohttp_client import async_get_clientsession
from homeassistant.helpers.dispatcher import async_dispatcher_send
from homeassistant.helpers.event import async_track_time_interval
from homeassistant.loader import async_get_integration

from .const import (
    DOMAIN,
    RELEASE_DOWNLOAD_URL,
    SIGNAL_PANEL_UPDATED,
    UPDATE_AUTO_DELAY_SECONDS,
    UPDATE_CHECK_MINUTES,
    UPDATE_TIMEOUT_SECONDS,
)
from .models import Panel

if TYPE_CHECKING:
    from .hub import PanelHub

_LOGGER = logging.getLogger(__name__)

OTA_TARGET_PATTERN = re.compile(r"^[a-z0-9-]{1,64}$")
_CHECKSUM_LINE = re.compile(r"^([0-9a-f]{64})\s+\*?(\S+)$")
# What a panel can report, each with a message of its own. Anything else is
# shown as it came.
_KNOWN_ERRORS = ("download", "checksum", "health")


class NoReleaseError(HomeAssistantError):
    """The release for this version is not on GitHub (yet)."""


class PanelUpdater:
    """Keeps updatable panels at the integration's version."""

    def __init__(self, hass: HomeAssistant, hub: PanelHub) -> None:
        """Initialise the updater."""
        self.hass = hass
        self._hub = hub
        self.version: str | None = None
        self._checksums: dict[str, str] | None = None
        # Per panel: the version being installed and the outcome awaited.
        self._installing: dict[str, tuple[str, asyncio.Future[None]]] = {}
        # Panels the hub is about to update, or has tried to and failed.
        # A failed panel is left alone until Install is pressed or the
        # integration starts again, so that it cannot be updated in a loop.
        self._queued: set[str] = set()
        self._failed: set[str] = set()
        self._unsubscribe: CALLBACK_TYPE | None = None

    async def async_start(self) -> None:
        """Find the integration's own version and start checking panels."""
        integration = await async_get_integration(self.hass, DOMAIN)
        self.version = str(integration.version) if integration.version else None
        self._unsubscribe = async_track_time_interval(
            self.hass, self._handle_interval, timedelta(minutes=UPDATE_CHECK_MINUTES)
        )

    @callback
    def async_stop(self) -> None:
        """Stop checking and let go of any update that is under way."""
        if self._unsubscribe is not None:
            self._unsubscribe()
            self._unsubscribe = None
        for _version, outcome in self._installing.values():
            if not outcome.done():
                outcome.cancel()

    @property
    def release_url(self) -> str | None:
        """The page of the release panels are brought to."""
        if self.version is None:
            return None
        return f"{RELEASE_DOWNLOAD_URL.replace('/download', '/tag')}v{self.version}"

    def in_progress(self, panel_id: str) -> bool:
        """Return whether a panel is being updated."""
        return panel_id in self._installing

    def needs_update(self, panel: Panel) -> bool:
        """Return whether a panel can update itself and is behind the hub."""
        if panel.ota is None or self.version is None:
            return False
        try:
            return AwesomeVersion(panel.firmware) < AwesomeVersion(self.version)
        except AwesomeVersionException:
            return False

    # ---- Automatic updates ----------------------------------------------

    @callback
    def async_check(self, panel_id: str) -> None:
        """Update a panel by itself if it is online and behind."""
        panel = self._hub.panels.get(panel_id)
        if (
            panel is None
            or not panel.online
            or not self.needs_update(panel)
            or panel_id in self._installing
            or panel_id in self._queued
            or panel_id in self._failed
        ):
            return
        self._queued.add(panel_id)
        self._hub.entry.async_create_background_task(
            self.hass, self._async_auto_update(panel_id), f"{DOMAIN}_update_{panel_id}"
        )

    @callback
    def _handle_interval(self, _now: Any) -> None:
        """Look again, for a release that was not there the last time."""
        for panel_id in self._hub.panels:
            self.async_check(panel_id)

    async def _async_auto_update(self, panel_id: str) -> None:
        """Update one panel, a moment after it was seen to be behind."""
        try:
            await asyncio.sleep(UPDATE_AUTO_DELAY_SECONDS)
            await self.async_install(panel_id)
        except NoReleaseError as err:
            # Not a failure of the panel: the release may still be building.
            _LOGGER.info("Panel %s is not updated yet: %s", panel_id, err)
        except HomeAssistantError as err:
            _LOGGER.warning("Panel %s could not be updated: %s", panel_id, err)
        finally:
            self._queued.discard(panel_id)

    # ---- One update ------------------------------------------------------

    async def async_install(self, panel_id: str) -> None:
        """Bring a panel to the integration's version, and wait for it."""
        panel = self._hub.panels.get(panel_id)
        if panel is None or panel.ota is None or self.version is None:
            raise self._error("update_unsupported", panel_id)
        if not panel.online:
            raise self._error("update_offline", panel_id)
        if panel_id in self._installing:
            raise self._error("update_in_progress", panel_id)
        version = self.version
        # Taken before the first await, so that two requests cannot overlap.
        outcome: asyncio.Future[None] = self.hass.loop.create_future()
        self._installing[panel_id] = (version, outcome)
        self._changed(panel_id)
        try:
            name = f"lvgl-panel-{version}-{panel.ota}.tar.gz"
            checksum = (await self._async_checksums(version)).get(name)
            if checksum is None:
                raise self._error("update_no_build", panel_id, system=panel.ota)
            await mqtt.async_publish(
                self.hass,
                self._hub.topics.update(panel_id),
                json.dumps(
                    {
                        "version": version,
                        "url": f"{RELEASE_DOWNLOAD_URL}v{version}/{name}",
                        "sha256": checksum,
                    },
                    separators=(",", ":"),
                ),
                qos=1,
                retain=False,
            )
            try:
                async with asyncio.timeout(UPDATE_TIMEOUT_SECONDS):
                    await outcome
            except TimeoutError:
                raise self._error("update_timeout", panel_id) from None
        except NoReleaseError:
            raise
        except HomeAssistantError as err:
            self._failed.add(panel_id)
            ir.async_create_issue(
                self.hass,
                DOMAIN,
                f"update_failed_{panel_id}",
                is_fixable=False,
                severity=ir.IssueSeverity.WARNING,
                translation_key="update_failed",
                translation_placeholders={
                    "panel": panel_id,
                    "version": version,
                    "reason": str(err),
                },
            )
            raise
        else:
            self._failed.discard(panel_id)
            ir.async_delete_issue(self.hass, DOMAIN, f"update_failed_{panel_id}")
        finally:
            self._installing.pop(panel_id, None)
            self._changed(panel_id)

    @callback
    def async_hello(self, panel: Panel) -> None:
        """Take in a panel's hello: an update ends with it, or may start."""
        installing = self._installing.get(panel.panel_id)
        if installing is not None:
            version, outcome = installing
            if panel.firmware == version and not outcome.done():
                outcome.set_result(None)
            return
        if not self.needs_update(panel):
            ir.async_delete_issue(self.hass, DOMAIN, f"update_failed_{panel.panel_id}")
        self.async_check(panel.panel_id)

    @callback
    def async_failed(self, panel_id: str, version: str, error: str) -> None:
        """Take in a panel's report that an update did not work."""
        installing = self._installing.get(panel_id)
        if installing is None or installing[0] != version or installing[1].done():
            return
        key = f"update_{error}" if error in _KNOWN_ERRORS else "update_failed"
        installing[1].set_exception(self._error(key, panel_id, reason=error))

    @callback
    def async_forget(self, panel_id: str) -> None:
        """Drop what is kept about a panel that was removed."""
        self._failed.discard(panel_id)
        ir.async_delete_issue(self.hass, DOMAIN, f"update_failed_{panel_id}")

    async def _async_checksums(self, version: str) -> dict[str, str]:
        """Fetch the checksum of each build in a release, once."""
        if self._checksums is not None:
            return self._checksums
        url = f"{RELEASE_DOWNLOAD_URL}v{version}/SHA256SUMS"
        session = async_get_clientsession(self.hass)
        try:
            async with asyncio.timeout(30):
                response = await session.get(url)
                if response.status == 404:
                    raise NoReleaseError(
                        translation_domain=DOMAIN,
                        translation_key="update_no_release",
                        translation_placeholders={"version": version},
                    )
                response.raise_for_status()
                text = await response.text()
        except (ClientError, TimeoutError) as err:
            raise NoReleaseError(
                translation_domain=DOMAIN,
                translation_key="update_unreachable",
                translation_placeholders={"version": version},
            ) from err
        checksums = {}
        for line in text.splitlines():
            if match := _CHECKSUM_LINE.match(line.strip()):
                checksums[match.group(2)] = match.group(1)
        self._checksums = checksums
        return checksums

    def _error(
        self, key: str, panel_id: str, **placeholders: str
    ) -> HomeAssistantError:
        """Build a translated error about one panel."""
        return HomeAssistantError(
            translation_domain=DOMAIN,
            translation_key=key,
            translation_placeholders={
                "panel": panel_id,
                "version": self.version or "",
                **placeholders,
            },
        )

    @callback
    def _changed(self, panel_id: str) -> None:
        """Let the panel's entities show the new state."""
        async_dispatcher_send(self.hass, SIGNAL_PANEL_UPDATED.format(panel_id))
