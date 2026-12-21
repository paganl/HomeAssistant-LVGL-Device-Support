"""Tests for updating panels that can replace their own program."""

from __future__ import annotations

import asyncio
import json
from unittest.mock import patch

import pytest
from pytest_homeassistant_custom_component.common import (
    MockConfigEntry,
    async_fire_mqtt_message,
)

from custom_components.lvgl_panels.const import DOMAIN, RELEASE_DOWNLOAD_URL
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers import entity_registry as er, issue_registry as ir

PANEL = "pi-abc123"
SYSTEM = "linux-arm64-bookworm"
CHECKSUM = "ab" * 32
UPDATE_TOPIC = f"lvgl/panel/{PANEL}/update"
HELLO = {
    "contract": 1,
    "hw": "raspberry-pi",
    "fw": "0.0.1",
    "screen": [800, 480],
    "pages": ["climate"],
    "languages": ["en", "nl"],
    "config_rev": None,
    "ota": SYSTEM,
}


@pytest.fixture(autouse=True)
def no_delay():
    """Update a panel as soon as it is seen to be behind."""
    with patch("custom_components.lvgl_panels.updates.UPDATE_AUTO_DELAY_SECONDS", 0):
        yield


async def _setup(hass: HomeAssistant, entry: MockConfigEntry):
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    await hass.async_block_till_done()
    return entry.runtime_data


def _release(aioclient_mock, version: str, systems=(SYSTEM,), status: int = 200):
    text = "".join(
        f"{CHECKSUM}  lvgl-panel-{version}-{system}.tar.gz\n" for system in systems
    )
    aioclient_mock.get(
        f"{RELEASE_DOWNLOAD_URL}v{version}/SHA256SUMS", text=text, status=status
    )


async def _hello(hass: HomeAssistant, **changes) -> None:
    async_fire_mqtt_message(
        hass, f"lvgl/panel/{PANEL}/hello", json.dumps(HELLO | changes)
    )
    await hass.async_block_till_done()


def _requests(mqtt_mock) -> list[dict]:
    return [
        json.loads(call.args[1])
        for call in mqtt_mock.async_publish.call_args_list
        if call.args[0] == UPDATE_TOPIC
    ]


async def _settle(hass: HomeAssistant, hub) -> None:
    """Let an update that was started run until it waits for the panel."""
    for _ in range(50):
        await asyncio.sleep(0)
        await hass.async_block_till_done()
        if PANEL not in hub.updater._queued:  # noqa: SLF001
            return


async def _started(hass: HomeAssistant, hub, mqtt_mock) -> None:
    """Let an update run until the panel has been told what to install."""
    for _ in range(50):
        await asyncio.sleep(0)
        await hass.async_block_till_done()
        if _requests(mqtt_mock):
            return
    raise AssertionError("the panel was not told to update")


def _entity_id(hass: HomeAssistant) -> str | None:
    return er.async_get(hass).async_get_entity_id("update", DOMAIN, f"{PANEL}_update")


async def test_panel_follows_the_integration(
    hass: HomeAssistant, mqtt_mock, config_entry, aioclient_mock
) -> None:
    """An older panel is told to fetch the integration's version by itself."""
    hub = await _setup(hass, config_entry)
    version = hub.updater.version
    _release(aioclient_mock, version)

    await _hello(hass)
    await _started(hass, hub, mqtt_mock)

    name = f"lvgl-panel-{version}-{SYSTEM}.tar.gz"
    assert _requests(mqtt_mock) == [
        {
            "version": version,
            "url": f"{RELEASE_DOWNLOAD_URL}v{version}/{name}",
            "sha256": CHECKSUM,
        }
    ]
    state = hass.states.get(_entity_id(hass))
    assert state.state == "on"
    assert state.attributes["installed_version"] == "0.0.1"
    assert state.attributes["latest_version"] == version
    assert state.attributes["in_progress"] is True

    # The panel comes back on the new version.
    await _hello(hass, fw=version)
    await _settle(hass, hub)
    state = hass.states.get(_entity_id(hass))
    assert state.state == "off"
    assert state.attributes["in_progress"] is False
    assert len(_requests(mqtt_mock)) == 1
    assert not ir.async_get(hass).issues


async def test_only_updatable_panels_have_an_update(
    hass: HomeAssistant, mqtt_mock, config_entry, aioclient_mock
) -> None:
    """A panel that does not name a build is left to its own updater."""
    hub = await _setup(hass, config_entry)
    _release(aioclient_mock, hub.updater.version)

    await _hello(hass, ota=None)
    await _settle(hass, hub)
    assert _entity_id(hass) is None
    assert _requests(mqtt_mock) == []

    # After the installer has run on the panel, it names one.
    await _hello(hass)
    await _started(hass, hub, mqtt_mock)
    assert _entity_id(hass) is not None


async def test_newer_panel_is_left_alone(
    hass: HomeAssistant, mqtt_mock, config_entry, aioclient_mock
) -> None:
    """A panel is never taken back to an older version."""
    hub = await _setup(hass, config_entry)
    _release(aioclient_mock, hub.updater.version)

    await _hello(hass, fw="99.0.0")
    await _settle(hass, hub)
    assert _requests(mqtt_mock) == []
    assert hass.states.get(_entity_id(hass)).state == "off"


