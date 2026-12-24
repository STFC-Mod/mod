#include "haven/bundle.h"

#include "text.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <concepts>
#include <cstring>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace
{
using Bytes = std::span<const uint8_t>;

[[noreturn]] void Refuse(const char* reason)
{ throw std::runtime_error(reason); }

Bytes Part(Bytes bytes, uint64_t offset, uint64_t size)
{
  if (offset > bytes.size() || size > bytes.size() - offset)
    Refuse("the bundle is cut short");
  return bytes.subspan(static_cast<size_t>(offset), static_cast<size_t>(size));
}

// Reads forward through `bytes`.
struct Reader {
  Bytes  bytes;
  size_t at         = 0;
  bool   big_endian = false;

  Bytes Take(uint64_t size)
  {
    const auto part = Part(bytes, at, size);
    at += part.size();
    return part;
  }
  template <typename T> T Number()
  {
    std::array<uint8_t, sizeof(T)> raw;
    std::ranges::copy(Take(sizeof(T)), raw.begin());
    if (big_endian)
      std::ranges::reverse(raw);
    return std::bit_cast<T>(raw);
  }
  // A count of things that take at least `size` bytes each.
  uint32_t Count(size_t size)
  {
    const auto count = Number<uint32_t>();
    if (at > bytes.size() || count > (bytes.size() - at) / size)
      Refuse("the bundle is cut short");
    return count;
  }
  std::string_view Text()
  {
    const auto rest = Part(bytes, at, bytes.size() - std::min(at, bytes.size()));
    const auto end  = std::ranges::find(rest, uint8_t{0});
    if (end == rest.end())
      Refuse("the bundle is cut short");
    const auto size = static_cast<size_t>(end - rest.begin());
    at += size + 1;
    return {reinterpret_cast<const char*>(rest.data()), size};
  }
  void Align(size_t to)
  { at = (at + to - 1) / to * to; }
};

// --- Archive ---

void DecompressLz4(Bytes from, std::vector<uint8_t>& to, uint64_t size)
{
  const size_t start = to.size(), end = start + static_cast<size_t>(size);
  Reader       reader{from};
  const auto   length = [&](size_t value) {
    if (value == 15)
      for (uint8_t more = 255; more == 255;)
        value += more = reader.Number<uint8_t>();
    return value;
  };
  while (reader.at < from.size()) {
    const auto token    = reader.Number<uint8_t>();
    const auto literals = reader.Take(length(token >> 4));
    if (literals.size() > end - to.size())
      Refuse("the bundle is damaged");
    to.insert(to.end(), literals.begin(), literals.end());
    if (reader.at == from.size())
      break;
    const size_t back = reader.Number<uint16_t>(), count = length(token & 15) + 4;
    if (back == 0 || back > to.size() - start || count > end - to.size())
      Refuse("the bundle is damaged");
    // The copy may run into what it has just written, which repeats it.
    for (size_t i = 0; i < count; ++i)
      to.push_back(to[to.size() - back]);
  }
  if (to.size() != end)
    Refuse("the bundle is damaged");
}

void Decompress(Bytes from, std::vector<uint8_t>& to, uint64_t size, uint32_t flags)
{
  switch (flags & 0x3F) {
    case 0:
      if (from.size() != size)
        Refuse("the bundle is damaged");
      to.insert(to.end(), from.begin(), from.end());
      break;
    case 2:
    case 3:
      DecompressLz4(from, to, size);
      break;
    default:
      Refuse("the bundle's compression is not supported");
  }
}

struct Archive {
  struct File {
    std::string path;
    uint64_t    offset = 0;
    uint64_t    size   = 0;
  };
  std::vector<uint8_t> data;
  std::vector<File>    files;

  Bytes Contents(const File& file) const
  { return Part(data, file.offset, file.size); }
};

Archive ReadArchive(Bytes file)
{
  constexpr uint32_t kIndexAtEnd = 0x80, kPaddedIndex = 0x200;
  constexpr uint64_t kLargest = 1ull << 30;

  Reader reader{.bytes = file, .big_endian = true};
  if (reader.Text() != "UnityFS")
    Refuse("not an asset bundle");
  const auto version = reader.Number<uint32_t>();
  reader.Text();
  reader.Text();
  reader.Number<uint64_t>();
  const auto packed_size = reader.Number<uint32_t>(), index_size = reader.Number<uint32_t>(),
             flags = reader.Number<uint32_t>();
  if (version >= 7)
    reader.Align(16);
  if (index_size > kLargest)
    Refuse("the bundle is damaged");
  std::vector<uint8_t> index_bytes;
  if (flags & kIndexAtEnd)
    Decompress(Part(file, file.size() - std::min<size_t>(packed_size, file.size()), packed_size), index_bytes,
               index_size, flags);
  else
    Decompress(reader.Take(packed_size), index_bytes, index_size, flags);
  if (flags & kPaddedIndex)
    reader.Align(16);

  Archive  archive;
  Reader   index{.bytes = index_bytes, .at = 16, .big_endian = true};
  uint64_t total = 0;
  struct Block {
    uint32_t size, packed;
    uint16_t flags;
  };
  std::vector<Block> blocks(index.Count(10));
  for (auto& block : blocks) {
    block.size   = index.Number<uint32_t>();
    block.packed = index.Number<uint32_t>();
    block.flags  = index.Number<uint16_t>();
    total += block.size;
  }
  if (total > kLargest)
    Refuse("the bundle is damaged");
  archive.data.reserve(static_cast<size_t>(total));
  for (const auto& block : blocks)
    Decompress(reader.Take(block.packed), archive.data, block.size, block.flags);
  archive.files.resize(index.Count(21));
  for (auto& entry : archive.files) {
    entry.offset = index.Number<uint64_t>();
    entry.size   = index.Number<uint64_t>();
    index.Number<uint32_t>();
    entry.path = index.Text();
  }
  return archive;
}

// --- Objects ---

// A type as the file describes it: its fields in order, each followed by its own fields one level deeper.
struct Field {
  std::string name;
  uint8_t     level   = 0;
  bool        array   = false; // holds a count, then that many of its second field
  bool        aligned = false; // is followed by padding to four bytes
  int32_t     size    = 0;     // or -1 when it varies
  size_t      end     = 0;     // the index after its last field
};
using Type = std::vector<Field>;

// A field of an object, and where it starts in the object's bytes.
struct Place {
  const Type* type  = nullptr;
  Bytes       bytes = {};
  size_t      field = 0;
  size_t      at    = 0;

  // The place after `field`, which starts at `from`.
  size_t After(size_t from, size_t index) const
  {
    const auto& here = (*type)[index];
    if (here.array) {
      Reader reader{bytes, from};
      if (index + 2 >= type->size())
        Refuse("the bundle is damaged");
      const auto   element = index + 2;
      const auto   count   = reader.Count(1);
      const size_t size    = static_cast<size_t>(std::max((*type)[element].size, 0));
      if (size) {
        reader.Take(uint64_t{count} * size);
        from = reader.at;
      } else {
        from = reader.at;
        for (uint32_t i = 0; i < count; ++i)
          from = After(from, element);
      }
    } else if (here.end == index + 1) {
      from += static_cast<size_t>(std::max(here.size, 0));
    } else {
      for (size_t child = index + 1; child < here.end; child = (*type)[child].end)
        from = After(from, child);
    }
    if (here.aligned)
      from = (from + 3) / 4 * 4;
    if (from > bytes.size() + 3)
      Refuse("the bundle is cut short");
    return from;
  }

  Place operator[](std::string_view name) const
  {
    size_t from = at;
    for (size_t child = field + 1; child < (*type)[field].end; child = (*type)[child].end) {
      if ((*type)[child].name == name)
        return {type, bytes, child, from};
      from = After(from, child);
    }
    Refuse("the bundle's types have changed");
  }

  template <typename T> T Number() const
  {
    if ((*type)[field].size != sizeof(T))
      Refuse("the bundle's types have changed");
    return Reader{bytes, at}.Number<T>();
  }

  // The places of an array's elements, whether the field is the array or, as for vectors and strings, only wraps it.
  std::vector<Place> Elements() const
  {
    const auto         array = ArrayField();
    Reader             reader{bytes, at};
    std::vector<Place> elements(reader.Count(1));
    size_t             from = reader.at;
    for (auto& element : elements) {
      element = {type, bytes, array + 2, from};
      from    = After(from, array + 2);
    }
    return elements;
  }

  // The contents of an array of bytes, or of a string.
  Bytes Raw() const
  {
    if ((*type)[ArrayField() + 2].size != 1)
      Refuse("the bundle's types have changed");
    Reader reader{bytes, at};
    return reader.Take(reader.Count(1));
  }
  std::string Text() const
  {
    const auto raw = Raw();
    return {raw.begin(), raw.end()};
  }

private:
  size_t ArrayField() const
  {
    const auto array = (*type)[field].array ? field : field + 1;
    if (array + 2 >= type->size() || !(*type)[array].array)
      Refuse("the bundle's types have changed");
    return array;
  }
};

constexpr int32_t kGameObject = 1, kTransform = 4, kTexture2D = 28, kMeshFilter = 33, kMesh = 43;

struct Object {
  int32_t kind = 0;
  Place   place;
};

struct ObjectFile {
  std::vector<Type>                   types;
  std::unordered_map<int64_t, Object> objects;
  std::vector<int64_t>                order;

  // The object a reference names, or null when that is none, in another file, or of another kind.
  const Object* Follow(const Place& reference, int32_t kind) const
  {
    if (reference["m_FileID"].Number<int32_t>() != 0)
      return nullptr;
    const auto found = objects.find(reference["m_PathID"].Number<int64_t>());
    return found == objects.end() || found->second.kind != kind ? nullptr : &found->second;
  }
};

Type ReadType(Reader& reader)
{
  // Names all Unity files share are numbers. These are the ones looked up here.
  const auto shared = [](uint32_t number) -> std::string {
    switch (number) {
      case 374:
        return "m_GameObject";
      case 427:
        return "m_Name";
      case 795:
        return "size";
      default:
        return "#" + std::to_string(number);
    }
  };
  const auto count     = reader.Count(32);
  const auto text_size = reader.Number<uint32_t>();
  auto       fields    = Reader{reader.Take(uint64_t{count} * 32)};
  const auto text      = reader.Take(text_size);

  Type type(count);
  for (auto& field : type) {
    fields.Number<uint16_t>();
    field.level = fields.Number<uint8_t>();
    field.array = (fields.Number<uint8_t>() & 1) != 0;
    fields.Number<uint32_t>();
    const auto name = fields.Number<uint32_t>();
    field.size      = fields.Number<int32_t>();
    fields.Number<int32_t>();
    field.aligned = (fields.Number<uint32_t>() & 0x4000) != 0;
    fields.Number<uint64_t>();
    field.name = name & 0x80000000u ? shared(name & 0x7FFFFFFFu) : std::string(Reader{text, name}.Text());
  }
  for (size_t i = 0; i < type.size(); ++i) {
    type[i].end = i + 1;
    while (type[i].end < type.size() && type[type[i].end].level > type[i].level)
      ++type[i].end;
  }
  return type;
}

ObjectFile ReadObjects(Bytes file)
{
  constexpr uint32_t kVersion = 22;
  constexpr int32_t  kScript  = 114;

  Reader header{.bytes = file, .at = 8, .big_endian = true};
  if (header.Number<uint32_t>() != kVersion)
    Refuse("the bundle's version is not supported");
  header.Number<uint32_t>();
  if (header.Number<uint8_t>() != 0)
    Refuse("the bundle's version is not supported");
  header.Take(3 + 4 + 8);
  const auto data_offset = header.Number<uint64_t>();
  const auto rest        = Part(file, data_offset, file.size() - std::min<uint64_t>(data_offset, file.size()));
  header.Number<uint64_t>();

  Reader reader{file, header.at};
  reader.Text();
  reader.Number<int32_t>();
  if (reader.Number<uint8_t>() == 0)
    Refuse("the bundle does not describe its types");

  ObjectFile           result;
  std::vector<int32_t> kinds(reader.Count(23));
  result.types.resize(kinds.size());
  for (size_t i = 0; i < kinds.size(); ++i) {
    kinds[i] = reader.Number<int32_t>();
    reader.Take(1 + 2);
    reader.Take(kinds[i] == kScript ? 32 : 16);
    result.types[i] = ReadType(reader);
    reader.Take(uint64_t{reader.Count(4)} * 4);
  }
  const auto count = reader.Count(24);
  for (uint32_t i = 0; i < count; ++i) {
    reader.Align(4);
    const auto id    = reader.Number<int64_t>();
    const auto start = reader.Number<uint64_t>();
    const auto size  = reader.Number<uint32_t>();
    const auto type  = reader.Number<uint32_t>();
    if (type >= kinds.size() || result.types[type].empty())
      Refuse("the bundle is damaged");
    result.objects[id] = {kinds[type], {&result.types[type], Part(rest, start, size)}};
    result.order.push_back(id);
  }
  return result;
}

// Data kept in a file of its own beside the objects, or nothing when it is not.
Bytes Streamed(const Archive& archive, const Place& stream)
{
  const auto path = stream["path"].Text();
  if (path.empty())
    return {};
  const auto name = path.substr(path.rfind('/') + 1);
  const auto file = std::ranges::find(archive.files, name, &Archive::File::path);
  if (file == archive.files.end())
    Refuse("the bundle lacks a part");
  return Part(archive.Contents(*file), stream["offset"].Number<uint64_t>(), stream["size"].Number<uint32_t>());
}

// --- Models ---

float HalfToFloat(uint16_t half)
{
  const int   exponent = (half >> 10) & 31;
  const auto  fraction = static_cast<float>(half & 1023);
  const float value    = exponent ? std::ldexp(fraction + 1024.0f, exponent - 25) : std::ldexp(fraction, -24);
  return half & 0x8000 ? -value : value;
}

// The first `parts` numbers of a vertex channel for every corner, or nothing for a model without that channel.
std::vector<float> ReadChannel(const Place& vertices, Bytes data, size_t channel, size_t parts)
{
  // By Unity's VertexAttributeFormat.
  constexpr std::array<uint8_t, 12> kSizes{4, 2, 1, 1, 2, 2, 1, 1, 2, 2, 4, 4};
  struct Channel {
    uint8_t stream, offset, format, parts;
  };
  std::vector<Channel> channels;
  for (const auto& place : vertices["m_Channels"].Elements()) {
    // The upper half of the dimension says what the numbers mean.
    channels.push_back({place["stream"].Number<uint8_t>(), place["offset"].Number<uint8_t>(),
                        place["format"].Number<uint8_t>(),
                        static_cast<uint8_t>(place["dimension"].Number<uint8_t>() & 15)});
    if (channels.back().format >= kSizes.size())
      Refuse("the bundle's models are not supported");
  }
  if (channel >= channels.size() || channels[channel].parts < parts)
    return {};
  const auto   wanted = channels[channel];
  const size_t count  = vertices["m_VertexCount"].Number<uint32_t>();
  size_t       start = 0, stride = 0;
  for (size_t stream = 0; stream <= wanted.stream; ++stream) {
    start  = (start + count * stride + 15) / 16 * 16;
    stride = 0;
    for (const auto& other : channels)
      if (other.stream == stream)
        stride += size_t{other.parts} * kSizes[other.format];
  }
  if (count > data.size())
    Refuse("the bundle is cut short");
  std::vector<float> values;
  values.reserve(count * parts);
  for (size_t corner = 0; corner < count; ++corner) {
    Reader reader{data, start + corner * stride + wanted.offset};
    for (size_t part = 0; part < parts; ++part) {
      switch (wanted.format) {
        case 0:
          values.push_back(reader.Number<float>());
          break;
        case 1:
          values.push_back(HalfToFloat(reader.Number<uint16_t>()));
          break;
        case 3:
          values.push_back(static_cast<float>(reader.Number<int8_t>()) / 127.0f);
          break;
        case 5:
          values.push_back(static_cast<float>(reader.Number<int16_t>()) / 32767.0f);
          break;
        default:
          Refuse("the bundle's models are not supported");
      }
    }
  }
  return values;
}

using Vector = std::array<float, 3>;

Vector Cross(const Vector& a, const Vector& b)
{ return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }

// The direction that `transform` and all its parents turn upward: what a normal's share of it says is how far it points
// up.
Vector UpwardIn(const ObjectFile& file, const Object* transform)
{
  std::vector<std::array<float, 4>> turns;
  // Parents never loop in a sound file.
  for (; transform && turns.size() < 64; transform = file.Follow(transform->place["m_Father"], kTransform)) {
    Reader reader{transform->place.bytes, transform->place["m_LocalRotation"].at};
    turns.push_back({reader.Number<float>(), reader.Number<float>(), reader.Number<float>(), reader.Number<float>()});
  }
  // Undoes the turns from the outside in.
  Vector up{0.0f, 1.0f, 0.0f};
  for (size_t i = turns.size(); i-- > 0;) {
    const auto&  turn = turns[i];
    const Vector axis{-turn[0], -turn[1], -turn[2]};
    auto         inner = Cross(axis, up);
    for (size_t k = 0; k < 3; ++k)
      inner[k] += turn[3] * up[k];
    const auto outer = Cross(axis, inner);
    for (size_t k = 0; k < 3; ++k)
      up[k] += 2.0f * outer[k];
  }
  return up;
}

HavenBundleModel ReadModel(const Archive& archive, const ObjectFile& file, const Place& mesh, const Object* transform)
{
  constexpr size_t kNormals = 1, kFirstUv = 4;
  constexpr auto   kTriangles = 0;

  HavenBundleModel model{.name = AsciiStrToLower(mesh["m_Name"].Text())};
  // Only some ships and asteroids are packed further.
  if (mesh["m_MeshCompression"].Number<uint8_t>() != 0)
    return model;
  const auto vertices = mesh["m_VertexData"];
  const auto streamed = Streamed(archive, mesh["m_StreamData"]);
  const auto data     = streamed.empty() ? vertices["m_DataSize"].Raw() : streamed;
  const auto normals  = ReadChannel(vertices, data, kNormals, 3);
  const auto uv       = ReadChannel(vertices, data, kFirstUv, 2);
  if (normals.empty() || uv.empty())
    return model;
  const auto up = UpwardIn(file, transform);
  for (size_t i = 0; i < normals.size(); i += 3)
    model.up.push_back(normals[i] * up[0] + normals[i + 1] * up[1] + normals[i + 2] * up[2]);
  for (size_t i = 0; i < uv.size(); i += 2)
    model.uv.push_back({uv[i], uv[i + 1]});

  const bool wide    = mesh["m_IndexFormat"].Number<int32_t>() != 0;
  const auto indices = mesh["m_IndexBuffer"].Raw();
  for (const auto& part : mesh["m_SubMeshes"].Elements()) {
    if (part["topology"].Number<int32_t>() != kTriangles)
      Refuse("the bundle's models are not supported");
    const auto count = part["indexCount"].Number<uint32_t>() / 3 * 3;
    const auto base  = part["baseVertex"].Number<uint32_t>();
    Reader     reader{Part(indices, part["firstByte"].Number<uint32_t>(), uint64_t{count} * (wide ? 4 : 2))};
    for (uint32_t i = 0; i < count; ++i) {
      const auto corner = base + (wide ? reader.Number<uint32_t>() : reader.Number<uint16_t>());
      if (corner >= model.up.size())
        Refuse("the bundle is damaged");
      model.triangles.push_back(corner);
    }
  }
  return model;
}

// Calls `visit` with each file of objects in the bundle.
void ForEachObjectFile(const Archive& archive, auto visit)
{
  for (const auto& file : archive.files)
    if (!file.path.ends_with(".resS") && !file.path.ends_with(".resource"))
      visit(ReadObjects(archive.Contents(file)));
}
} // namespace

