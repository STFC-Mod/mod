//! First-party code: the IL2CPP and Unity libraries, the mod, its platform entry points, and the macOS loader.
const std = @import("std");
const compat = @import("compat.zig");
const Ctx = @import("ctx.zig").Ctx;
const Lib = @import("ctx.zig").Lib;
const Options = @import("ctx.zig").Options;
const OptimizeMode = @import("ctx.zig").OptimizeMode;
const macos_min = @import("ctx.zig").macos_min;
const globFiles = @import("ctx.zig").globFiles;
const hostTool = @import("ctx.zig").hostTool;
const deps = @import("deps.zig");

/// Runtime bindings: metadata lookup, typed calls, strings, GC handles and detours. Also exposes Unity's
/// libil2cpp headers.
pub fn il2cpp(ctx: *const Ctx, spud: Lib) Lib {
    const b = ctx.b;
    var lib: Lib = .{
        .dependencies = ctx.libs(&.{spud}),
        .include_dirs = ctx.dirs(&.{ b.path("src/libs/il2cpp/include"), b.path("third_party/libil2cpp") }),
        // il2cpp/api.h asks the linker for GameAssembly.lib on Windows.
        .lib_dirs = if (ctx.isWindows()) ctx.dirs(&.{b.path("src/libs/il2cpp")}) else &.{},
    };
    const module = ctx.createModule(true);
    lib.includeInto(module);
    // hook.h builds on SPUD's detours.
    spud.includeInto(module);
    module.addCSourceFiles(.{
        .root = b.path("src/libs/il2cpp"),
        .files = &.{ "src/api.cc", "src/hook.cc", "src/il2cpp.cc", "src/scan.cc" },
        .flags = ctx.cxxFlags("c++23", &.{}),
    });
    const artifact = ctx.staticLib("il2cpp", module);
    b.step("il2cpp", "Build the IL2CPP integration static library").dependOn(&b.addInstallArtifact(artifact, .{}).step);
    lib.artifact = artifact;
    return lib;
}

/// Unity engine bindings over il2cpp: core types, UI, input and instance tracking. Knows nothing about the game.
pub fn unity(ctx: *const Ctx, runtime: Lib, spud: Lib) Lib {
    const b = ctx.b;
    var lib: Lib = .{ .include_dirs = ctx.dirs(&.{b.path("src/libs/unity/include")}) };
    const module = ctx.createModule(true);
    lib.includeInto(module);
    runtime.includeInto(module);
    spud.includeInto(module);
    module.addCSourceFiles(.{
        .root = b.path("src/libs/unity"),
        .files = &.{ "src/input.cc", "src/tracker.cc" },
        .flags = ctx.cxxFlags("c++23", &.{}),
    });
    const artifact = ctx.staticLib("unity", module);
    b.step("unity", "Build the Unity bindings static library").dependOn(&b.addInstallArtifact(artifact, .{}).step);
    lib.artifact = artifact;
    return lib;
}

/// The `mods` static library and the binary the game loads: version.dll on Windows, the injected dylib and its
/// loader on macOS. `libs` is everything the mod compiles against.
pub fn add(ctx: *const Ctx, libs: []const Lib, haven: HavenPack) void {
    const b = ctx.b;
    const flags = ctx.cxxFlags("c++23", &.{
        "-fms-extensions",
        "-Wno-invalid-offsetof",
        "-Wno-deprecated-literal-operator",
        "-Wno-unused-command-line-argument",
    });

    // The mod compiles against dependency headers only. Libraries link at the final binary, so the mod's
    // translation units compile alongside its dependencies instead of after them.
    const module = ctx.createModule(true);
    module.addIncludePath(b.path("src/mod"));
    if (commitHash(b)) |hash| module.addCMacro("VERSION_COMMIT_HASH", b.fmt("\"{s}\"", .{hash}));
    if (ctx.options.moddbg) module.addCMacro("_MODDBG", "1");
    if (ctx.options.use_original_bg) module.addCMacro("_USE_ORIGINAL_BG", "1");
    for (libs) |lib| lib.includeInto(module);
    module.addIncludePath(haven.include_dir);
    b.getInstallStep().dependOn(&b.addInstallBinFile(haven.file, "haven.pak").step);
    embedImages(ctx, module);
    embedTranslations(ctx, module);
    addModSources(ctx, module, flags);
    const mods = ctx.staticLib("mods", module);
    const mods_step = b.step("mods", "Build the core mod static library");
    mods_step.dependOn(&b.addInstallArtifact(mods, .{}).step);
    for (libs) |lib| lib.addBuildDependencies(mods_step);

    const entry = ctx.createModule(true);
    entry.addIncludePath(b.path("src/mod"));
    entry.linkLibrary(mods);
    for (libs) |lib| lib.linkInto(entry);
    const entry_root = b.path(if (ctx.isWindows()) "src/platform/windows" else "src/platform/macos/dylib");
    entry.addCSourceFiles(.{
        .root = entry_root,
        .files = globFiles(b, entry_root, "", &.{".cc"}, &.{}),
        .flags = flags,
    });
    const library = b.addLibrary(.{
        .name = if (ctx.isWindows()) "version" else "stfc-community-mod",
        .linkage = .dynamic,
        .root_module = entry,
    });
    ctx.applyCompile(library);
    if (ctx.isWindows()) {
        // version.dll proxies the system DLL: the .def forwards its exports, the .rc carries the build identity.
        library.win32_module_definition = b.path("src/platform/windows/version.def");
        entry.addIncludePath(b.path("src/platform/windows"));
        entry.addWin32ResourceFile(.{
            .file = b.path("src/platform/windows/version.rc"),
            .flags = identityDefines(ctx),
            .include_paths = &.{ b.path("src/mod"), b.path("src/platform/windows") },
        });
        inline for (.{ "shell32", "user32", "ole32", "oleaut32" }) |lib| entry.linkSystemLibrary(lib, .{});
    }
    b.installArtifact(library);
    if (ctx.isMacos()) addLoader(ctx, flags);
}

