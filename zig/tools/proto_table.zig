//! Write the field table that src/mod/sync/proto_json.cc reads protobuf messages with, from the same trimmed
//! descriptor set the C++ is generated from. Every message gets its fields in number order, with the JSON name, kind,
//! presence and message type the protobuf JSON mapping needs.
const std = @import("std");
const Allocator = std.mem.Allocator;
const select_proto = @import("select_proto.zig");
const Fields = select_proto.Fields;
const stringField = select_proto.stringField;

/// The kinds and labels proto_json.cc declares; the names are written into the table as they are.
const Kind = enum {
    kDouble,
    kFloat,
    kInt64,
    kUint64,
    kInt32,
    kUint32,
    kSint32,
    kSint64,
    kFixed32,
    kFixed64,
    kSfixed32,
    kSfixed64,
    kBool,
    kString,
    kBytes,
    kEnum,
    kMessage,
    kTimestamp,
    kWrapper,
};
const Label = enum { kSingle, kOptional, kRepeated, kMap };

const FieldInfo = struct {
    number: u32,
    json_name: []const u8,
    kind: Kind,
    label: Label,
    type_name: ?[]const u8,
    // A map's key kind, or a wrapper's value kind.
    inner: Kind = .kBool,
};

const MessageInfo = struct {
    name: []const u8, // Fully qualified, without the leading dot.
    fields: std.ArrayList(FieldInfo) = .empty,
    map_entry: bool = false,
};

fn kindOf(type_number: u64) !Kind {
    // FieldDescriptorProto.Type
    return switch (type_number) {
        1 => .kDouble,
        2 => .kFloat,
        3 => .kInt64,
        4 => .kUint64,
        5 => .kInt32,
        6 => .kFixed64,
        7 => .kFixed32,
        8 => .kBool,
        9 => .kString,
        11 => .kMessage,
        12 => .kBytes,
        13 => .kUint32,
        14 => .kEnum,
        15 => .kSfixed32,
        16 => .kSfixed64,
        17 => .kSint32,
        18 => .kSint64,
        else => error.UnsupportedFieldType, // 10, groups, which proto3 has no syntax for.
    };
}

/// google.protobuf wrappers and the value kind each holds.
fn wrapperKind(type_name: []const u8) ?Kind {
    const wrappers = .{
        .{ ".google.protobuf.DoubleValue", Kind.kDouble }, .{ ".google.protobuf.FloatValue", Kind.kFloat },
        .{ ".google.protobuf.Int64Value", Kind.kInt64 },   .{ ".google.protobuf.UInt64Value", Kind.kUint64 },
        .{ ".google.protobuf.Int32Value", Kind.kInt32 },   .{ ".google.protobuf.UInt32Value", Kind.kUint32 },
        .{ ".google.protobuf.BoolValue", Kind.kBool },     .{ ".google.protobuf.StringValue", Kind.kString },
        .{ ".google.protobuf.BytesValue", Kind.kBytes },
    };
    inline for (wrappers) |entry| {
        if (std.mem.eql(u8, type_name, entry[0])) return entry[1];
    }
    return null;
}

/// The JSON name protoc gives a field without an explicit json_name: underscores dropped, the letter after one
/// upper-cased.
fn jsonName(allocator: Allocator, name: []const u8) ![]const u8 {
    var out: std.ArrayList(u8) = .empty;
    var upper = false;
    for (name) |c| {
        if (c == '_') {
            upper = true;
        } else {
            try out.append(allocator, if (upper) std.ascii.toUpper(c) else c);
            upper = false;
        }
    }
    return out.items;
}

fn readMessage(
    allocator: Allocator,
    messages: *std.ArrayList(MessageInfo),
    prefix: []const u8,
    bytes: []const u8,
) !void {
    const name = try stringField(bytes, 1) orelse return error.MissingMessageName; // DescriptorProto.name
    const qualified = if (prefix.len == 0) name else try std.fmt.allocPrint(allocator, "{s}.{s}", .{ prefix, name });
    var message: MessageInfo = .{ .name = qualified };
    var nested: std.ArrayList([]const u8) = .empty;
    var fields: Fields = .{ .bytes = bytes };
    while (try fields.next()) |field| {
        switch (field.number) {
            2 => try message.fields.append(allocator, try readField(allocator, field.data)), // DescriptorProto.field
            3 => try nested.append(allocator, field.data), // DescriptorProto.nested_type
            7 => { // DescriptorProto.options: MessageOptions.map_entry is field 7.
                var options: Fields = .{ .bytes = field.data };
                while (try options.next()) |option| {
                    if (option.number == 7 and option.value != 0) message.map_entry = true;
                }
            },
            else => {},
        }
    }
    std.mem.sort(FieldInfo, message.fields.items, {}, struct {
        fn less(_: void, a: FieldInfo, b: FieldInfo) bool {
            return a.number < b.number;
        }
    }.less);
    try messages.append(allocator, message);
    for (nested.items) |child| try readMessage(allocator, messages, qualified, child);
}

