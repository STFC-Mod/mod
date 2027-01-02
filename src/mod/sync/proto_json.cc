// Protobuf JSON from the generated field table. One generic reader walks the wire format, so the hundreds of fields
// in a journal need no field-by-field mapping, and a field the game adds is named in the notes instead of failing.

#include "sync/proto_json.h"

#include "text.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace data_sync
{
namespace
{
  using json = nlohmann::json;

  // --- Table ---

  // How a field is read from the wire and written as JSON. The names match zig/tools/proto_table.zig's.
  enum class ProtoKind : uint8_t {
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
    // google.protobuf.Timestamp.
    kTimestamp,
    // A google.protobuf wrapper such as Int64Value; `inner` is its value's kind.
    kWrapper,
  };

  // kOptional is a field with presence: a oneof member or a proto3 `optional` field.
  enum class ProtoLabel : uint8_t { kSingle, kOptional, kRepeated, kMap };

  struct ProtoField {
    uint32_t    number;
    const char* json_name;
    // A map's value kind.
    ProtoKind  kind;
    ProtoLabel label;
    // Index into kProtoMessages for a message (or a map's message value), else -1.
    int32_t message;
    // A map's key kind, or a wrapper's value kind.
    ProtoKind inner;
  };

  struct ProtoMessage {
    const char* name;
    uint32_t    first, count;
  };

#include "proto_table.inc"

  // --- Wire format ---

  // Bytes that are not the message the table describes. `where` is the path of fields that led to it.
  struct Malformed {
    std::string where;
  };

  // Deeper than any game message; guards the stack against bytes that only look like nested messages. protobuf's
  // own parser stops at 100.
  constexpr int kMaxDepth = 100;

  enum Wire : uint32_t { kVarint = 0, kFixed64Wire = 1, kLength = 2, kFixed32Wire = 5 };

  class Reader
  {
  public:
    explicit Reader(std::string_view bytes)
        : bytes_(bytes)
    {
    }

    bool Done() const
    { return bytes_.empty(); }

    uint64_t Varint()
    {
      uint64_t value = 0;
      for (int shift = 0; shift < 70; shift += 7) {
        if (bytes_.empty())
          throw Malformed{};
        const auto byte = static_cast<uint8_t>(bytes_.front());
        bytes_.remove_prefix(1);
        if (shift < 64)
          value |= static_cast<uint64_t>(byte & 0x7f) << shift;
        if (!(byte & 0x80))
          return value;
      }
      throw Malformed{};
    }

    template <typename T> T Fixed()
    {
      if (bytes_.size() < sizeof(T))
        throw Malformed{};
      T value;
      std::memcpy(&value, bytes_.data(), sizeof(T));
      bytes_.remove_prefix(sizeof(T));
      return value;
    }

    std::string_view Bytes()
    {
      const auto size = Varint();
      if (size > bytes_.size())
        throw Malformed{};
      const auto value = bytes_.substr(0, static_cast<size_t>(size));
      bytes_.remove_prefix(static_cast<size_t>(size));
      return value;
    }

    void Skip(uint32_t wire)
    {
      switch (wire) {
        case kVarint:
          Varint();
          break;
        case kFixed64Wire:
          Fixed<uint64_t>();
          break;
        case kLength:
          Bytes();
          break;
        case kFixed32Wire:
          Fixed<uint32_t>();
          break;
        default:
          throw Malformed{};
      }
    }

  private:
    std::string_view bytes_;
  };

  // The wire type a kind's single value arrives with.
  uint32_t WireOf(ProtoKind kind)
  {
    switch (kind) {
      case ProtoKind::kInt64:
      case ProtoKind::kUint64:
      case ProtoKind::kInt32:
      case ProtoKind::kUint32:
      case ProtoKind::kSint32:
      case ProtoKind::kSint64:
      case ProtoKind::kBool:
      case ProtoKind::kEnum:
        return kVarint;
      case ProtoKind::kFixed64:
      case ProtoKind::kSfixed64:
      case ProtoKind::kDouble:
        return kFixed64Wire;
      case ProtoKind::kFixed32:
      case ProtoKind::kSfixed32:
      case ProtoKind::kFloat:
        return kFixed32Wire;
      default:
        return kLength;
    }
  }

  // Kinds whose repeated values may arrive packed into one length-delimited value.
  bool Packable(ProtoKind kind)
  { return WireOf(kind) != kLength; }

  // --- Values ---

  json NonFinite(double value)
  { return std::isnan(value) ? "NaN" : value > 0 ? "Infinity" : "-Infinity"; }

  // A float in its shortest round-trip form: 1.1, not 1.100000023841858.
  json Float(float value)
  {
    if (!std::isfinite(value))
      return NonFinite(value);
    char buffer[32];
    if (const auto [end, ec] = std::to_chars(std::begin(buffer), std::end(buffer), value); ec == std::errc{}) {
      // Float from_chars needs macOS 26 in Apple's libc++; the JSON parser reads the shortest form back instead.
      if (auto parsed = json::parse(std::begin(buffer), end, nullptr, false); parsed.is_number())
        return parsed;
    }
    return static_cast<double>(value);
  }

  json Double(double value)
  { return std::isfinite(value) ? json(value) : NonFinite(value); }

  // RFC 3339 in UTC, with 0, 3, 6 or 9 fractional digits, as protobuf JSON writes a Timestamp.
  json Timestamp(std::string_view bytes)
  {
    int64_t seconds = 0;
    int32_t nanos   = 0;
    for (Reader reader(bytes); !reader.Done();) {
      const auto tag = reader.Varint();
      if (tag == (1 << 3 | kVarint))
        seconds = static_cast<int64_t>(reader.Varint());
      else if (tag == (2 << 3 | kVarint))
        nanos = static_cast<int32_t>(reader.Varint());
      else
        reader.Skip(tag & 7);
    }
    // protobuf's own range: 0001-01-01 to 9999-12-31.
    if (seconds < -62135596800 || seconds > 253402300799 || nanos < 0 || nanos > 999999999)
      throw Malformed{};
    const std::chrono::sys_seconds    time{std::chrono::seconds(seconds)};
    const auto                        day = std::chrono::floor<std::chrono::days>(time);
    const std::chrono::year_month_day date{day};
    const std::chrono::hh_mm_ss       clock{time - day};
    std::string                       fraction;
    if (nanos % 1000000 == 0 && nanos)
      fraction = std::format(".{:03}", nanos / 1000000);
    else if (nanos % 1000 == 0 && nanos)
      fraction = std::format(".{:06}", nanos / 1000);
    else if (nanos)
      fraction = std::format(".{:09}", nanos);
    return std::format("{:04}-{:02}-{:02}T{:02}:{:02}:{:02}{}Z", static_cast<int>(date.year()),
                       static_cast<unsigned>(date.month()), static_cast<unsigned>(date.day()), clock.hours().count(),
                       clock.minutes().count(), clock.seconds().count(), fraction);
  }

  class Converter
  {
  public:
    explicit Converter(ProtoJsonNotes& notes)
        : notes_(notes)
    {
    }

    json Message(std::string_view bytes, const ProtoMessage& message, int depth);

  private:
    json Value(Reader& reader, ProtoKind kind, int32_t message, ProtoKind inner, int depth);
    json Zero(ProtoKind kind);
    void MapEntry(std::string_view bytes, const ProtoMessage& owner, const ProtoField& field, json& map, int depth);

    static void Note(std::string& list, const std::string& name)
    {
      if (!std::format(", {},", list).contains(std::format(", {},", name)))
        list += (list.empty() ? "" : ", ") + name;
    }

    ProtoJsonNotes& notes_;
  };

  // The JSON of a field's zero, for a field without presence that the wire left out.
  json Converter::Zero(ProtoKind kind)
  {
    switch (kind) {
      case ProtoKind::kInt64:
      case ProtoKind::kUint64:
      case ProtoKind::kSint64:
      case ProtoKind::kFixed64:
      case ProtoKind::kSfixed64:
        return "0";
      case ProtoKind::kString:
      case ProtoKind::kBytes:
        return "";
      case ProtoKind::kBool:
        return false;
      case ProtoKind::kMessage:
      case ProtoKind::kTimestamp:
      case ProtoKind::kWrapper:
        return nullptr;
      default:
        return 0;
    }
  }

  // One value of `kind`, read with that kind's own wire type.
  json Converter::Value(Reader& reader, ProtoKind kind, int32_t message, ProtoKind inner, int depth)
  {
    switch (kind) {
      case ProtoKind::kInt64:
        return std::to_string(static_cast<int64_t>(reader.Varint()));
      case ProtoKind::kUint64:
        return std::to_string(reader.Varint());
      case ProtoKind::kInt32:
      case ProtoKind::kEnum:
        return static_cast<int32_t>(reader.Varint());
      case ProtoKind::kUint32:
        return static_cast<uint32_t>(reader.Varint());
      case ProtoKind::kSint32: {
        const auto value = static_cast<uint32_t>(reader.Varint());
        return static_cast<int32_t>(value >> 1) ^ -static_cast<int32_t>(value & 1);
      }
      case ProtoKind::kSint64: {
        const auto value = reader.Varint();
        return std::to_string(static_cast<int64_t>(value >> 1) ^ -static_cast<int64_t>(value & 1));
      }
      case ProtoKind::kBool:
        return reader.Varint() != 0;
      case ProtoKind::kFixed32:
        return reader.Fixed<uint32_t>();
      case ProtoKind::kFixed64:
        return std::to_string(reader.Fixed<uint64_t>());
      case ProtoKind::kSfixed32:
        return reader.Fixed<int32_t>();
      case ProtoKind::kSfixed64:
        return std::to_string(reader.Fixed<int64_t>());
      case ProtoKind::kFloat:
        return Float(reader.Fixed<float>());
      case ProtoKind::kDouble:
        return Double(reader.Fixed<double>());
      case ProtoKind::kString:
        return std::string(reader.Bytes());
      case ProtoKind::kBytes:
        return Base64(reader.Bytes());
      case ProtoKind::kMessage:
        return Message(reader.Bytes(), kProtoMessages[message], depth + 1);
      case ProtoKind::kTimestamp:
        return Timestamp(reader.Bytes());
      case ProtoKind::kWrapper: {
        // The wrapped value is field 1; an empty wrapper holds the value's zero.
        auto value = Zero(inner);
        for (Reader wrapper(reader.Bytes()); !wrapper.Done();) {
          const auto tag = wrapper.Varint();
          if (tag >> 3 == 1 && (tag & 7) == WireOf(inner))
            value = Value(wrapper, inner, -1, inner, depth);
          else
            wrapper.Skip(tag & 7);
        }
        return value;
      }
    }
    throw Malformed{};
  }

  // A map entry is a message of key (field 1) and value (field 2). Keys are written as text.
  void Converter::MapEntry(std::string_view bytes, const ProtoMessage& owner, const ProtoField& field, json& map,
                           int depth)
  {
    auto key   = Zero(field.inner);
    auto value = Zero(field.kind);
    for (Reader reader(bytes); !reader.Done();) {
      const auto tag  = reader.Varint();
      const auto wire = static_cast<uint32_t>(tag & 7);
      if (tag >> 3 == 1 && wire == WireOf(field.inner)) {
        key = Value(reader, field.inner, -1, field.inner, depth);
      } else if (tag >> 3 == 2 && wire == WireOf(field.kind)) {
        value = Value(reader, field.kind, field.message, field.inner, depth);
      } else {
        if (tag >> 3 <= 2)
          Note(notes_.skipped, std::format("{}.{}", owner.name, field.json_name));
        reader.Skip(wire);
      }
    }
    // A message value the entry left out is that message with every field at its zero.
    if (value.is_null() && field.kind == ProtoKind::kMessage)
      value = Message({}, kProtoMessages[field.message], depth + 1);
    map[key.is_string() ? key.get<std::string>() : key.dump()] = std::move(value);
  }

  json Converter::Message(std::string_view bytes, const ProtoMessage& message, int depth)
  {
    if (depth > kMaxDepth)
      throw Malformed{};
    const std::span fields(kProtoFields + message.first, message.count);
    auto            object = json::object();
    for (const auto& field : fields) {
      if (field.label == ProtoLabel::kRepeated)
        object[field.json_name] = json::array();
      else if (field.label == ProtoLabel::kMap)
        object[field.json_name] = json::object();
      else if (field.label == ProtoLabel::kSingle && !Zero(field.kind).is_null())
        object[field.json_name] = Zero(field.kind);
    }

    for (Reader reader(bytes); !reader.Done();) {
      const auto tag    = reader.Varint();
      const auto number = static_cast<uint32_t>(tag >> 3);
      const auto wire   = static_cast<uint32_t>(tag & 7);
      const auto found  = std::ranges::lower_bound(fields, number, {}, &ProtoField::number);
      // A field newer than the table is left out rather than guessed at, and named in the notes.
      if (found == fields.end() || found->number != number) {
        Note(notes_.unknown, std::format("{}#{}", message.name, number));
        reader.Skip(wire);
        continue;
      }
      const auto& field  = *found;
      auto&       slot   = object[field.json_name];
      const auto  before = reader;
      try {
        if (field.label == ProtoLabel::kMap && wire == kLength) {
          MapEntry(reader.Bytes(), message, field, slot, depth);
        } else if (field.label == ProtoLabel::kRepeated && wire == WireOf(field.kind)) {
          slot.push_back(Value(reader, field.kind, field.message, field.inner, depth));
        } else if (field.label == ProtoLabel::kRepeated && wire == kLength && Packable(field.kind)) {
          for (Reader packed(reader.Bytes()); !packed.Done();)
            slot.push_back(Value(packed, field.kind, field.message, field.inner, depth));
        } else if (field.label != ProtoLabel::kMap && field.label != ProtoLabel::kRepeated
                   && wire == WireOf(field.kind)) {
          // A singular message sent twice is merged by protobuf; the game never does, so the last one is kept.
          slot = Value(reader, field.kind, field.message, field.inner, depth);
        } else {
          // The schema moved on: this field keeps its zero and the rest is read.
          Note(notes_.skipped, std::format("{}.{}", message.name, field.json_name));
          reader.Skip(wire);
        }
      } catch (Malformed& malformed) {
        malformed.where = std::format("{}.{}{}{}", message.name, field.json_name, malformed.where.empty() ? "" : " > ",
                                      malformed.where);
        // A length-delimited value carries its own length. When only what is inside it is bad, that field alone
        // keeps its zero, as one the schema moved on from does. Bytes that end before the length they give leave
        // nothing to go on, so those still fail the message.
        auto next = before;
        if (wire != kLength)
          throw;
        try {
          next.Bytes();
        } catch (const Malformed&) {
          throw malformed;
        }
        Note(notes_.skipped, malformed.where);
        if (field.label == ProtoLabel::kSingle && !Zero(field.kind).is_null())
          slot = Zero(field.kind);
        else if (field.label != ProtoLabel::kRepeated && field.label != ProtoLabel::kMap)
          object.erase(field.json_name);
        reader = next;
      }
    }
    return object;
  }
} // namespace

std::optional<nlohmann::json> ProtoJson(std::string_view type, std::string_view bytes, std::string* error,
                                        ProtoJsonNotes* notes)
{
  const auto message = std::ranges::lower_bound(kProtoMessages, type, {},
                                                [](const ProtoMessage& m) { return std::string_view(m.name); });
  if (message == std::end(kProtoMessages) || type != message->name) {
    if (error)
      *error = std::format("{} is not in the protobuf table", type);
    return std::nullopt;
  }
  ProtoJsonNotes ignored;
  auto&          kept = notes ? *notes : ignored;
  kept                = {};
  try {
    return Converter(kept).Message(bytes, *message, 0);
  } catch (const Malformed& malformed) {
    if (error)
      *error = "malformed at " + (malformed.where.empty() ? std::string("its first fields") : malformed.where);
  } catch (const std::exception& e) {
    if (error)
      *error = e.what();
  }
  return std::nullopt;
}
} // namespace data_sync
