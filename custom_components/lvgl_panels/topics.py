"""MQTT topic helpers for the panel contract.

All topics live under a configurable base topic so the platform cannot collide
with other software on the same broker:

    <base>/panel/<id>/status|hello|config|cmd|ack|state/<page>|update|update_state|screen|screen/set
    <base>/shared/...
"""

from __future__ import annotations

from dataclasses import dataclass


@dataclass(frozen=True, slots=True)
class Topics:
    """Builds topics for one base topic."""

    base: str

    @property
    def hello_filter(self) -> str:
        """Subscription filter for panel announcements."""
        return f"{self.base}/panel/+/hello"

    @property
    def status_filter(self) -> str:
        """Subscription filter for panel availability."""
        return f"{self.base}/panel/+/status"

    @property
    def cmd_filter(self) -> str:
        """Subscription filter for panel commands."""
        return f"{self.base}/panel/+/cmd"

    @property
    def update_state_filter(self) -> str:
        """Subscription filter for what panels report about their updates."""
        return f"{self.base}/panel/+/update_state"

    @property
    def screen_filter(self) -> str:
        """Subscription filter for whether each panel's screen is on."""
        return f"{self.base}/panel/+/screen"

    def screen_set(self, panel_id: str) -> str:
        """Topic that turns a panel's screen on or off. Not retained."""
        return f"{self.base}/panel/{panel_id}/screen/set"

    def update(self, panel_id: str) -> str:
        """Topic that tells a panel which release to install. Not retained."""
        return f"{self.base}/panel/{panel_id}/update"

    def state(self, panel_id: str, page: str) -> str:
        """Retained view-model topic for one page of a panel."""
        return f"{self.base}/panel/{panel_id}/state/{page}"

    def shared_player(self, player_key: str) -> str:
        """Retained state topic for one media player, shared by all panels."""
        return f"{self.base}/shared/media/{player_key}/state"

    @property
    def shared_library(self) -> str:
        """Retained topic for the music library, shared by all panels."""
        return f"{self.base}/shared/media/library"

    def shared_room(self, room_key: str) -> str:
        """Retained topic for one room's lights, shared by all panels."""
        return f"{self.base}/shared/lights/{room_key}/state"

    @property
    def shared_energy_today(self) -> str:
        """Retained topic for today's energy totals, shared by all panels."""
        return f"{self.base}/shared/energy/today"

    @property
    def shared_energy_live(self) -> str:
        """Retained topic for live power, shared by all panels."""
        return f"{self.base}/shared/energy/live"

    @property
    def shared_car(self) -> str:
        """Retained topic for the car, shared by all panels."""
        return f"{self.base}/shared/ev/state"

    @property
    def shared_winder(self) -> str:
        """Retained topic for the watch winder, shared by all panels."""
        return f"{self.base}/shared/winder/state"

    @property
    def shared_weather(self) -> str:
        """Retained topic for the weather, shared by all panels."""
        return f"{self.base}/shared/weather"

    def search(self, panel_id: str) -> str:
        """Topic for a panel's search results. Not retained."""
        return f"{self.base}/panel/{panel_id}/search"

    def notify(self, panel_id: str) -> str:
        """Topic for notifications to a panel. Not retained."""
        return f"{self.base}/panel/{panel_id}/notify"

    def ack(self, panel_id: str) -> str:
        """Command result topic for a panel."""
        return f"{self.base}/panel/{panel_id}/ack"

    def config(self, panel_id: str) -> str:
        """Retained config topic for a panel."""
        return f"{self.base}/panel/{panel_id}/config"

    def panel_id_from(self, topic: str) -> str | None:
        """Return the panel ID segment of a per-panel topic."""
        prefix = f"{self.base}/panel/"
        if not topic.startswith(prefix):
            return None
        parts = topic[len(prefix) :].split("/")
        return parts[0] if len(parts) >= 2 and parts[0] else None