async def test_failure_is_reported_and_not_repeated(
    hass: HomeAssistant, mqtt_mock, config_entry, aioclient_mock
) -> None:
    """A panel that went back to its old version is not updated in a loop."""
    hub = await _setup(hass, config_entry)
    version = hub.updater.version
    _release(aioclient_mock, version)
    await _hello(hass)
    await _started(hass, hub, mqtt_mock)

    # The old version starts again and says what happened.
    await _hello(hass)
    async_fire_mqtt_message(
        hass,
        f"lvgl/panel/{PANEL}/update_state",
        json.dumps({"state": "failed", "version": version, "error": "health"}),
    )
    await _settle(hass, hub)

    issue = ir.async_get(hass).async_get_issue(DOMAIN, f"update_failed_{PANEL}")
    assert issue is not None
    assert issue.translation_placeholders["version"] == version
    assert hass.states.get(_entity_id(hass)).attributes["in_progress"] is False

    await _hello(hass)
    await _settle(hass, hub)
    assert len(_requests(mqtt_mock)) == 1

    # Install tries again, and success clears the report.
    task = hass.async_create_task(
        hass.services.async_call(
            "update", "install", {"entity_id": _entity_id(hass)}, blocking=True
        )
    )
    for _ in range(50):
        await asyncio.sleep(0)
        if len(_requests(mqtt_mock)) == 2:
            break
    assert len(_requests(mqtt_mock)) == 2
    await _hello(hass, fw=version)
    await task
    assert ir.async_get(hass).async_get_issue(DOMAIN, f"update_failed_{PANEL}") is None


async def test_report_for_another_version_is_ignored(
    hass: HomeAssistant, mqtt_mock, config_entry, aioclient_mock
) -> None:
    """An old failure a panel repeats when it starts does not end an update."""
    hub = await _setup(hass, config_entry)
    _release(aioclient_mock, hub.updater.version)
    await _hello(hass)
    await _started(hass, hub, mqtt_mock)

    for payload in (
        json.dumps({"state": "failed", "version": "0.0.2", "error": "health"}),
        "not json",
    ):
        async_fire_mqtt_message(hass, f"lvgl/panel/{PANEL}/update_state", payload)
    await hass.async_block_till_done()
    assert hub.updater.in_progress(PANEL)
    assert not ir.async_get(hass).issues


async def test_release_not_published_yet(
    hass: HomeAssistant, mqtt_mock, config_entry, aioclient_mock
) -> None:
    """Without a release the panel waits, and is tried again later."""
    hub = await _setup(hass, config_entry)
    version = hub.updater.version
    _release(aioclient_mock, version, status=404)
    await _hello(hass)
    await _settle(hass, hub)
    assert _requests(mqtt_mock) == []
    assert not ir.async_get(hass).issues

    aioclient_mock.clear_requests()
    _release(aioclient_mock, version)
    hub.updater._handle_interval(None)  # noqa: SLF001
    await _started(hass, hub, mqtt_mock)


async def test_no_build_for_the_panels_system(
    hass: HomeAssistant, mqtt_mock, config_entry, aioclient_mock
) -> None:
    """A release without a build for the panel's system is reported."""
    hub = await _setup(hass, config_entry)
    _release(aioclient_mock, hub.updater.version, systems=("linux-arm64-trixie",))
    await _hello(hass)
    await _settle(hass, hub)
    assert _requests(mqtt_mock) == []
    issue = ir.async_get(hass).async_get_issue(DOMAIN, f"update_failed_{PANEL}")
    assert SYSTEM in issue.translation_placeholders["reason"]

    with pytest.raises(HomeAssistantError) as raised:
        await hub.updater.async_install(PANEL)
    assert raised.value.translation_key == "update_no_build"
    assert raised.value.translation_placeholders["system"] == SYSTEM


async def test_panel_that_never_comes_back(
    hass: HomeAssistant, mqtt_mock, config_entry, aioclient_mock
) -> None:
    """An update that gets no answer ends, and is reported."""
    hub = await _setup(hass, config_entry)
    _release(aioclient_mock, hub.updater.version)
    with patch("custom_components.lvgl_panels.updates.UPDATE_TIMEOUT_SECONDS", 0):
        await _hello(hass)
        await _settle(hass, hub)
    assert not hub.updater.in_progress(PANEL)
    assert ir.async_get(hass).async_get_issue(DOMAIN, f"update_failed_{PANEL}")


async def test_offline_panel_cannot_be_installed(
    hass: HomeAssistant, mqtt_mock, config_entry, aioclient_mock
) -> None:
    """Install on a panel that is offline says so."""
    hub = await _setup(hass, config_entry)
    _release(aioclient_mock, hub.updater.version, status=404)
    await _hello(hass)
    await _settle(hass, hub)
    async_fire_mqtt_message(hass, f"lvgl/panel/{PANEL}/status", "offline")
    await hass.async_block_till_done()

    with pytest.raises(HomeAssistantError):
        await hass.services.async_call(
            "update", "install", {"entity_id": _entity_id(hass)}, blocking=True
        )
    assert _requests(mqtt_mock) == []


async def test_removed_panel_takes_its_report_along(
    hass: HomeAssistant, mqtt_mock, config_entry, aioclient_mock
) -> None:
    """Forgetting a panel removes the report about its failed update."""
    hub = await _setup(hass, config_entry)
    _release(aioclient_mock, hub.updater.version, systems=())
    await _hello(hass)
    await _settle(hass, hub)
    assert ir.async_get(hass).issues
    await hub.async_forget_panel(PANEL)
    assert not ir.async_get(hass).issues
