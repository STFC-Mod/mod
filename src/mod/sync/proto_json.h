#pragma once

// Protobuf messages as protobuf JSON, the mapping protoc's own JsonFormat writes, for the game's messages that sync
// reads. protobuf-lite has no reflection, so a field table generated at build time from the same schemas
// (zig/tools/proto_table.zig) describes each message. Game-free, so the sync tests link it.
//
// The mapping: lowerCamelCase field names; 64-bit integers as strings, other numbers as numbers; enums as their
// numbers; floats in their shortest form, with "NaN", "Infinity" and "-Infinity" as strings; bytes as base64;
// Timestamps as RFC 3339 text in UTC; wrappers as their value; map keys as text. A field without presence is always
// written, with its zero when the wire leaves it out. A message field, a oneof member and a proto3 `optional` field
// appear only when sent.

#include <nlohmann/json.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace data_sync
{
// What a conversion left out. Both name each field once, as "Message.field" or "Message#number".
struct ProtoJsonNotes {
  // Fields sent with another wire type than the schema gives, or whose own bytes were bad; they keep their zero.
  std::string skipped;
  // Field numbers the schema lacks: a newer client's fields. Their values are not in the JSON.
  std::string unknown;
};

// `bytes`, a message of the fully qualified type `type` (such as "Digit.PrimeServer.Models.JournalResponse"), as
// protobuf JSON. nullopt with a reason in `error` for an unknown type or bytes that end mid-field. Never throws.
std::optional<nlohmann::json> ProtoJson(std::string_view type, std::string_view bytes, std::string* error = nullptr,
                                        ProtoJsonNotes* notes = nullptr);
} // namespace data_sync
