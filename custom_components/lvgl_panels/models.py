"""Data models for the LVGL Panels integration."""

from __future__ import annotations

from dataclasses import asdict, dataclass, field
from typing import Any


@dataclass(slots=True)
class Panel:
    """A panel known to the hub, as described by its hello message."""

    panel_id: str
    contract: int
    hardware: str
    firmware: str
    screen: tuple[int, int]
    pages: list[str] = field(default_factory=list)
    languages: list[str] = field(default_factory=list)
    # The build the panel takes when it can update itself, else None.
    ota: str | None = None
    # Set from Home Assistant, and kept: the brightness in percent, or None
    # while it follows day and night; and which idle screen shows.
    brightness: int | None = None
    saver: str = "auto"
    online: bool = False
    # Whether the screen is on, as the panel last said.
    screen_on: bool = True

    def as_dict(self) -> dict[str, Any]:
        """Return a JSON-serialisable dict for storage."""
        data = asdict(self)
        data["screen"] = list(self.screen)
        data.pop("online")
        data.pop("screen_on")
        return data

    @classmethod
    def from_dict(cls, data: dict[str, Any]) -> Panel:
        """Restore a panel from storage."""
        return cls(
            panel_id=data["panel_id"],
            contract=data["contract"],
            hardware=data["hardware"],
            firmware=data["firmware"],
            screen=(data["screen"][0], data["screen"][1]),
            pages=list(data.get("pages", [])),
            languages=list(data.get("languages", [])),
            ota=data.get("ota"),
            brightness=data.get("brightness"),
            saver=data.get("saver", "auto"),
        )