HavenBundle ReadHavenBundle(Bytes bytes)
{
  const auto  archive = ReadArchive(bytes);
  HavenBundle bundle;
  ForEachObjectFile(archive, [&](const ObjectFile& file) {
    for (const auto id : file.order) {
      const auto& object = file.objects.at(id);
      if (object.kind == kTexture2D) {
        const auto& place    = object.place;
        const auto  streamed = Streamed(archive, place["m_StreamData"]);
        const auto  data     = streamed.empty() ? place["image data"].Raw() : streamed;
        bundle.textures.push_back({.name   = AsciiStrToLower(place["m_Name"].Text()),
                                   .width  = place["m_Width"].Number<int32_t>(),
                                   .height = place["m_Height"].Number<int32_t>(),
                                   .format = place["m_TextureFormat"].Number<int32_t>(),
                                   .data   = {data.begin(), data.end()}});
      } else if (object.kind == kMeshFilter) {
        const auto* mesh  = file.Follow(object.place["m_Mesh"], kMesh);
        const auto* owner = file.Follow(object.place["m_GameObject"], kGameObject);
        if (!mesh || !owner)
          continue;
        const Object* transform = nullptr;
        for (const auto& part : owner->place["m_Component"].Elements())
          if (!transform)
            transform = file.Follow(part["component"], kTransform);
        if (auto model = ReadModel(archive, file, mesh->place, transform); !model.up.empty())
          bundle.models.push_back(std::move(model));
      }
    }
  });
  return bundle;
}

std::vector<std::string> ReadHavenBundleTextureNames(Bytes bytes)
{
  const auto               archive = ReadArchive(bytes);
  std::vector<std::string> names;
  ForEachObjectFile(archive, [&](const ObjectFile& file) {
    for (const auto id : file.order)
      if (const auto& object = file.objects.at(id); object.kind == kTexture2D)
        names.push_back(AsciiStrToLower(object.place["m_Name"].Text()));
  });
  return names;
}
