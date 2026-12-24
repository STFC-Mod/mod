//! Compare the checked-in game schemas with the client's own, as the mod's dump_proto_schemas setting writes them.
//! A field declared with the wrong type does not fail to decode: it reads as 0 or a garbled value. This finds them.
const std = @import("std");
const Allocator = std.mem.Allocator;
const proto = @import("select_proto.zig");
const Fields = proto.Fields;
const stringField = proto.stringField;

const FieldInfo = struct {
    name: []const u8 = "",
    number: u64 = 0,
    label: u64 = 0,
    kind: u64 = 0,
    type_name: []const u8 = "",
};

const Message = struct {
    file: []const u8,
    fields: std.ArrayList(FieldInfo) = .empty,
};

const Schemas = std.StringHashMapUnmanaged(Message);

/// Indexes every message of a FileDescriptorSet by qualified name. The client's generated C# keeps the proto package
/// empty and names the namespace in `csharp_namespace`; the checked-in schemas use that namespace as their package.
fn load(allocator: Allocator, set: []const u8, schemas: *Schemas) !void {
    var files: Fields = .{ .bytes = set };
    while (try files.next()) |file| {
        if (file.number != 1) continue; // FileDescriptorSet.file
        const name = try stringField(file.data, 1) orelse "";
        var scope = try stringField(file.data, 2) orelse ""; // FileDescriptorProto.package
        if (try stringField(file.data, 8)) |options| { // FileDescriptorProto.options
            if (try stringField(options, 37)) |namespace| { // FileOptions.csharp_namespace
                if (namespace.len != 0) scope = namespace;
            }
        }
        var fields: Fields = .{ .bytes = file.data };
        while (try fields.next()) |field| {
            if (field.number == 4) try addMessage(allocator, schemas, name, scope, field.data);
        }
    }
}

fn addMessage(allocator: Allocator, schemas: *Schemas, file: []const u8, scope: []const u8, bytes: []const u8) !void {
    const short = try stringField(bytes, 1) orelse return error.MissingMessageName; // DescriptorProto.name
    const qualified = if (scope.len == 0) short else try std.fmt.allocPrint(allocator, "{s}.{s}", .{ scope, short });
    var message: Message = .{ .file = file };
    var fields: Fields = .{ .bytes = bytes };
    while (try fields.next()) |field| {
        switch (field.number) {
            2 => try message.fields.append(allocator, try fieldInfo(field.data)), // DescriptorProto.field
            3 => try addMessage(allocator, schemas, file, qualified, field.data), // DescriptorProto.nested_type
            else => {},
        }
    }
    try schemas.put(allocator, qualified, message);
}

fn fieldInfo(bytes: []const u8) !FieldInfo {
    var info: FieldInfo = .{};
    var fields: Fields = .{ .bytes = bytes };
    while (try fields.next()) |field| {
        switch (field.number) {
            1 => info.name = field.data,
            3 => info.number = field.value,
            4 => info.label = field.value,
            5 => info.kind = field.value,
            6 => info.type_name = field.data,
            else => {},
        }
    }
    return info;
}

/// FieldDescriptorProto.Type, as .proto files spell it.
fn kindName(kind: u64) []const u8 {
    const names = [_][]const u8{
        "?",     "double",  "float", "int64",  "uint64", "int32",    "fixed64",  "fixed32", "bool",   "string",
        "group", "message", "bytes", "uint32", "enum",   "sfixed32", "sfixed64", "sint32",  "sint64",
    };
    return if (kind < names.len) names[kind] else "?";
}

/// Generated C# renames fields (level_last_awarded becomes LevelLastAwarded); compare names without case or '_'.
fn sameName(a: []const u8, b: []const u8) bool {
    var i: usize = 0;
    var j: usize = 0;
    while (true) {
        while (i < a.len and a[i] == '_') i += 1;
        while (j < b.len and b[j] == '_') j += 1;
        if (i == a.len or j == b.len) return i == a.len and j == b.len;
        if (std.ascii.toLower(a[i]) != std.ascii.toLower(b[j])) return false;
        i += 1;
        j += 1;
    }
}

/// Map fields name their synthetic entry message after the field (`fleets` has `FleetsEntry`), so two maps of the
/// same key and value types can still differ in entry name.
fn sameType(a: []const u8, b: []const u8) bool {
    const short_a = shortType(a);
    const short_b = shortType(b);
    if (std.mem.endsWith(u8, short_a, "Entry") and std.mem.endsWith(u8, short_b, "Entry")) return true;
    return std.mem.eql(u8, short_a, short_b);
}