/// Resolve HEAD on every configuration, including detached CI checkouts and worktrees. Without Git,
/// version.h retains its stamped value (or the empty default for source archives).
fn commitHash(b: *std.Build) ?[]const u8 {
    compat.poisonCache(b);
    var exit_code: u8 = 0;
    const output = b.runAllowFail(&.{ "git", "-C", compat.pathFromRoot(b, ""), "rev-parse", "--verify", "HEAD" }, &exit_code, .ignore) catch
        return null;
    const hash = std.mem.trim(u8, output, " \r\n\t");
    if (hash.len < 8 or hash.len > 64) return null;
    for (hash) |char| if (!std.ascii.isHex(char)) return null;
    return hash[0..8];
}

fn addModSources(ctx: *const Ctx, module: *std.Build.Module, flags: []const []const u8) void {
    const b = ctx.b;
    const root = b.path("src/mod");
    if (ctx.isMacos() and ctx.optimize == OptimizeMode.ReleaseFast) {
        // Release builds on macOS spend most of their time parsing game headers. Batches of four features share
        // that work; the heavy sync units stay separate so they keep compiling in parallel.
        //
        // A batch is one translation unit, so names in the anonymous namespaces of its four files must not clash.
        // Batches follow file order: adding, renaming or merging a feature regroups them. This configuration is
        // the only one that catches a clash, so check feature changes with a macOS ReleaseFast build.
        ctx.addCxxBatches(module, "features", root, globFiles(b, root, "features", &.{".cc"}, &.{}), flags);
        const rest = globFiles(b, root, "", &.{".cc"}, &.{ "features/", "haven/winter_files.cc" });
        module.addCSourceFiles(.{ .root = root, .files = rest, .flags = flags });
    } else {
        module.addCSourceFiles(.{ .root = root, .files = globFiles(b, root, "", &.{".cc"}, &.{"haven/winter_files.cc"}), .flags = flags });
    }

    if (ctx.isMacos()) {
        module.addCSourceFiles(.{ .root = root, .files = globFiles(b, root, "", &.{".mm"}, &.{}), .flags = flags });
        module.linkFramework("Cocoa", .{});
        module.linkFramework("UserNotifications", .{});
    } else if (ctx.isWindows()) {
        inline for (.{ "winmm", "rpcrt4", "runtimeobject" }) |lib| module.linkSystemLibrary(lib, .{});
    }
}

