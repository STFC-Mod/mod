# Personal Mod R8 - Mining Node Alerts

Unofficial Windows x64 release of the personal v2.0.0 fork. This is not an
official STFC-Mod release. ReleaseFast optimization is enabled, the live
development console is disabled, and matching symbols are supplied separately.
Python is not required for the mod DLL.

## Mining Indicators

| Ship status | Badge | Highlight |
| --- | --- | --- |
| Remaining node fits in protected cargo | SAFE | Normal |
| Over protected cargo | OPC | Steady orange |
| Confirmed depleted node | 0 Node | Green for 60 seconds, then flashing green |
| Confirmed depleted node and over protected cargo | 0 OPC | Flashing red immediately |

Before a ship is safe for the whole remaining node, the existing OPC countdown
remains visible. The depleted timer starts when the mod confirms an empty node,
not an inferred server timestamp. A confirmed warning survives the transition
to idle if the game drops its mining data. Moving the ship, changing the fleet,
or observing a non-empty node clears the warning and its timer.

Flashing updates use the existing one-second indicator cadence. They do not add
network polling or automatically recall a ship. The manual red Recall button
stays independent of the flash and uses the game's normal action confirmations.

## Settings

Keep existing personal settings. These existing options enable the indicators;
there are no new required TOML keys:

```toml
[ui]
highlight_opc_fleets = true
fleet_hud_opc_eta = true
fleet_hud_opc_recall = true
```

Update the existing section rather than adding a duplicate. The restart-only
`[patches] opcindicatorhooks` switch must also be enabled.

Website crew transfer uses the same individual token as uploads. Its
`[control] website_sync_target` must match the actual name of an existing
`[sync.targets.NAME]` table pointing to the website's public `/submit` URL.
The target name is a label; it need not be `alliance`. Keep your existing token.

## Install

1. Close the game and back up the current DLL.
2. Replace only `version.dll` in the folder used to launch that copy of the game.
3. Keep your existing TOML, tokens and runtime files. Bundled settings are blank
   examples, not replacements for a personal configuration.
4. Start the game and verify the mining indicators on your client.

Other personal features remain: finite paced hostile queue selection, website
battlelogs and crew transfer, the optional Insert overlay and browser companion,
Galaxy/Veil/Systems navigation, PM filtering, quick scans and observed ship buffs.
Custom mod loading and transition panels remain disabled.

## Validation And Rollback

The user tested the flashing development build in-game and confirmed it works.
The optimized no-console release is built separately. Offline tests cover the
60-second boundary, flash phases, timer retention/reset, ordinary OPC staying
steady, and Recall eligibility during an off phase, alongside the existing mod,
sync, IL2CPP and hook regression suites. Windows proxy exports, static CRT and
provenance are checked before packaging. These checks do not replace testing on
every game client or native Apple Silicon hardware.

Use only the optional symbols ZIP matching this DLL for crash investigation.
R7 remains available for rollback. The existing Mac preview is a separate build
and is not replaced by this Windows release.