/// The last component of a type reference, since the two sides may qualify it differently.
fn shortType(name: []const u8) []const u8 {
    const dot = std.mem.lastIndexOfScalar(u8, name, '.') orelse return name;
    return name[dot + 1 ..];
}

const Counts = struct { messages: usize = 0, mismatches: usize = 0, missing_fields: usize = 0, missing_messages: usize = 0, renamed: usize = 0, undeclared: usize = 0 };

fn compare(allocator: Allocator, ours: *const Schemas, client: *const Schemas) !Counts {
    var names: std.ArrayList([]const u8) = .empty;
    var keys = ours.keyIterator();
    while (keys.next()) |key| try names.append(allocator, key.*);
    std.mem.sort([]const u8, names.items, {}, struct {
        fn lessThan(_: void, a: []const u8, b: []const u8) bool {
            return std.mem.lessThan(u8, a, b);
        }
    }.lessThan);

    var counts: Counts = .{};
    for (names.items) |name| {
        const message = ours.get(name).?;
        // Well-known types come from the pinned protobuf release, not from hand-written schemas.
        if (std.mem.startsWith(u8, message.file, "google/protobuf/")) continue;
        const theirs = client.get(name) orelse {
            counts.missing_messages += 1;
            std.debug.print("{s}: not in the client ({s})\n", .{ name, message.file });
            continue;
        };
        counts.messages += 1;
        for (message.fields.items) |field| {
            const other = for (theirs.fields.items) |candidate| {
                if (candidate.number == field.number) break candidate;
            } else {
                counts.missing_fields += 1;
                std.debug.print("{s}.{s} = {d}: not in the client\n", .{ name, field.name, field.number });
                continue;
            };
            if (field.kind != other.kind) {
                counts.mismatches += 1;
                std.debug.print("{s}.{s} = {d}: {s} here, {s} in the client\n", .{ name, field.name, field.number, kindName(field.kind), kindName(other.kind) });
            } else if ((field.kind == 11 or field.kind == 14) and !sameType(field.type_name, other.type_name)) {
                counts.mismatches += 1;
                std.debug.print("{s}.{s} = {d}: type {s} here, {s} in the client\n", .{ name, field.name, field.number, field.type_name, other.type_name });
            }
            if ((field.label == 3) != (other.label == 3)) {
                counts.mismatches += 1;
                std.debug.print("{s}.{s} = {d}: {s} here, {s} in the client\n", .{ name, field.name, field.number, if (field.label == 3) "repeated" else "singular", if (other.label == 3) "repeated" else "singular" });
            }
            if (!sameName(field.name, other.name)) {
                counts.renamed += 1;
                std.debug.print("{s}.{s} = {d}: named {s} in the client\n", .{ name, field.name, field.number, other.name });
            }
        }
        for (theirs.fields.items) |other| {
            for (message.fields.items) |field| {
                if (field.number == other.number) break;
            } else counts.undeclared += 1;
        }
    }
    return counts;
}

/// Usage: compare-proto <checked-in descriptor set> <client descriptor set>. Exits 1 when a declared field's type
/// or cardinality differs from the client's, since those decode wrongly; names and missing fields are reported only.
pub fn main(init: std.process.Init) !void {
    const allocator = init.arena.allocator();
    const args = try init.minimal.args.toSlice(allocator);
    if (args.len != 3) return error.InvalidArguments;
    const cwd = std.Io.Dir.cwd();
    const ours_set = try cwd.readFileAlloc(init.io, args[1], allocator, .limited(16 * 1024 * 1024));
    const client_set = try cwd.readFileAlloc(init.io, args[2], allocator, .limited(64 * 1024 * 1024));
    var ours: Schemas = .empty;
    var client: Schemas = .empty;
    try load(allocator, ours_set, &ours);
    try load(allocator, client_set, &client);
    const counts = try compare(allocator, &ours, &client);
    std.debug.print(
        \\
        \\{d} messages compared with the client's {d}: {d} type or cardinality mismatches, {d} fields and {d} messages
        \\not in the client, {d} fields named differently, {d} client fields not declared here.
        \\
    , .{ counts.messages, client.count(), counts.mismatches, counts.missing_fields, counts.missing_messages, counts.renamed, counts.undeclared });
    if (counts.mismatches != 0) std.process.exit(1);
}
