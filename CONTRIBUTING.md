# Contribute to STFC Community Mod

Send pull requests to **`dev`**.
Use **Zig 0.16.0 or 0.17.0** and run commands from the repository root. `build.zig.zon` names 0.16.0, which version managers such as anyzig pick by default.
Zig downloads dependencies and checks the hashes in `build.zig.zon`. No submodules or XMake installation are needed.

## Build for your platform

Start with a clone:

```sh
git clone https://github.com/STFC-Mod/mod.git stfc-mod
cd stfc-mod
```

### macOS

Install Xcode and its command-line tools. Then build the mod, loader, and Swift launcher:

```sh
zig build -Dtarget=aarch64-macos.14.6
zig build launcher -Dtarget=aarch64-macos.14.6
```

For Intel, replace `aarch64` with `x86_64`.
Both targets require macOS 14.6 or later. `macos_min` in `zig/ctx.zig` holds that version for the build.
The Swift launcher and app assets require a macOS host with Xcode.
The C++ mod and loader can be cross-compiled with a supplied SDK.

To package a universal app and disk image on macOS:

```sh
scripts/package-mac-app.sh release
scripts/create-mac-dmg.sh "zig-out/universal/release/STFC Community Mod.app"
```

`scripts/assemble-mac-app.sh` builds the signed bundle from per-architecture install prefixes.
The packaging script, the development helper, and CI all package through it.

To build only the universal mod and loader, on any host with a macOS SDK:

```sh
zig build macos-universal -Doptimize=ReleaseFast
```

The development helper builds one architecture and runs, debugs, or lists crash reports:

```sh
scripts/mac-build-test-debug.sh build -m debug
scripts/mac-build-test-debug.sh debug -m releasedbg
```

### Windows

For a pinned MSVC and Windows SDK, supply the archive URL through `STFC_WINDOWS_TOOLCHAIN_URL`:

```sh
zig build fetch-toolchains
zig build -Dtarget=x86_64-windows-msvc -Doptimize=ReleaseFast
python3 scripts/verify-windows-binary.py
```

