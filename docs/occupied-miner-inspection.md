# Occupied mining-node inspection

The complete inspection cycle is implemented:

**Mining-node information -> occupying ship loot -> ship strength -> original mining-node information.**

The contributor reported the cycle complete and ready for review on November 30,
2026. This is a user-reported live result; it is separate from the automated build
and fixture results below.

## Behavior

ActionView captures the original node's POI ID and galaxy/system/instance before
selecting the occupying player fleet. The native target rewards controller shows
loot. The second press hides rewards to expose ship strength; the third resolves
and selects the original live node POI. Restoration is confirmed only when that
node's native mining viewer is visible again.

Only numeric identities and navigation address survive a frame. Hidden pooled
viewers and battle-context pointers are never restoration sources. An unrelated
selection, navigation change or changed displayed fleet cancels inspection state.
Binding waits are bounded to two seconds, and a failed restore is logged without
pretending success or silently toggling back to loot. The next cycle reads the
current occupant afresh.

The existing Scan, MineClicked and OnEngageButtonClicked paths are unchanged.
Saved inspection identities are never supplied to attack or course-setting calls.
The cycle itself does not invoke Scan or change navigation sections.

## Validation and provenance

The implementation and regression fixtures are unchanged from tested commit
`fb508b9e3a64a19378ea074969f3f602f7e46c12` on the inspection test branch.

[Windows validation](https://github.com/MorbidKittyLabs/Run17-builds/actions/runs/46022115033)
succeeded for the full Windows x64 release DLL, occupied-node identity/state
regressions, checked navigation bindings, existing IL2CPP helpers, and installer
payload/installation/rollback checks. The built package was checked against its
hash manifest and embedded DLL provenance. No macOS validation is claimed.

The fixture tests cover 64-bit IDs, unrelated/replacement selection, system and
instance changes, binding deadlines, signature drift, null results and managed
invocation exceptions. They do not establish that every edge case was exercised
in live gameplay. The contributor's subsequent completion report confirms the
intended full cycle; no additional live-test matrix is inferred from that report.

## Earlier show_info_pending feedback

The original extract referenced `show_info_pending`, an existing file-local
cargo-display retry counter in this PR's `main` base,
`8b7013e4643e85b4fe08e849d5f211d594b88c8e`:

- Declaration: `mods/src/patches/parts/hotkeys.cc:76`.
- Delayed native rewards display: the loop starting at line 1234 in that base.
- A value of 5 means up to five eligible update attempts, not five seconds.
- The counter predates this contribution and appears in initial public commit
  `875c617ea993509b16ec83962f961bb55fbb5eda` (2023-02-22).

Neither its original declaration nor its original handler was missing from that
base; they were unchanged upstream code. The extract did omit binding definitions,
which were subsequently supplied. The completed occupied-node handler now owns a
bounded wait for the matching selected target and no longer references the old
cargo counter. The pre-existing upstream counter and its other callers remain
unchanged. The earlier GetId64 wrapper is removed because the completed handler
uses its checked Int64 binding directly.

## 1.2.x integration

This implementation targets the existing PR base on main. It does not claim to be
a completed port to the 1.2.x architecture. On the dev revision previously
inspected (`abae1d5353b89a44b2b2598da2ddf19c7ac63c9c`), cargo state had moved to
`src/mod/features/fleet_actions.cc` as `show_cargo_frames`, with
ToggleTargetCargo/ShowPendingTargetCargo; the old hotkey global was absent.

netniV's November 30 feedback about avoiding new methods and using the 1.2.x
coding style remains relevant to integration review. The supplied CanSelectPoi
and SelectPoi wrappers invoke existing native game methods; they do not introduce
new methods into the game. Their expression through 1.2.x binding conventions can
be adjusted during that review. No duplicate legacy cargo global is proposed.