/// Resource compiler defines for the build identity values. version.rc composes them into the stfc-identity-v1
/// marker; the RC's /D cuts a value at '=', so the whole marker cannot be passed as one define.
fn identityDefines(ctx: *const Ctx) []const []const u8 {
    const b = ctx.b;
    const mode = if (ctx.isDebug()) "debug" else if (ctx.options.strip) "release" else "releasedbg";
    var flags: std.ArrayList([]const u8) = .empty;
    flags.appendSlice(b.allocator, &.{ "/D", b.fmt("STFC_BUILD_MODE=\"{s}\"", .{mode}) }) catch @panic("OOM");
    inline for (.{
        .{ "stfc_source_state_id", "STFC_SOURCE_STATE_ID", ctx.options.stfc_source_state_id },
        .{ "stfc_base_commit", "STFC_BASE_COMMIT", ctx.options.stfc_base_commit },
        .{ "stfc_build_invocation_id", "STFC_BUILD_INVOCATION_ID", ctx.options.stfc_build_invocation_id },
        .{ "stfc_build_channel", "STFC_BUILD_CHANNEL", ctx.options.stfc_build_channel },
    }) |field| {
        const option, const name, const value = field;
        // Values land inside an RC string literal; keep them to characters that need no escaping.
        if (value.len == 0 or value.len > 160) std.debug.panic("{s} must contain 1–160 characters", .{option});
        for (value) |char| if (!std.ascii.isAlphanumeric(char) and std.mem.indexOfScalar(u8, "._:+/-", char) == null)
            std.debug.panic("{s} contains unsupported identity characters", .{option});
        flags.appendSlice(b.allocator, &.{ "/D", b.fmt("{s}=\"{s}\"", .{ name, value }) }) catch @panic("OOM");
    }
    return flags.items;
}

pub const HavenPack = struct { file: std.Build.LazyPath, include_dir: std.Build.LazyPath };

/// Only the table of contents goes into the mod. Keep the embedded originals in
/// the test fixture so it can compare every packaged byte against the source.
pub fn havenPack(ctx: *const Ctx) HavenPack {
    const b = ctx.b;
    var pack: std.Io.Writer.Allocating = .init(b.allocator);
    var index: std.Io.Writer.Allocating = .init(b.allocator);
    var names = std.StringHashMap(void).init(b.allocator);
    pack.writer.writeAll("HAVEN00100000000") catch @panic("OOM");
    const paths = globFiles(b, b.path("assets"), "", &.{ ".dds", ".mesh", ".png" }, &.{});
    for (paths) |path| {
        if (!std.mem.startsWith(u8, path, "haven_") or std.mem.indexOfScalar(u8, path, '/') == null) continue;
        const name = std.fs.path.basename(path);
        if ((names.getOrPut(name) catch @panic("OOM")).found_existing)
            std.debug.panic("duplicate Haven asset {s}", .{name});
        const data = compat.readFile(b, b.path(b.fmt("assets/{s}", .{path})), .limited(64 * 1024 * 1024));
        index.writer.print("    {{\"{s}\", {d}, {d}, 0x{x}u}},\n", .{ name, pack.written().len, data.len, std.hash.Crc32.hash(data) }) catch @panic("OOM");
        pack.writer.writeAll(data) catch @panic("OOM");
    }
    if (names.count() == 0) @panic("missing Haven assets");
    const signature = b.fmt("HAVEN001{x:0>8}", .{std.hash.Crc32.hash(index.written())});
    @memcpy(pack.written()[0..16], signature);
    const header = b.addWriteFiles();
    _ = header.add("haven_index.inc", b.fmt("static constexpr std::string_view signature = \"{s}\";\nstatic constexpr Entry entries[] = {{\n{s}}};\n", .{ signature, index.written() }));
    return .{ .include_dir = header.getDirectory(), .file = b.addWriteFiles().add("haven.pak", pack.written()) };
}

