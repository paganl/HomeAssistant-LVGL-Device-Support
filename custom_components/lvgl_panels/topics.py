"""MQTT topic helpers for the panel contract.

All topics live under a configurable base topic so the platform cannot collide
with other software on the same broker:

    <base>/panel/<id>/status|hello|config|cmd|ack|state/<page>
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
