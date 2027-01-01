# Optional Haven cosmetics

The winter theme uses textures and models from `haven.pak`. If you use the standard Haven, you can skip this download. Roads and zoom work independently of the theme.

## Enable the winter theme

1. Download `haven.pak` from the same GitHub release as the mod. For a test build, extract it from the **haven-cosmetics** artifact of the same CI run.
2. Close the game and put the file beside your mod settings. Windows profiles can also share a copy in the game working directory. A compatible profile copy takes priority. The default macOS settings directory is `~/Library/Preferences/com.stfcmod.startrekpatch/`.
3. Start the game and enable **Haven winter theme** in Mod Settings, or set `use_haven_winter_theme = true` under `[graphics]`.

The mod checks the pack the first time you enter Haven with the theme enabled. It reads individual assets as needed and caches them until you exit. If the file is absent, outdated or truncated, you get the standard Haven. Your preference stays saved. Replace the pack and restart the game to try again.

## Build and verification

Run `zig build install` to generate `zig-out/bin/haven.pak`. The build collects DDS textures, PNG images and mesh files from `assets/haven_*/`. Filenames must be unique. Custom builds need their own matching pack. Additional themes still need their own rendering code.

The compiled index fixes file sizes and offsets. CRC32 checks detect accidental damage when reading each asset. Use files from a trusted build. Run `zig build test-mod` to check the packaged winter assets against the originals and exercise invalid files.