fn readField(allocator: Allocator, bytes: []const u8) !FieldInfo {
    var name: []const u8 = "";
    var json_name: ?[]const u8 = null;
    var number: u32 = 0;
    var type_number: u64 = 0;
    var repeated = false;
    var in_oneof = false;
    var proto3_optional = false;
    var type_name: ?[]const u8 = null;
    var fields: Fields = .{ .bytes = bytes };
    while (try fields.next()) |field| {
        // FieldDescriptorProto
        switch (field.number) {
            1 => name = field.data,
            3 => number = std.math.cast(u32, field.value) orelse return error.InvalidField,
            4 => repeated = field.value == 3, // LABEL_REPEATED
            5 => type_number = field.value,
            6 => type_name = field.data,
            9 => in_oneof = true, // oneof_index
            10 => json_name = field.data,
            17 => proto3_optional = field.value != 0,
            else => {},
        }
    }
    var info: FieldInfo = .{
        .number = number,
        .json_name = json_name orelse try jsonName(allocator, name),
        .kind = try kindOf(type_number),
        // A field with presence (in a oneof, or proto3 `optional`) is written only when set; one without is always
        // written, with its zero when the wire leaves it out.
        .label = if (repeated) .kRepeated else if (in_oneof or proto3_optional) .kOptional else .kSingle,
        .type_name = type_name,
    };
    if (info.kind == .kMessage) {
        const target = type_name orelse return error.MissingTypeName;
        if (std.mem.eql(u8, target, ".google.protobuf.Timestamp")) {
            info.kind = .kTimestamp;
        } else if (wrapperKind(target)) |inner| {
            info.kind = .kWrapper;
            info.inner = inner;
        }
    }
    return info;
}

fn indexOf(messages: []const MessageInfo, type_name: []const u8) !usize {
    // type_name is fully qualified with a leading dot.
    for (messages, 0..) |message, i| {
        if (std.mem.eql(u8, message.name, type_name[1..])) return i;
    }
    return error.UnknownMessageType;
}

pub fn write(allocator: Allocator, input: []const u8) ![]const u8 {
    var messages: std.ArrayList(MessageInfo) = .empty;
    var files: Fields = .{ .bytes = input };
    while (try files.next()) |file| {
        if (file.number != 1) continue; // FileDescriptorSet.file
        const package = try stringField(file.data, 2) orelse ""; // FileDescriptorProto.package
        var fields: Fields = .{ .bytes = file.data };
        while (try fields.next()) |field| {
            if (field.number == 4) try readMessage(allocator, &messages, package, field.data); // message_type
        }
    }
    // Sorted by name, so the C++ finds a message by binary search.
    std.mem.sort(MessageInfo, messages.items, {}, struct {
        fn less(_: void, a: MessageInfo, b: MessageInfo) bool {
            return std.mem.order(u8, a.name, b.name) == .lt;
        }
    }.less);

    var out: std.ArrayList(u8) = .empty;
    const w = struct {
        fn print(a: Allocator, o: *std.ArrayList(u8), comptime format: []const u8, args: anytype) !void {
            try o.appendSlice(a, try std.fmt.allocPrint(a, format, args));
        }
    }.print;
    try w(allocator, &out, "// Generated by zig/tools/proto_table.zig from the game's protobuf schemas. Do not edit.\n\n", .{});
    try w(allocator, &out, "inline constexpr ProtoField kProtoFields[] = {{\n", .{});
    for (messages.items) |message| {
        for (message.fields.items) |field| {
            var label = field.label;
            var target: i64 = -1;
            var kind = field.kind;
            var inner = field.inner;
            if (field.kind == .kMessage) {
                const index = try indexOf(messages.items, field.type_name.?);
                const entry = messages.items[index];
                if (entry.map_entry and field.label == .kRepeated) {
                    // A map: the entry's key (field 1) and value (field 2) stand in for the field.
                    if (entry.fields.items.len != 2) return error.InvalidMapEntry;
                    const key = entry.fields.items[0];
                    const value = entry.fields.items[1];
                    label = .kMap;
                    inner = key.kind;
                    kind = value.kind;
                    if (value.kind == .kMessage) {
                        target = @intCast(try indexOf(messages.items, value.type_name.?));
                    } else if (value.kind == .kWrapper) {
                        return error.UnsupportedMapOfWrappers;
                    }
                } else {
                    target = @intCast(index);
                }
            }
            try w(allocator, &out, "    {{{d}, \"{s}\", ProtoKind::{s}, ProtoLabel::{s}, {d}, ProtoKind::{s}}},\n", .{
                field.number, field.json_name, @tagName(kind), @tagName(label), target, @tagName(inner),
            });
        }
    }
    try w(allocator, &out, "}};\n\ninline constexpr ProtoMessage kProtoMessages[] = {{\n", .{});
    var first: usize = 0;
    for (messages.items) |message| {
        try w(allocator, &out, "    {{\"{s}\", {d}, {d}}},\n", .{ message.name, first, message.fields.items.len });
        first += message.fields.items.len;
    }
    try w(allocator, &out, "}};\n", .{});
    return out.items;
}

/// Usage: proto-table <descriptor set> <output .inc>.
pub fn main(init: std.process.Init) !void {
    const allocator = init.arena.allocator();
    const args = try init.minimal.args.toSlice(allocator);
    if (args.len != 3) return error.InvalidArguments;
    const cwd = std.Io.Dir.cwd();
    const input = try cwd.readFileAlloc(init.io, args[1], allocator, .limited(16 * 1024 * 1024));
    try cwd.writeFile(init.io, .{ .sub_path = args[2], .data = try write(allocator, input) });
}
