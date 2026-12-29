//! The Windows installer's custom actions. WiX packs them with version.dll; see src/installer/windows.
const Ctx = @import("ctx.zig").Ctx;

/// Register `installer-actions`, which installs zig-out/bin/installer-actions.dll.
pub fn add(ctx: *const Ctx) void {
    const b = ctx.b;
    const step = b.step("installer-actions", "Build the custom actions of the Windows installer");
    if (!ctx.isWindows()) {
        step.dependOn(&b.addFail("The installer's custom actions require a Windows target").step);
        return;
    }
    const module = ctx.createModule(true);
    module.addCSourceFile(.{
        .file = b.path("src/installer/windows/actions.cc"),
        .flags = ctx.cxxFlags("c++23", &.{}),
    });
    module.linkSystemLibrary("msi", .{});
    const library = b.addLibrary(.{ .name = "installer-actions", .linkage = .dynamic, .root_module = module });
    ctx.applyCompile(library);
    step.dependOn(&b.addInstallArtifact(library, .{}).step);
}