On Windows, an x64 Visual Studio developer shell can supply the installed SDK when no cached SDK is available.
This fallback uses the local installation rather than the manifest pin.
For cross-compilation, provision the [SDK archive](#provision-sdks) first.

To package the installer, with the .NET SDK on Windows:

```sh
zig build install installer-actions -Dtarget=x86_64-windows-msvc -Doptimize=ReleaseFast
dotnet build src/installer/windows -c Release -o zig-out/installer
```

It uses [WiX](https://docs.firegiant.com/wix/) 7, and building it accepts the
[WiX maintenance fee terms](https://docs.firegiant.com/wix/osmf/). `scripts/test-windows-installer.ps1` installs and removes the
result with a made-up game folder; it runs in CI only, since it would remove an installed mod.

### Build outputs

| Output | Location |
| --- | --- |
| Windows proxy DLL | `zig-out/bin/version.dll` |
| Windows installer | `zig-out/installer/en-US/stfc-community-mod-installer.msi` |
| macOS loader | `zig-out/bin/stfc-community-mod-loader` |
| macOS dylib | `zig-out/lib/libstfc-community-mod.dylib` |
| Swift launcher app | `zig-out/macOSLauncher.app` |
| Generated protobuf code and embedded images | `.zig-cache` |

On Windows, copy `version.dll` beside the game's `prime.exe`.
See [installation](docs/INSTALL.md) for the full procedure.
To reset build outputs, remove `.zig-cache` and `zig-out`. Keep `.cache/toolchain` to reuse the SDKs.

## Choose build options

The default developer build is `ReleaseFast` with debug symbols (`releasedbg`). Use `-Doptimize=Debug` for an
unoptimized debug build. Production packages also pass `-Dstrip=true`.
Windows release builds enable link-time optimization. Disable it with `-Dlto=false`.
The Swift launcher compiles as one module and links after the native archives are ready.
Zig reads the first eight characters of Git HEAD into the mod's build version. Beta/dev versions
(`VERSION_PATCH != 0`) include this SHA in the startup log; stable versions keep the plain version number.
Source archives without Git use the value in `src/mod/version.h`, which CI can stamp before packaging.
macOS `ReleaseFast` builds batch feature sources to share header parsing; sync sources compile separately.
A batch is one translation unit, so it is also the only build that catches two features with the same file-scope name.
Zig does not support Mach-O LTO, so macOS builds use ordinary optimized compilation.

| Option | Effect |
| --- | --- |
| `-Dstrip=true` | Strip debug symbols for a production package. |
| `-Dmoddbg=true` | Define `_MODDBG`: enable debug logging by default, disable sync request timeouts, and add diagnostics. |
| `-Dbg_image=<file>` | Replace the embedded loading image. |
| `-Duse_original_bg=true` | Keep the game's loading background. |
| `-Dmacos-sdk=<path>` | Use an explicit macOS SDK. |
| `-Dtest-optimize=<mode>` | Override the test fixtures' `Debug` default; dependencies still use `-Doptimize`. |

`[patches]` switches work in every build.
For library-only checks, use `zig build il2cpp`, `zig build unity`, or `zig build mods` with the required target.
Dependency build steps are `dep-spud`, `dep-protobuf`, `dep-net`, and `dep-spdlog`.

## Run checks before submitting

Format changed code and check whitespace:

```sh
zig build fmt
git diff --check
```

`fmt` requires `clang-format` on `PATH`.
It formats C++ under `src` and `tests`, plus the Zig build files. It skips Objective-C++ `.mm` files.

In VS Code, install the workspace-recommended Zig and clangd extensions. Workspace settings enable
formatting on save for C++ and Zig, using `.clang-format` and `zig fmt` respectively.
Use **Tasks: Run Task → Format project** to run `zig build fmt` across the project.
The task requires `zig` and `clang-format` on `PATH`; Objective-C++ format on save is disabled.

Choose the relevant native tests:

| Command | Coverage |
| --- | --- |
| `zig build test-il2cpp` | Typed bindings, keyboard snapshots, GC handles, and Unity instance tracking |
| `zig build test-mod` | Settings parsing and reload, shortcuts, text helpers, English example settings, and the action queue decisions |
| `zig build test-sync` | Wire fixtures, retries, removals, target changes, session isolation, and concurrent updates |
| `zig build test-spud` | x64 trampoline relocation, including RIP-relative instructions before a call |
| `zig build test-launcher` | Real rsync deltas, corrupt patches, missing inputs, and output errors on Linux or macOS; 7z extraction fixtures on macOS |

These tests need no game or platform SDK, so they all run on Linux; CI runs them there and on both macOS
architectures. Tests must run on a matching operating system and architecture.
To compile Windows tests without running them:

```sh
zig build mods build-tests -Dtarget=x86_64-windows-msvc
```

Before submitting core mod changes, also run the relevant platform build.
For feature changes on macOS, build `ReleaseFast` so feature batching checks for clashing names:

```sh
zig build mods -Dtarget=aarch64-macos.14.6 -Doptimize=ReleaseFast
```

`test-toolchains` checks SDK provisioning and the Mach-O archive extractor. `test-codegen` checks protobuf message
selection.
`test-deps` checks dependency behavior and networking.
For a local HTTPS fixture, pass its URL and CA file:

```sh
zig build test-deps -- https://localhost:port/ /path/to/ca.pem
```

The endpoint must return `zig-network-ok`.
Compilation and fake-runtime tests do not verify native hook fit or behavior in the running game.

## Provision SDKs

`zig/toolchains.zon` records archive versions, URLs, environment overrides, and SHA-256 hashes.
The Windows archive is pinned by hash. Its temporary download URL is not committed.
Instead of a URL, you can supply a local ZIP:

```sh
zig build fetch-toolchains -Dtoolchain-archive=/path/to/windows-toolchain.zip
```

The ZIP must contain:

```text
msvc/include
msvc/lib/x64
winsdk/include       # including cppwinrt
winsdk/lib/ucrt/x64
winsdk/lib/um/x64
```

The fetcher keeps library PDBs and skips compiler executables.
On case-sensitive filesystems, it adds aliases for SDK headers and library names.
It verifies the archive before replacing a completed extraction.
A changed manifest, extractor version, or archive hash invalidates the completion stamp.

For macOS, SDK lookup tries an explicit `-Dmacos-sdk` path, the cache, then native `xcrun`.
To fetch an SDK archive, first fill in its version, URL, and hash in `zig/toolchains.zon`.
`STFC_MACOS_SDK_URL` overrides the URL.

```sh
zig build fetch-toolchains -Dtoolchains=macos_sdk
zig build fetch-toolchains -Dtoolchains=windows_msvc,macos_sdk
```

Use a `.tar.gz` archive with one top-level `MacOSX.sdk` directory. This preserves framework symlinks.

## Change code

Read [AGENTS.md](AGENTS.md) for the source map and project rules.
The [IL2CPP reference](docs/IL2CPP.md) covers bindings, calls, hooks, and managed object lifetimes.

Keep each feature's hooks, shortcuts, and state in its domain file under `src/mod/features/`.
Game bindings belong in `src/mod/game/`; reusable IL2CPP and Unity code belongs in the libraries.
Preserve client enum catalogs, including unused IDs needed for future work.

Settings and defaults live in `config.h` and `Config::Read`.
Update the English example when changing a user-facing setting.
Shortcut definitions live in `src/mod/shortcuts.def`; feature files retain dispatch order and context checks.

### Update the contributors list

The mod's popup on the General settings page lists contributors, those with the most merged pull requests first. With the
[GitHub CLI](https://cli.github.com/) signed in, refresh `src/mod/settings/contributors.h` before a release:

```sh
python3 scripts/update-contributors.py
```

The Discord helpers are listed by hand in `src/mod/settings/discord_helpers.h`.

### Repair bindings after a game update

Dump the new client with the [STFC-Mod Il2CppDumper fork](https://github.com/STFC-Mod/Il2CppDumper), which needs the
.NET 10 SDK. Its README covers the build and the macOS steps. Keep `dump.cs` and the `il2cpp.h` written beside it
together, then compare the dump with the previous one:

```sh
python3 scripts/check-il2cpp-dump.py check /path/to/new/dump.cs --old /path/to/old/dump.cs
python3 scripts/check-il2cpp-dump.py diff /path/to/old/dump.cs /path/to/new/dump.cs
```

The script finds missing classes, members, and hook targets, plus static and arity changes.
It follows signature-checked hook lookups and `HasField`/`HasProperty` checks, including through a local
`using Alias = Binding::Class;`.
It uses text matching. Runtime type checks and in-game validation remain necessary.

The protobuf schemas in `src/mod/game/proto` are written by hand, and a wrong field type decodes silently as 0 or a
garbled value. To check them, set `[config] dump_proto_schemas = true` and start the game. The mod writes the
client's own schemas to `community_patch_proto_schemas.binpb`. Then compare:

```sh
zig build check-proto -Dgame-schemas=/path/to/community_patch_proto_schemas.binpb
```

It fails on any field whose type or cardinality differs from the client's, and lists renamed and missing fields.
The client's build strips members Google.Protobuf's reflection needs, so each schema's initializer throws after the
mod has read its bytes; the log reports those once per class and the game does not use them.

### Data sync ownership

| File | Owns |
| --- | --- |
| `sync/sync.cc` | Game hooks and the raw response queue |
| `sync/records.cc` | Canonical records from game responses |
| `sync/state.cc` | Comparisons, removals, and per-target acknowledgements |
| `sync/upload.cc` | Sessions, the record store, target workers, and HTTP delivery |
| `sync/battlelogs.cc` | Battle-journal fetching |
| `sync/journal.cc` | Protobuf battle journals rebuilt in the JSON journal shape |
| `sync/fleets.cc` | Client fleet records: slot polling, state changes, snapshots, and late re-reads, on the game thread |

Payload construction and HTTP run outside the store lock.
Session generations prevent old responses and acknowledgements from changing a new login.
Each target advances its cursor only after a 2xx response. Failures retry after one second, with exponential backoff up to one minute.

The first full list establishes `X-PRIME-SYNC: 2`; retries retain it.
A delta before that list cannot claim a full baseline.
Removal records account for uploads that may have committed before a timeout.
After 1,024 unacknowledged new entities, delivery waits for an acknowledgement before introducing more.
Their latest values remain available. Version counters skip unchanged streams, and snapshots share record payloads.

Ordinary categories retain observed state even while disabled, so a new target can receive a baseline.
Battle fetching is opt-in. Each target acknowledges the session's 300 recent journals independently, and the mod remembers each target's last 600 acknowledged journals across sessions in `community_patch_battlelogs.json` (named after the `-ccm` profile when one is used). A journal replays after a restart or login only to targets that have not acknowledged it, and the game server is asked for one only while some target with `battlelogs` lacks it. A target whose URL changes starts over; one whose token changes but whose URL stays the same keeps its record. Deleting the file replays everything at the next login. A file written by a newer mod version is left untouched and ignored, so an older mod replays at each login until the file is removed.
Client fleet changes are a journal too: every state change is its own entry, delivered in order and never merged with a later one. A fleet snapshot entry is sent as a first sync.
The raw response queue holds 256 entries and drops the oldest on overflow.
Sync tests use controlled delivery results. They do not contact community services.

### Add a protobuf message

The build generates C++ for the entry-point messages in `zig/deps/protobuf_roots.txt` and their transitive field types.
Add a fully qualified message name there when a new consumer needs it. Nested messages and map entries are included automatically.
If its schema is not already compiled, add its `.pb.cc` file to the source selection in `zig/protobuf.zig`.
The complete source schemas and their enum catalogs remain in `src/mod/game/proto/`.
Sync messages the game does not declare, such as `MyDeployedFleetsResponse`, live in `stfc.sync.proto` so regenerating the game schemas keeps them.

The selector copies retained message descriptors without changing their fields, options, or wire numbers.
Run `zig build test-codegen test-sync` after changing selection or schemas.

## Update dependencies and build identity

[Third-party dependencies](docs/THIRD_PARTY.md) lists pins, licenses, and source provenance.
To update a fetched dependency, replace `NAME` and `IMMUTABLE_URL` with its package name and archive URL:

```sh
zig fetch --save=NAME IMMUTABLE_URL
```

Review source and configuration changes, then build supported targets.
macOS uses Apple's system libcurl; Windows builds pinned curl with Schannel. Neither builds OpenSSL.
Librsync uses checked-in configuration files. Normal builds need no Perl or CMake.

Windows builds take their identity from `-Dstfc_source_state_id`, `-Dstfc_base_commit`, `-Dstfc_build_invocation_id`
and `-Dstfc_build_channel`, as in `-Dstfc_build_channel=local`.
Values accept 1 to 160 ASCII letters, digits, or `._:+/-`.
They form the `stfc-identity-v1` marker in the DLL version resource, which CI checks with `scripts/verify-windows-binary.py --identity`.
Keep CI artifact names compatible with the upstream Windows attestation and macOS release jobs.
See [Windows DLL verification](docs/WINDOWS_DLL_PROVENANCE.md) and [launcher version generation](docs/VERSION_SUBSTITUTION.md).
