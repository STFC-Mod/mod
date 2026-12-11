// [config] dump_proto_schemas and [patches] protoschemahooks: writes the client's own protobuf schemas to
// community_patch_proto_schemas.binpb, a FileDescriptorSet with every file before the files that import it. The checked-in schemas in src/mod/game/proto are
// written by hand, and a wrong field type decodes silently as 0 or a garbled value; `zig build check-proto
// -Dgame-schemas=<file>` compares them with this dump. Sync sites can decode raw reports with the same file.

#include "config.h"
#include "features/features.h"
#include "file.h"

#include "game/server.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>

#include <cstdint>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace
{
// --- Descriptor set ---

constexpr std::string_view kProtoSchemasFile = "community_patch_proto_schemas.binpb";

std::optional<uint64_t> ReadSchemaVarint(std::string_view bytes, size_t& offset)
{
  uint64_t value = 0;
  for (int shift = 0; shift < 64 && offset < bytes.size(); shift += 7) {
    const auto byte = static_cast<uint8_t>(bytes[offset++]);
    value |= static_cast<uint64_t>(byte & 0x7f) << shift;
    if (!(byte & 0x80))
      return value;
  }
  return std::nullopt;
}

// Calls `visit(tag, payload)` for each length-delimited field of an encoded message. False when the bytes do not parse.
bool ForEachSchemaField(std::string_view proto, const std::function<void(uint64_t, std::string_view)>& visit)
{
  size_t offset = 0;
  while (offset < proto.size()) {
    const auto tag = ReadSchemaVarint(proto, offset);
    if (!tag)
      return false;
    size_t size = 0;
    switch (*tag & 7) {
    case 0:
      if (!ReadSchemaVarint(proto, offset))
        return false;
      break;
    case 1:
      size = 8;
      break;
    case 2: {
      const auto length = ReadSchemaVarint(proto, offset);
      if (!length)
        return false;
      size = static_cast<size_t>(*length);
      break;
    }
    case 5:
      size = 4;
      break;
    default:
      return false;
    }
    if (size > proto.size() - offset)
      return false;
    if ((*tag & 7) == 2)
      visit(*tag >> 3, proto.substr(offset, size));
    offset += size;
  }
  return true;
}

// FileDescriptorProto.dependency (field 3): the files this one imports. Empty when the bytes do not parse.
std::vector<std::string> SchemaDependencies(std::string_view proto)
{
  std::vector<std::string> dependencies;
  if (!ForEachSchemaField(proto, [&](uint64_t number, std::string_view payload) {
        if (number == 3)
          dependencies.emplace_back(payload);
      }))
    return {};
  return dependencies;
}

// FileDescriptorProto.name (field 1) when `bytes` parse as one and name a .proto file, else empty.
std::string SchemaName(std::string_view bytes)
{
  std::string name;
  const bool  parsed = ForEachSchemaField(bytes, [&](uint64_t number, std::string_view payload) {
    if (number == 1 && name.empty())
      name = payload;
  });
  return parsed && name.ends_with(".proto") ? name : std::string();
}

void AppendSchemaVarint(std::string& out, uint64_t value)
{
  for (; value >= 0x80; value >>= 7)
    out.push_back(static_cast<char>((value & 0x7f) | 0x80));
  out.push_back(static_cast<char>(value));
}

// A FileDescriptorSet of `files` (name to encoded FileDescriptorProto), each file after the ones it imports, so
// readers that build a pool file by file accept it. Imports the client did not register are left out.
std::string SchemaDescriptorSet(const std::map<std::string, std::string>& files)
{
  std::string           set;
  std::set<std::string> written;
  std::function<void(const std::string&)> write = [&](const std::string& name) {
    const auto file = files.find(name);
    if (file == files.end() || !written.insert(name).second)
      return;
    for (const auto& dependency : SchemaDependencies(file->second))
      write(dependency);
    set.push_back(static_cast<char>((1 << 3) | 2)); // FileDescriptorSet.file
    AppendSchemaVarint(set, file->second.size());
    set += file->second;
  };
  for (const auto& [name, proto] : files)
    write(name);
  return set;
}

// --- Dump ---

bool proto_schemas_dumped = false;
// Set while the dump reads descriptors, so the hook below only watches during it.
bool proto_schemas_dumping = false;
// Schemas the generated initializers decoded during the dump, by file name.
std::map<std::string, std::string> proto_schemas_decoded;

// In this client, descriptor.proto's own initializer throws (a NullReferenceException), and every game schema imports
// it through extensions.proto, so no game descriptor can be built. Each generated initializer decodes its schema with
// Convert.FromBase64String before it touches anything else, so the bytes are captured there instead. The client's
// compiler inlines that small wrapper into most initializers, so the hook sits on the decoder it calls.
il2cpp::Array<uint8_t>* Convert_FromBase64CharPtr_Hook(auto original, void* inputPtr, int32_t inputLength)
{
  auto* decoded = original(inputPtr, inputLength);
  if (!proto_schemas_dumping || !decoded)
    return decoded;
  const auto  bytes = il2cpp::Items(decoded);
  std::string proto(reinterpret_cast<const char*>(bytes.data()), bytes.size());
  if (auto name = SchemaName(proto); !name.empty())
    proto_schemas_decoded.try_emplace(std::move(name), std::move(proto));
  return decoded;
}

void DumpProtoSchemas()
{
  // Generated code names the holder of each file's descriptor after the file: Bookmarks.proto has
  // BookmarksReflection. Reading the property runs its class constructor, which builds the descriptor.
  std::map<std::string, std::string> files;
  proto_schemas_dumping = true;
  proto_schemas_decoded.clear();
  for (auto* klass : il2cpp::AllClasses()) {
    if (!il2cpp::ClassName(klass).ends_with("Reflection"))
      continue;
    auto* object     = il2cpp::StaticProperty(klass, "Descriptor");
    auto* descriptor = object ? static_cast<il2cpp::Object*>(object)->As<FileDescriptor>() : nullptr;
    auto* data       = descriptor ? descriptor->serializedData() : nullptr;
    if (!data || !data->bytes())
      continue;
    const auto bytes = data->Span();
    files.try_emplace(descriptor->Name(), reinterpret_cast<const char*>(bytes.data()), bytes.size());
  }
  proto_schemas_dumping = false;
  // Initializers that ran before the dump left a descriptor, read above; the rest were decoded during it.
  const auto built = files.size();
  files.merge(proto_schemas_decoded);
  proto_schemas_decoded.clear();
  if (files.empty()) {
    spdlog::warn("[ProtoSchemas] found no protobuf schemas in the client");
    return;
  }

  const auto    set  = SchemaDescriptorSet(files);
  const auto    path = File::Path(kProtoSchemasFile);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(set.data(), static_cast<std::streamsize>(set.size()));
  out.close();
  if (!out) {
    spdlog::error("[ProtoSchemas] could not write {}", kProtoSchemasFile);
    return;
  }
  spdlog::info("[ProtoSchemas] wrote {} schema files ({} KB) to {}; {} read from built descriptors", files.size(),
               set.size() / 1024, kProtoSchemasFile, built);
}

void ProtoSchemasFrame()
{
  if (!Config::Get().game.dump_proto_schemas) {
    proto_schemas_dumped = false;
    return;
  }
  if (proto_schemas_dumped)
    return;
  proto_schemas_dumped = true;
  DumpProtoSchemas();
}

bool InstallProtoSchemas()
{
  il2cpp::HookSet hooks("ProtoSchemas");
  IL2CPP_STAGE(hooks, SystemConvert::StaticMethod<il2cpp::Array<uint8_t>*(void*, int32_t)>("FromBase64CharPtr"),
               Convert_FromBase64CharPtr_Hook);
  return hooks.Commit();
}
} // namespace

const Feature kProtoSchemas{"ProtoSchemas", &Config::Patches::protoschemahooks, InstallProtoSchemas, ProtoSchemasFrame};
