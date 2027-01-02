# Features

<p align="center">
  <img src="https://repository-images.githubusercontent.com/693298224/6a87716f-3dbb-48a5-80e0-709e0a1ad133" alt="STFC Community Mod">
</p>

The mod adds controls and display options to the desktop game.
Change them in `community_patch_settings.toml`; the
[English example](configuration/example_community_patch_settings_en.toml) lists the settings and defaults.
See [installation](INSTALL.md#change-settings) for file locations and [keyboard shortcuts](KEYMAPPING.md) for controls.

Features depend on the game client. A client update can break a hook until the mod is updated.

## Display and camera

| Area | Controls |
| --- | --- |
| UI scale | Adjust the main interface, object viewers, and system-view ship models separately. |
| System zoom | Set the maximum range, entry zoom, keyboard speed, and five presets. Save a preset or the current zoom as the default. |
| Camera movement | Pan with configurable keys and set momentum falloff. Keyboard panning can be disabled. The camera can also stop following a selected target, so you can pan away from it. |
| Station interior | Zoom further out inside the station. `graphics.interior_zoom_scale` multiplies the native distance; `1.0` keeps it. |
| Plain system background | Replace the stars, nebulas and clouds behind a system with black and a large, faint mod logo, so that ships, planets and labels are easier to see. Off by default; turn on **Plain system background** in **Settings → Mod Settings**, or set `plain_system_background = true` in `[graphics]`. |
| Haven | Extend camera range while keeping road surfaces above the ground. `graphics.haven_zoom = 0.0` uses the native range. |
| Haven winter theme | Cover the Haven in snow, with frozen water, Christmas trees, falling snowflakes and a snowstorm over locked ground. Set `graphics.use_haven_winter_theme = true`; only you see it. The mod paints the snow on buildings and roads itself while the Haven loads, which can keep the loading screen a few seconds longer. |
| Fleet labels | Choose native, expanded, compact, or zoom-threshold detail separately for player and non-player fleets. Show the shortcut for selecting each of your ships in place of its dock letter in System View. |
| Orbit menus | Replace the buttons in a bottom corner with one that opens a ring. The mod logo on the left opens shortcuts, including Alliance, Inbox, instant warp auto-confirm and the Kir'Shara attack queue, which is green while on and maroon while off. The button on the right opens the Galaxy, System, Exterior, Interior and Haven views, and Home shows your station in its system. Click anywhere else to close it. The game's buttons stay until you finish the opening tutorial. On by default; turn off **Left orbit menu** or **Right orbit menu** in **Settings → Mod Settings** to get the game's buttons back. |
| Window and cursor | Resize the game window freely on Windows and control whether the game replaces the system cursor. |
| Mod version | In **Settings → General**, copy the version with **Copy**. The mod logo beside it opens a popup about the mod, with links to Discord and GitHub, the Discord helpers and the contributors. |
| Save changes to TOML | In **Settings → Mod Settings**, turn this on to save future edits to the active profile. The switch is off by default and saves its own position. Earlier temporary changes last for the session. Editing the timer key in TOML takes precedence on reload. |
| Save now | Below that switch, **Save** writes the changes made this session to the active profile once, including those made with shortcuts, and leaves the switch as it is. The row shows how many changes are unsaved. |
| Mirror space timer | Show the earliest remaining ship countdown in the viewed Mirror system, below Help All, Engage and Claim. Switch **Mirror Space timer** on in **Settings → Mod Settings**, or set `mirror_space_timer = true` in `[graphics]`. The timer is off by default. In-game changes last for the session unless **Save changes to TOML** is on. |
| Anomaly timer | Show the remaining time in a Galactic Anomaly system. Disabled by default. |

`fr_scale` scales system-view backdrop renderables.
The code reads `transition_time`, `system_pan_momentum`, and `borderless_fullscreen`, but does not currently apply them.
F11 does not toggle borderless mode in this build.

## Keyboard controls

- Choose mod hotkeys or the game's native hotkeys. Remap actions, including alternatives for the same action.
- Open screens, select chat tabs, and focus a search field by shortcut.
- Select ships 1 through 8. Configure the double-tap interval that locates a selected ship.
- Use context-sensitive attack, warp, recall, repair, cancel, and cargo actions. The primary action also joins a wave
  defense from its course or viewer card.
- Clear text focus with Escape and control whether Escape opens the exit prompt, including an optional double press.

Extended shortcuts add controls such as cargo toggles and zoom-preset saving.
Features that are not complete yet need `[control].enable_experimental = true`: keeping the camera free when selecting a
target, and the occupied-node mining preview with its shortcut.
The [shortcut reference](KEYMAPPING.md) lists the defaults.

## Combat, cargo, and fleets

| Area | Behavior |
| --- | --- |
| Kir'Shara queue | Start with queuing enabled, add targets, clear the queue, or toggle it. Requires ownership of the artifact. |
| Kir'Shara fixes | Keep a queue moving when its target vanishes mid-course or the watchdog prunes it, and keep it from being cleared when moving another ship briefly misreports the fleet's position. `control.kirshara_fixes = false` turns all three off. |
| Instant warp | Show the confirmation, use regular warp, or jump automatically. Ship-name filters can override the choice. |
| Target previews | Show cargo by target type, toggle cargo view, and close viewers with Escape. Locate and recall can remain enabled while previews are open. |
| Cargo numbers | Choose decimal places for abbreviated totals. Supported Windows clients can skip the count-up animation. |
| Mining protection | Highlight your deployed ships when their cargo exceeds protected capacity. The mining HUD shows an estimate, `SAFE` when the remaining node fits, or `OPC` after exceeding protection. Configure highlighting and estimates separately under `[ui]`. |
| Ship assignment | Select adjacent ships with arrow keys, double-click to assign, and pin named ships while preserving sort order. Shift+click a ship tile to pin or unpin it; only the `pinned_ships` line of the settings file changes. |
| Officer sorting | Restore **Below Deck Ability** in roster and assignment screens. |
| Ship power | Show out-of-dock power while a ship is docked. |
| Swap Ship | See each ship's equipped Forbidden Tech on the left and Chaos Tech on the right. Turn on **Technology indicator backgrounds** for more contrast. |
| Forbidden Tech | The selected item shows the ship it is equipped on, including ships without a dock. |
| Confirmations | Skip the confirmation for Forbidden Tech upgrades, the Alliance contribution max-level warning, and the U.S.S. Excelsior's Decloaking Deflector. Each is off by default. |

## Rewards and interface

- Skip chest reveals, open bulk gift claims, and leave the section after the supported gift-collection flow.
- Extend Alliance donations and supported tagged chest-purchase sliders.
- Limit Daily Goals **Claim All** to selected Federation, Klingon, or Romulan goals. Its toggle can start enabled each session.
  `ui.daily_bulk_claim_factions` lists the factions; blank means all three, and `none` by itself excludes all of them. Other dailies stay eligible.
- Hide Galaxy or Veil Chat, and player titles under chat names. Set supported HUD buttons to automatic, always shown, or always hidden.
- Open alliance side chat once per login, once the station and chat have finished loading, and set side chat's
  starting width. Both are off by default.
- Hide the alliance broadcast button in side chat. This is on by default; full-screen chat keeps the button.
- Turn on streamer mode to hide the system name, most of your player ID and the names of bookmarks shared in chat, and
  to keep side chat closed on login. Each has its own `ui.streamer_` setting, on by default. Streamer mode itself is off
  until you turn it on or start the game with `-streamer`.
- Hide **Exchange All** in the artifact-shards popup while retaining single exchanges.
- List avatars, frames, and player titles marked new first on the avatar selection screen. This is off by default.
- Sort the faction store's reputation popup: Federation, Klingon and Romulan, then factions still in progress in tab
  order, then completed ones by name.
- Restore the native **Research** actions on Alliance Games Store items, and refresh the store's currencies and
  visible offers after it reloads them.

The supported HUD buttons are Field Training, Missions, Outposts, and Q Trials.
Other options show the newest Haven help-history entries first, limit ads to the first popup each session, and confirm Discovery prompts.

## Banners and audio

- Hide selected banner types or use the global banner switch.
- Choose which banners to send to your desktop under **Mod Settings → Notifications → Windows Notifications** or
  **Mac Notifications**. On Mac, allow notifications for the game when prompted and check for banners while the game
  is in the background.
- Play optional victory, defeat, and Armada sounds on Windows and macOS.
- Play an optional sound for new private messages from unmuted senders. Set `[audio].alert_private_message` to a cue such as `ping`.
- Suppress named audio events, or use `All` to block named events that start or resume audio.
- Log audio event names to help build a suppression list.

If a notification's text binding is unavailable, unresolved placeholders remain visible and the mod logs a warning.
The log retains five previous sessions as `.log.1` through `.log.5`.

## Loading screens

Replace the login background with the embedded artwork or a custom image.
Adjust logo scale and show rotating mod tips.
Transitions can reuse the artwork or use a black background with logos.

## Data sync

Sync selected data to STFC Data, Spock's Club, Next Spock's Club, or custom endpoints.
Each target has its own options and access token.

| Category | Data |
| --- | --- |
| Progress | Research, buffs, traits, jobs, and missions |
| Assets | Buildings, inventory, resources, officers, ships, Forbidden Tech, and slots |
| Haven | Owned building pieces and map buildings, with status and position. Maps identified as another player's are ignored. |
| Battles | Up to 300 recent battle journals per session |
| Fleets | Live fleet state: each state change with cargo, mining and timers, and the server's view of deployed fleets. Every change is sent, not just the latest; up to 300 per session. Off unless a target sets `fleets`. |
| Store | Faction store offers: favor level prices, requirements and remaining purchases. Off unless a target sets `store_offers`. |
| Store bundles | Sync store bundles for the refining and alliance tournament store categories: costs, requirements, contents, remaining purchases and validity times. Off unless a target sets `store_bundles`. |
| Store orders | Sync the results of refining store purchases (`refining_materials` and `refining_ship_parts`), one record per order, including each order of a bulk purchase: the bundle, what was paid and what each chest granted. Up to 300 recent orders per session; orders not yet delivered when a new session starts are dropped. A request that got no answer is retried, so a record can arrive more than once. It carries no order id: a repeat is identical, and `bid` and `at` together recognise it. An order is only recorded when the store's bundles were received in the same session. Off unless a target sets `store_orders`. |
| Alliance | Sync the player's own alliance league and level (two numbers; no alliance id, name or members). Off unless a target sets `alliance`. |
| Territories | Territories your own alliance holds or is taking over: the systems they cover, tier, weekly takeover windows and the last takeover window the game reported. Nothing about other alliances, and no scores. A territory your alliance no longer holds is reported as lost, and so is every territory when you leave or change alliance (a profile that lists no alliance at login removes nothing). Read from the responses of the Territory Capture screens, so it fills in as the game sends them. Off unless a target sets `territories`. |
| Events | The live events the game lists (schedule, category, Events-screen folder, unlock cost, milestone or rank rewards) and your own progress in each: score, registration, claimable and claimed milestones, and your own rank in ranked events. For alliance and server events the score is the group's total. No other players' ranks. Progress is sent at most once a minute. Also each event's texts (name, label, description, scoring tables and folder name) and the contents of the reward chests the events name. The texts are what the game itself has loaded, in the client's language. Off unless a target sets `events`. |
| Profile | Your own level, XP, Power and Haven unlock. Other players' records are never sent. Off unless a target sets `profile`. |
| Mission requirements | Acceptance requirements of the mission specs the client receives (login, active missions, and systems you enter). Off unless a target sets `mission_requirements`. |

Failed uploads retry with the latest observed values.
Target changes apply on reload and trigger a fresh snapshot.
Battle journals replay after a restart or login only to targets that have not acknowledged them; each target's last 600 acknowledged journals are kept in `community_patch_battlelogs.json`, and deleting it replays everything at the next login. A target whose token changes but whose URL stays the same keeps its record.
Proxy, certificate verification, name-cache, and diagnostic options are in the settings example.

## Battle log files

Save every new battle as a file on your computer, for battle log viewers and your own tools. No sync target is needed.
Turn it on under **Mod Settings > Exports**, or with `battlelogs = true` under `[local_export]`. It is off by default.

- **Battle logs to keep** is 5,000 unless you change it. Once there are more, each new battle deletes the oldest, two at most, so a lowered limit takes effect gradually. Zero keeps all of them.
- **Saved battle logs** shows how many there are, and the space and days of battles the limit amounts to. Its button opens the folder.
- **Export folder** is the parent folder, `exports` beside the settings file unless you choose another. The mod creates subfolders in it: each account's battle logs go to `<account>/battles`.

At login, recent battles that are not saved yet are downloaded from the game server, up to 300.
The mod only ever deletes battle logs it saved itself, which `saved_by_mod.txt` in the same folder lists. Battle logs you put there yourself are not counted or deleted, and without that list nothing is.
The [file format](BATTLE_LOG_FORMAT.md) is not the one sync targets receive.

## Compatibility switches

During an in-process game restart, including one initiated by the server, the mod pauses its frame work and
shortcuts while the game continues updating. Pending UI actions and session-owned UI references are cleared.
Mod frame work resumes after the game has left login and section changes have settled for three seconds.
The log records these steps under `[Reload]`, warns once if readiness takes over a minute, and records the first
system or galaxy view reached afterward. These guards reduce interference during reload; they do not repair a
failed game connection or asset download.

`[patches]` keys disable hook groups in every build. Changes require a restart.
Use them to isolate a broken hook or a conflict with another mod.
Normal feature settings remain separate and can change during play.
