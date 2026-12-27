# STFC Community Mod

<p align="center">
  <img src="https://repository-images.githubusercontent.com/693298224/6a87716f-3dbb-48a5-80e0-709e0a1ad133" alt="STFC Community Mod">
</p>

A community mod for the desktop version of **Star Trek Fleet Command** on Windows and macOS.
It adds adjustable UI scaling, camera controls, keyboard shortcuts, cargo previews, and data sync.

## Personal Fork (Windows x64)

This branch keeps the upstream v2.0.0 features plus the personal hostile queue,
website sync and crew transfer, optional overlay, separate Galaxy/Veil views,
deployed-ship Systems list, manual OPC Recall buttons, and depleted-node alerts. Mod loading and
transition screens remain disabled.

[Download Personal Mod R8](https://github.com/punkindrublic02/stfc-mod/releases/tag/personal-r8-v2.0.0)
and read the [release/install notes](docs/personal-r8-release.md) or
[personal feature guide](docs/personal-build.md). Python is not required for the
DLL. Keep existing personal TOML settings and tokens when updating.

Mac users: the [personal Mac preview guide](docs/personal-macos.md) covers
Apple Silicon/Intel builds, the separate preview launcher and the optional
browser companion. Native Mac downloads remain test builds until checked in-game.

## Start here

| You want to | Read |
| --- | --- |
| Install or update the mod | [Install the mod](docs/INSTALL.md) |
| Change a setting | [Settings and file locations](docs/INSTALL.md#change-settings) |
| Find or change a shortcut | [Keyboard shortcuts](docs/KEYMAPPING.md) |
| See what the mod can do | [Features](docs/FEATURES.md) |
| Build or contribute code | [Contributing](CONTRIBUTING.md) |
| Example configuration files | [Example settings](docs/EXAMPLE_SETTINGS.md) |

Official upstream builds: [latest release](https://github.com/STFC-Mod/mod/releases/latest/).

For test builds, use the [release list](https://github.com/STFC-Mod/mod/releases/).

If a game update breaks the mod, check **#info** in the
[STFC Community Mod Discord](https://discord.gg/PrpHgs7Vjs) for hotfixes.

## Get help

- Use the [Discord server](https://discord.gg/PrpHgs7Vjs) for support.

- Include your operating system, game version, mod version, and the relevant lines from `community_patch.log`.

- The [installation guide](docs/INSTALL.md#fix-installation-problems) covers common problems.

## Project details

The project accepts [code contributions](CONTRIBUTING.md) and
[sponsorship](https://github.com/sponsors/netniV).

See the [changelog](CHANGELOG.md) for recorded releases.

The mod uses the [GPLv3 license](LICENSE). [Third-party notices](docs/THIRD_PARTY.md) and
[Windows DLL verification](docs/WINDOWS_DLL_PROVENANCE.md) have their own references.
There is no account-safety guarantee for features added outside this repository.