/// Generate one header per image, holding the PNG bytes the mod draws at run time.
fn embedImages(ctx: *const Ctx, module: *std.Build.Module) void {
    const b = ctx.b;
    const images = b.addWriteFiles();
    // Header, symbol, and source image. Built-in images resolve from the repository, so the build runs from any
    // directory; a custom -Dbg_image stays relative to where the user ran it.
    const custom_bg = ctx.options.bg_image;
    const bg_image: std.Build.LazyPath =
        if (custom_bg.len == 0) b.path("assets/loadingscreen.png") else .{ .cwd_relative = custom_bg };
    const Image = struct { []const u8, []const u8, std.Build.LazyPath };
    const table = [_]Image{
        .{ "embedded_loading_image.h", "g_embeddedLoadingImage", bg_image },
        .{ "embedded_logo_image.h", "g_embeddedLogoImage", b.path("assets/stfc-mod-logo.png") },
        .{ "embedded_cc_logo_image.h", "g_embeddedCCLogoImage", b.path("assets/official-cc-logo.png") },
        .{ "embedded_reset_image.h", "g_embeddedResetImage", b.path("assets/reset-icon.png") },
        .{ "embedded_orbit_icons.h", "g_embeddedOrbitIcons", b.path("assets/orbit-icons.png") },
        .{ "embedded_orbit_disc.h", "g_embeddedOrbitDisc", b.path("assets/orbit-disc.png") },
    };
    for (table) |entry| {
        const header, const symbol, const path = entry;
        const data = compat.readFile(b, path, .limited(64 * 1024 * 1024));
        var out: std.Io.Writer.Allocating = .init(b.allocator);
        // Adjacent string literals of \x escapes. An initializer list of one expression per byte costs Clang far
        // more time and memory. The literal adds a null byte, so _SIZE carries the real length.
        out.writer.print("#pragma once\n#include <cstddef>\nstatic const unsigned char {s}[] =\n", .{symbol}) catch
            @panic("OOM");
        const hex = "0123456789abcdef";
        var offset: usize = 0;
        while (offset < data.len) {
            const chunk = data[offset..@min(offset + 64, data.len)];
            var escaped: [64 * 4]u8 = undefined;
            for (chunk, 0..) |byte, i| escaped[i * 4 ..][0..4].* = .{ '\\', 'x', hex[byte >> 4], hex[byte & 15] };
            out.writer.print("\"{s}\"\n", .{escaped[0 .. chunk.len * 4]}) catch @panic("OOM");
            offset += chunk.len;
        }
        if (data.len == 0) out.writer.writeAll("\"\"\n") catch @panic("OOM");
        out.writer.print(";\nstatic const size_t {s}_SIZE = {d};\n", .{ symbol, data.len }) catch @panic("OOM");
        _ = images.add(header, out.written());
    }
    module.addIncludePath(images.getDirectory());
}

/// The languages of assets/translations, in the order of translations::kLanguages.
const languages = [_][]const u8{ "en", "fr", "it", "de", "es", "ru", "pt", "ja", "ko" };

/// Generate embedded_translations.h: a row for each English text, with its translations. A key en.json lacks, a text
/// listed twice or a translation with other placeholders fails the build; a missing translation does not.
pub fn embedTranslations(ctx: *const Ctx, module: *std.Build.Module) void {
    const b = ctx.b;
    const Texts = std.StringArrayHashMapUnmanaged([languages.len]?[]const u8);
    var texts: Texts = .empty;
    var english: std.StringHashMapUnmanaged([]const u8) = .empty;
    for (languages, 0..) |language, i| {
        const file = b.fmt("assets/translations/{s}.json", .{language});
        const data = compat.readFile(b, b.path(file), .limited(4 * 1024 * 1024));
        const root = std.json.parseFromSliceLeaky(std.json.Value, b.allocator, data, .{}) catch |err|
            std.debug.panic("{s} is not valid JSON: {t}", .{ file, err });
        var strings: std.ArrayList(Translation) = .empty;
        flattenTranslations(b, file, "", root, &strings);
        for (strings.items) |string| {
            if (i == 0) {
                const same = english.getOrPut(b.allocator, string.text) catch @panic("OOM");
                if (same.found_existing)
                    std.debug.panic("{s}: {s} has the same text as {s}", .{ file, string.key, same.value_ptr.* });
                same.value_ptr.* = string.key;
                var row: [languages.len]?[]const u8 = @splat(null);
                row[0] = string.text;
                texts.put(b.allocator, string.key, row) catch @panic("OOM");
                continue;
            }
            const row = texts.getPtr(string.key) orelse
                std.debug.panic("{s}: en.json has no {s}", .{ file, string.key });
            if (!samePlaceholders(row[0].?, string.text))
                std.debug.panic("{s}: {s} must have the placeholders of the English text", .{ file, string.key });
            row[i] = string.text;
        }
    }

    var out: std.Io.Writer.Allocating = .init(b.allocator);
    const w = &out.writer;
    w.print("#pragma once\nstatic constexpr const char* kTranslatedTexts[][{d}] = {{\n", .{languages.len}) catch
        @panic("OOM");
    for (texts.values()) |row| {
        w.writeAll("{") catch @panic("OOM");
        for (row) |cell| {
            if (cell) |text| {
                w.writeAll("\"") catch @panic("OOM");
                for (text) |byte| w.print("\\x{x:0>2}", .{byte}) catch @panic("OOM");
                w.writeAll("\",") catch @panic("OOM");
            } else w.writeAll("nullptr,") catch @panic("OOM");
        }
        w.writeAll("},\n") catch @panic("OOM");
    }
    w.writeAll("};\n") catch @panic("OOM");
    const header = b.addWriteFiles();
    _ = header.add("embedded_translations.h", out.written());
    module.addIncludePath(header.getDirectory());
}

