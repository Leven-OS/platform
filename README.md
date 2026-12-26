# platform

Shared libraries and services without windows. It is the bottom layer and depends on no other repository of Leven OS.

| Folder | Contents |
|---|---|
| `cmake/` | common build recipes and the technical name |
| `services/` | system services, network, devices |
| `backup/` | backups |
| `calendar/` | calendar core |
| `language/` | keyboard, time and time zones |
| `math/` | calculator core |
| `programs/` | AppImage, `.deb` and Windows programs |
| `tests/` | stand-ins of system services |

A repository takes only the pieces it needs through `PLATFORM_CASTI`.

Part of [Leven OS](https://github.com/Leven-OS). GPL-3.0-or-later.