const Translation = struct { key: []const u8, text: []const u8 };

/// Append each text of nested JSON objects under its dotted key.
fn flattenTranslations(
    b: *std.Build,
    file: []const u8,
    key: []const u8,
    value: std.json.Value,
    out: *std.ArrayList(Translation),
) void {
    switch (value) {
        .string => |text| {
            if (text.len == 0) std.debug.panic("{s}: {s} is empty", .{ file, key });
            out.append(b.allocator, .{ .key = key, .text = text }) catch @panic("OOM");
        },
        .object => |object| {
            var fields = object.iterator();
            while (fields.next()) |field| {
                const name = field.key_ptr.*;
                const path = if (key.len == 0) name else b.fmt("{s}.{s}", .{ key, name });
                flattenTranslations(b, file, path, field.value_ptr.*, out);
            }
        },
        else => std.debug.panic("{s}: {s} must be a text or an object", .{ file, key }),
    }
}

/// Whether both texts have the same {{name}} placeholders, in any order.
fn samePlaceholders(one: []const u8, other: []const u8) bool {
    return std.mem.count(u8, one, "{{") == std.mem.count(u8, other, "{{") and
        hasPlaceholdersOf(one, other) and hasPlaceholdersOf(other, one);
}

fn hasPlaceholdersOf(text: []const u8, from: []const u8) bool {
    var rest = from;
    while (std.mem.indexOf(u8, rest, "{{")) |open| {
        const close = std.mem.indexOfPos(u8, rest, open, "}}") orelse return false;
        if (std.mem.indexOf(u8, text, rest[open .. close + 2]) == null) return false;
        rest = rest[close + 2 ..];
    }
    return true;
}

/// The macOS loader executable, which launches the game with the dylib injected.
fn addLoader(ctx: *const Ctx, flags: []const []const u8) void {
    const b = ctx.b;
    const root = b.path("src/platform/macos/loader");
    const module = ctx.createModule(true);
    deps.inifileCpp(ctx).linkInto(module);
    module.addCSourceFiles(.{
        .root = root,
        .files = globFiles(b, root, "", &.{ ".cc", ".mm" }, &.{}),
        .flags = flags,
    });
    module.linkFramework("Foundation", .{});
    b.installArtifact(ctx.executable("stfc-community-mod-loader", module));
}

/// `macos-universal`: run this build for both macOS architectures and lipo the dylib and loader together.
/// Each architecture is a child `zig build` because one graph resolves a single -Dtarget.
pub fn addUniversal(b: *std.Build, optimize: std.builtin.OptimizeMode, options: Options) void {
    const lipo = hostTool(b, "lipo", "zig/tools/lipo.zig", .ReleaseSafe);
    const step = b.step("macos-universal", "Build and merge ARM64 and Intel macOS dylib and loader");
    var prefixes: [2]std.Build.LazyPath = undefined;
    inline for (.{ "aarch64", "x86_64" }, 0..) |arch, i| {
        const child = b.addSystemCommand(&.{
            b.graph.zig_exe,
            "build",
            "-Dtarget=" ++ arch ++ "-macos." ++ macos_min,
            b.fmt("-Doptimize={s}", .{@tagName(optimize)}),
            b.fmt("-Dlto={}", .{options.lto orelse false}),
            b.fmt("-Dstrip={}", .{options.strip}),
            b.fmt("-Dmoddbg={}", .{options.moddbg}),
            b.fmt("-Duse_original_bg={}", .{options.use_original_bg}),
        });
        if (options.bg_image.len != 0) child.addArg(b.fmt("-Dbg_image={s}", .{options.bg_image}));
        if (options.macos_sdk) |sdk| child.addArg(b.fmt("-Dmacos-sdk={s}", .{sdk}));
        child.addArg("--prefix");
        prefixes[i] = child.addOutputDirectoryArg(arch);
        child.setCwd(b.path(""));
        // The child reads sources Zig cannot track from here, so it must run every time.
        child.has_side_effects = true;
    }
    inline for (.{ "lib/libstfc-community-mod.dylib", "bin/stfc-community-mod-loader" }) |binary| {
        const merge = b.addRunArtifact(lipo);
        merge.addFileArg(prefixes[0].path(b, binary));
        merge.addFileArg(prefixes[1].path(b, binary));
        const merged = merge.addOutputFileArg(std.fs.path.basename(binary));
        step.dependOn(&b.addInstallFile(merged, binary).step);
    }
}
