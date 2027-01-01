#include "haven/bioluminescent_files.h"
#include "haven/borg_files.h"
#include "haven/bundle.h"
#include "haven/desert_files.h"
#include "haven/footprint.h"
#include "haven/snow.h"
#include "haven/texture.h"
#include "haven/theme_file.h"
#include "haven/winter_files.h"

#undef NDEBUG
#include <cassert>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>

namespace
{
// A 4 wide, 8 high texture: mipmaps of 4x8, 2x4, 1x2 and 1x1, which take 2, 1, 1 and 1 blocks.
std::vector<uint8_t> MakeFile(const char* format, size_t block_size)
{
  std::vector<uint8_t> file(128 + 5 * block_size);
  const auto           put = [&](size_t offset, int32_t value) { std::memcpy(file.data() + offset, &value, 4); };
  std::memcpy(file.data(), "DDS ", 4);
  put(12, 8);
  put(16, 4);
  put(28, 4);
  std::memcpy(file.data() + 84, format, 4);
  for (size_t i = 128; i < file.size(); ++i)
    file[i] = static_cast<uint8_t>(i - 128);
  return file;
}

void TestDxt1()
{
  const auto image = ReadHavenThemeImage(MakeFile("DXT1", 8));
  assert(image && image->width == 4 && image->height == 8 && !image->alpha);
  const std::vector<uint8_t> expected{
      8,  9,  10, 11, 15, 14, 13, 12, // the lower block of the first level comes first, its rows mirrored
      0,  1,  2,  3,  7,  6,  5,  4,  //
      16, 17, 18, 19, 23, 22, 21, 20, // four rows
      24, 25, 26, 27, 29, 28, 30, 31, // two rows: only those swap
      32, 33, 34, 35, 36, 37, 38, 39, // one row
  };
  assert(image->data == expected);
}

void TestDxt5()
{
  const auto image = ReadHavenThemeImage(MakeFile("DXT5", 16));
  assert(image && image->alpha && image->data.size() == 80);
  // The second level: 12 bits of alpha indices for each row, mirrored, then the colour rows.
  uint64_t before = 0, after = 0;
  for (int i = 0; i < 6; ++i)
    before |= uint64_t(34 + i) << (8 * i);
  std::memcpy(&after, image->data.data() + 32 + 2, 6);
  for (int row = 0; row < 4; ++row)
    assert(((before >> (12 * row)) & 0xFFF) == ((after >> (12 * (3 - row))) & 0xFFF));
  assert(image->data[32] == 32 && image->data[33] == 33);
  assert(image->data[32 + 12] == 47 && image->data[32 + 15] == 44);
}

void TestRefused()
{
  const auto good = MakeFile("DXT1", 8);
  for (size_t size = 0; size < good.size(); ++size)
    assert(!ReadHavenThemeImage(std::span(good).first(size)));
  const auto with = [&](size_t offset, int32_t value) {
    auto file = good;
    std::memcpy(file.data() + offset, &value, 4);
    return file;
  };
  assert(!ReadHavenThemeImage(with(0, 0)));     // not a DDS file
  assert(!ReadHavenThemeImage(with(12, 6)));    // not a power of two
  assert(!ReadHavenThemeImage(with(12, -8)));   //
  assert(!ReadHavenThemeImage(with(16, 8192))); // too large
  assert(!ReadHavenThemeImage(with(28, 1)));    // no mipmaps
  assert(!ReadHavenThemeImage(MakeFile("DXT3", 16)));
}

void TestModels()
{
  // Three corners of 12 floats, numbered in file order, and one triangle.
  const auto make = [](int32_t corners, std::vector<int32_t> triangles) {
    std::vector<uint8_t> file(12 + corners * 48 + triangles.size() * 4);
    const auto           count = static_cast<int32_t>(triangles.size());
    std::memcpy(file.data(), "HVM1", 4);
    std::memcpy(file.data() + 4, &corners, 4);
    std::memcpy(file.data() + 8, &count, 4);
    for (int32_t i = 0; i < corners * 12; ++i) {
      const auto value = static_cast<float>(i);
      std::memcpy(file.data() + 12 + i * 4, &value, 4);
    }
    if (count)
      std::memcpy(file.data() + 12 + corners * 48, triangles.data(), triangles.size() * 4);
    return file;
  };
  const auto good  = make(3, {0, 1, 2});
  const auto model = ReadHavenThemeModel(good);
  assert(model && model->positions.size() == 3 && model->triangles == (std::vector<int32_t>{0, 1, 2}));
  assert((model->positions[1] == std::array{3.0f, 4.0f, 5.0f}));
  assert((model->normals[0] == std::array{9.0f, 10.0f, 11.0f}));
  assert((model->tangents[2] == std::array{26.0f, 27.0f, 28.0f, 29.0f}));
  assert((model->uv[2] == std::array{34.0f, 35.0f}));

  const auto empty = ReadHavenThemeModel(make(0, {}));
  assert(empty && empty->triangles.empty());

  for (size_t size = 0; size < good.size(); ++size)
    assert(!ReadHavenThemeModel(std::span(good).first(size)));
  auto longer = good;
  longer.push_back(0);
  assert(!ReadHavenThemeModel(longer));
  assert(!ReadHavenThemeModel(make(3, {0, 1, 3})));
  assert(!ReadHavenThemeModel(make(3, {0, -1, 2})));
  assert(!ReadHavenThemeModel(make(3, {0, 1})));
  const auto with = [&](size_t offset, int32_t value) {
    auto file = good;
    std::memcpy(file.data() + offset, &value, 4);
    return file;
  };
  assert(!ReadHavenThemeModel(with(0, 0)));
  for (const int32_t count : {-1, -3, 65536, 0x7FFFFFFF}) {
    assert(!ReadHavenThemeModel(with(4, count)));
    assert(!ReadHavenThemeModel(with(8, count)));
  }
}

void TestBuiltIn()
{
  // The features look a file up by its name alone.
  std::set<std::string_view> names;
  for (const auto files : {HavenWinterFiles(), HavenBorgFiles(), HavenBioluminescentFiles(), HavenDesertFiles()}) {
    assert(!files.empty());
    for (const auto& file : files) {
      assert(names.insert(file.name).second);
      if (file.name.ends_with(".mesh")) {
        const auto model = ReadHavenThemeModel(file.bytes);
        assert(model && !model->triangles.empty());
      } else {
        assert(file.name.ends_with(".dds") && ReadHavenThemeImage(file.bytes));
      }
    }
  }
}

void TestBuiltOver()
{
  const HavenFootprint roads[] = {{60.0f, 60.0f, 60.0f, 60.0f}, {180.0f, 60.0f, 60.0f, 60.0f}};
  assert(HavenBuiltOver(roads, {60.0f, 60.0f, 10.0f, 10.0f}));   // on it
  assert(HavenBuiltOver(roads, {120.0f, 60.0f, 0.0f, 0.0f}));    // where two tiles meet
  assert(HavenBuiltOver(roads, {250.0f, 60.0f, 50.0f, 50.0f}));  // through its foot
  assert(!HavenBuiltOver(roads, {280.0f, 60.0f, 50.0f, 50.0f})); // only its branches reach over
  assert(!HavenBuiltOver(roads, {60.0f, -120.0f, 50.0f, 50.0f}));
  assert(!HavenBuiltOver({}, {60.0f, 60.0f, 10.0f, 10.0f}));
  // A building is larger than what it stands on.
  const HavenFootprint building[] = {{0.0f, 0.0f, 300.0f, 240.0f}};
  assert(HavenBuiltOver(building, {100.0f, -90.0f, 30.0f, 30.0f}));
  assert(!HavenBuiltOver(building, {100.0f, -290.0f, 30.0f, 30.0f}));
}

// --- Painting ---

void TestTextures()
{
  HavenPicture picture{.size = 8};
  for (size_t i = 0; i < 64; ++i) {
    const auto shade = static_cast<float>(i % 8) / 7.0f;
    picture.texels.push_back({shade, shade * 0.5f, 0.2f, 1.0f - shade});
  }
  const auto packed = PackHavenTexture(picture);
  // 8, 4, 2 and 1 texels: 4, 1, 1 and 1 blocks.
  assert(packed.width == 8 && packed.height == 8 && packed.alpha && packed.data.size() == 7 * 16);
  const auto unpacked = UnpackHavenTexture(8, 8, 12, packed.data);
  assert(unpacked);
  for (size_t i = 0; i < 64; ++i)
    for (size_t part = 0; part < 4; ++part)
      assert(std::abs(unpacked->texels[i][part] - picture.texels[i][part]) < 0.06f);

  for (auto& texel : picture.texels)
    texel[3] = 1.0f;
  const auto opaque = PackHavenTexture(picture);
  assert(!opaque.alpha && opaque.data.size() == 7 * 8 && UnpackHavenTexture(8, 8, 10, opaque.data));

  // BC7 in its sixth mode: 7 bits for each end of each colour, then the shared lowest bits. Both ends are the same
  // here.
  std::vector<uint8_t> block(16);
  size_t               at  = 0;
  const auto           put = [&](int value, int bits) {
    for (int i = 0; i < bits; ++i, ++at)
      block[at / 8] |= static_cast<uint8_t>(((value >> i) & 1) << (at % 8));
  };
  put(1 << 6, 7);
  for (const int value : {100, 50, 25, 127})
    for (int end = 0; end < 2; ++end)
      put(value, 7);
  put(3, 2);
  const auto bc7 = UnpackHavenTexture(4, 4, 25, block);
  assert(bc7);
  for (const auto& texel : bc7->texels)
    assert(std::lround(texel[0] * 255) == 201 && std::lround(texel[1] * 255) == 101 && std::lround(texel[2] * 255) == 51
           && texel[3] == 1.0f);

  assert(!UnpackHavenTexture(8, 8, 12, std::span(packed.data).first(63)));
  assert(!UnpackHavenTexture(8, 4, 12, packed.data));
  assert(!UnpackHavenTexture(6, 6, 12, packed.data));
  assert(!UnpackHavenTexture(8, 8, 4, packed.data));
}

struct Writer {
  std::vector<uint8_t> bytes = {};
  bool                 big   = false;

  template <typename T> void Put(T value)
  {
    std::array<uint8_t, sizeof(T)> raw;
    std::memcpy(raw.data(), &value, sizeof(T));
    if (big)
      std::ranges::reverse(raw);
    bytes.insert(bytes.end(), raw.begin(), raw.end());
  }
  void Text(std::string_view text)
  {
    bytes.insert(bytes.end(), text.begin(), text.end());
    bytes.push_back(0);
  }
  void Align(size_t to)
  { bytes.resize((bytes.size() + to - 1) / to * to); }
  void Append(std::span<const uint8_t> more)
  { bytes.insert(bytes.end(), more.begin(), more.end()); }
  // An array of bytes, with the padding after it.
  void Block(std::span<const uint8_t> more)
  {
    Put(static_cast<uint32_t>(more.size()));
    Append(more);
    Align(4);
  }
  void Name(std::string_view text)
  { Block({reinterpret_cast<const uint8_t*>(text.data()), text.size()}); }
  void Reference(int64_t object)
  {
    Put(int32_t{0});
    Put(object);
  }
};

struct TestField {
  uint8_t          level;
  std::string_view name;
  int32_t          size;
  bool             array = false;
};

// The fields of a type, in the form Unity writes. Arrays are aligned.
void PutType(Writer& to, int32_t kind, std::vector<TestField> fields)
{
  fields.insert(fields.begin(), {0, "Base", -1});
  Writer names;
  to.Put(kind);
  to.Append(std::vector<uint8_t>(3 + 16));
  to.Put(static_cast<uint32_t>(fields.size()));
  size_t text = 0;
  for (const auto& field : fields)
    text += field.name.size() + 1;
  to.Put(static_cast<uint32_t>(text));
  for (const auto& field : fields) {
    to.Put(uint16_t{1});
    to.Put(field.level);
    to.Put(static_cast<uint8_t>(field.array));
    to.Put(uint32_t{0});
    to.Put(static_cast<uint32_t>(names.bytes.size()));
    to.Put(field.size);
    to.Put(int32_t{0});
    to.Put(field.array ? uint32_t{0x4000} : uint32_t{0});
    to.Put(uint64_t{0});
    names.Text(field.name);
  }
  to.Append(names.bytes);
  to.Put(uint32_t{0});
}

// A bundle with a white 16x16 texture and a flat square that wears its lower left quarter. The square faces up, or to
// the side with `tipped`.
std::vector<uint8_t> MakeBundle(std::string_view texture_name, bool tipped)
{
  const TestField name = {1, "m_Name", -1, true}, count = {2, "size", 4}, byte = {2, "data", 1};
  const auto      stream      = std::vector<TestField>{{1, "m_StreamData", -1}, {2, "offset", 8}, {2, "size", 4},
                                                       {2, "path", -1, true},   {3, "size", 4},   {3, "data", 1}};
  const auto      with_stream = [&](std::vector<TestField> fields) {
    fields.insert(fields.end(), stream.begin(), stream.end());
    return fields;
  };
  const auto reference = [](uint8_t level, std::string_view field) {
    return std::vector<TestField>{{level, field, 12},
                                  {static_cast<uint8_t>(level + 1), "m_FileID", 4},
                                  {static_cast<uint8_t>(level + 1), "m_PathID", 8}};
  };
  const auto join = [](std::vector<TestField> a, const std::vector<TestField>& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
  };

  Writer meta;
  meta.Text("6000.0.59f2");
  meta.Put(int32_t{2});
  meta.Put(uint8_t{1});
  meta.Put(uint32_t{5});
  PutType(meta, 28,
          with_stream({name,
                       count,
                       byte,
                       {1, "m_Width", 4},
                       {1, "m_Height", 4},
                       {1, "m_TextureFormat", 4},
                       {1, "image data", -1, true},
                       count,
                       byte}));
  PutType(meta, 43,
          with_stream({name,
                       count,
                       byte,
                       {1, "m_SubMeshes", -1, true},
                       count,
                       {2, "data", 16},
                       {3, "firstByte", 4},
                       {3, "indexCount", 4},
                       {3, "topology", 4},
                       {3, "baseVertex", 4},
                       {1, "m_MeshCompression", 1},
                       {1, "m_Padding", 3},
                       {1, "m_IndexFormat", 4},
                       {1, "m_IndexBuffer", -1, true},
                       count,
                       byte,
                       {1, "m_VertexData", -1},
                       {2, "m_VertexCount", 4},
                       {2, "m_Channels", -1, true},
                       {3, "size", 4},
                       {3, "data", 4},
                       {4, "stream", 1},
                       {4, "offset", 1},
                       {4, "format", 1},
                       {4, "dimension", 1},
                       {2, "m_DataSize", -1, true},
                       {3, "size", 4},
                       {3, "data", 1}}));
  PutType(meta, 33, join(reference(1, "m_GameObject"), reference(1, "m_Mesh")));
  PutType(meta, 1, join({{1, "m_Component", -1, true}, count, {2, "data", 12}}, reference(3, "component")));
  PutType(meta, 4, join({{1, "m_LocalRotation", 16}}, reference(1, "m_Father")));

  std::vector<Writer> objects(5);
  const auto          no_stream = [](Writer& to) {
    to.Put(uint64_t{0});
    to.Put(uint32_t{0});
    to.Name("");
  };
  HavenPicture white{.size = 16};
  white.texels.assign(256, {1.0f, 1.0f, 1.0f, 1.0f});
  objects[0].Name(texture_name);
  for (const int32_t value : {16, 16, 10})
    objects[0].Put(value);
  objects[0].Block(PackHavenTexture(white).data);
  no_stream(objects[0]);

  auto& mesh = objects[1];
  mesh.Name("Square");
  mesh.Put(uint32_t{1});
  for (const uint32_t value : {0, 6, 0, 0})
    mesh.Put(value);
  mesh.Put(uint32_t{0});
  mesh.Put(int32_t{0});
  Writer indices, corners;
  for (const uint16_t index : {0, 1, 2, 0, 2, 3})
    indices.Put(index);
  mesh.Block(indices.bytes);
  mesh.Put(uint32_t{4});
  // Normals as half floats, then texture coordinates as floats.
  mesh.Put(uint32_t{5});
  for (int channel = 0; channel < 5; ++channel) {
    const std::array<uint8_t, 4> values = channel == 1   ? std::array<uint8_t, 4>{0, 0, 1, 0x34}
                                          : channel == 4 ? std::array<uint8_t, 4>{0, 8, 0, 2}
                                                         : std::array<uint8_t, 4>{};
    mesh.Append(values);
  }
  for (const auto [u, v] : {std::pair{0.0f, 0.0f}, {0.0f, 0.5f}, {0.5f, 0.5f}, {0.5f, 0.0f}}) {
    for (const uint16_t half : {0, 0x3C00, 0, 0})
      corners.Put(half);
    corners.Put(u);
    corners.Put(v);
  }
  mesh.Block(corners.bytes);
  no_stream(mesh);

  objects[2].Reference(4);
  objects[2].Reference(2);
  objects[3].Put(uint32_t{1});
  objects[3].Reference(5);
  // A quarter turn about x.
  const float half = std::sqrt(0.5f);
  for (const float value : {tipped ? half : 0.0f, 0.0f, 0.0f, tipped ? half : 1.0f})
    objects[4].Put(value);
  objects[4].Reference(0);

  Writer data;
  meta.Put(static_cast<uint32_t>(objects.size()));
  for (size_t i = 0; i < objects.size(); ++i) {
    // The file's header takes 48 bytes.
    while ((meta.bytes.size() + 48) % 4)
      meta.Put(uint8_t{0});
    meta.Put(static_cast<int64_t>(i + 1));
    meta.Put(static_cast<uint64_t>(data.bytes.size()));
    meta.Put(static_cast<uint32_t>(objects[i].bytes.size()));
    meta.Put(static_cast<uint32_t>(i));
    data.Append(objects[i].bytes);
    data.Align(16);
  }
  Writer file{.big = true};
  file.Append(std::vector<uint8_t>(8));
  file.Put(uint32_t{22});
  file.Put(uint32_t{0});
  file.Append(std::vector<uint8_t>(4 + 4 + 8));
  file.Put(static_cast<uint64_t>(48 + meta.bytes.size()));
  file.Put(uint64_t{0});
  file.Append(meta.bytes);
  file.Append(data.bytes);

  // LZ4 of nothing but literals.
  Writer packed;
  packed.Put(uint8_t{0xF0});
  size_t rest = file.bytes.size() - 15;
  for (; rest >= 255; rest -= 255)
    packed.Put(uint8_t{255});
  packed.Put(static_cast<uint8_t>(rest));
  packed.Append(file.bytes);

  Writer index{.big = true};
  index.Append(std::vector<uint8_t>(16));
  index.Put(uint32_t{1});
  index.Put(static_cast<uint32_t>(file.bytes.size()));
  index.Put(static_cast<uint32_t>(packed.bytes.size()));
  index.Put(uint16_t{3});
  index.Put(uint32_t{1});
  index.Put(uint64_t{0});
  index.Put(static_cast<uint64_t>(file.bytes.size()));
  index.Put(uint32_t{4});
  index.Text("CAB-test");

  Writer bundle{.big = true};
  bundle.Text("UnityFS");
  bundle.Put(uint32_t{8});
  bundle.Text("5.x.x");
  bundle.Text("6000.0.59f2");
  bundle.Put(uint64_t{0});
  bundle.Put(static_cast<uint32_t>(index.bytes.size()));
  bundle.Put(static_cast<uint32_t>(index.bytes.size()));
  bundle.Put(uint32_t{0x240});
  bundle.Align(16);
  bundle.Append(index.bytes);
  bundle.Align(16);
  bundle.Append(packed.bytes);
  return bundle.bytes;
}

void TestBundles()
{
  const auto good   = MakeBundle("Texture_PB_1_Diff", false);
  const auto bundle = ReadHavenBundle(good);
  assert(bundle.textures.size() == 1 && bundle.textures[0].name == "texture_pb_1_diff");
  assert(bundle.textures[0].width == 16 && bundle.textures[0].format == 10);
  assert(bundle.models.size() == 1 && bundle.models[0].name == "square");
  assert(bundle.models[0].triangles == (std::vector<uint32_t>{0, 1, 2, 0, 2, 3}));
  assert((bundle.models[0].uv[2] == std::array{0.5f, 0.5f}));
  for (const float up : bundle.models[0].up)
    assert(up == 1.0f);
  for (const float up : ReadHavenBundle(MakeBundle("a", true)).models.at(0).up)
    assert(std::abs(up) < 1e-5f);
  assert(ReadHavenBundleTextureNames(good) == std::vector<std::string>{"texture_pb_1_diff"});

  const auto refused = [](std::span<const uint8_t> file) {
    try {
      ReadHavenBundle(file);
      return false;
    } catch (const std::runtime_error&) {
      return true;
    }
  };
  for (size_t size = 0; size < good.size(); ++size)
    assert(refused(std::span(good).first(size)));
  // Damage may go unnoticed, but must do no harm.
  std::minstd_rand random(1);
  for (int round = 0; round < 3000; ++round) {
    auto damaged = good;
    for (int i = 0; i < 3; ++i)
      damaged[random() % damaged.size()] = static_cast<uint8_t>(random());
    refused(damaged);
  }
}

void TestPainting()
{
  namespace fs     = std::filesystem;
  const auto cache = fs::temp_directory_path() / ("haven-theme-" + std::to_string(std::random_device{}()));
  const auto put   = [&](const char* bundle, std::span<const uint8_t> bytes) {
    fs::create_directories(cache / bundle / "0");
    std::ofstream(cache / bundle / "0" / "__data", std::ios::binary)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  };
  put("prefab_planetary_1_textures", MakeBundle("roof_diff", false));
  put("prefab_planetary_2_textures", MakeBundle("wall_diff", true));
  put("prefab_planetary_3_textures", std::vector<uint8_t>(100));
  put("textures", MakeBundle("unrelated", false));

  HavenPainter painter(cache, HavenCover::kSnow);
  assert((painter.Names() == std::vector<std::string>{"roof_diff", "wall_diff"}));
  assert(painter.Together("roof_diff") == std::vector<std::string>{"roof_diff"});
  // How blue a texel is against its red tells snow from the white below it.
  const auto tint = [&](const char* name, size_t x, size_t y) {
    const auto images = painter.Paint(name);
    assert(images.size() == 1 && images[0].first == name);
    const auto picture = UnpackHavenTexture(images[0].second.width, images[0].second.height, 10, images[0].second.data);
    const auto& texel  = picture->texels[y * picture->size + x];
    return texel[2] - texel[0];
  };
  assert(tint("roof_diff", 3, 3) > 0.1f);
  assert(tint("roof_diff", 12, 12) < 0.02f);
  assert(tint("roof_diff", 3, 12) < 0.02f);
  assert(tint("wall_diff", 3, 3) < 0.02f);

  // The others can be painted too: sand is redder than what it covers, and night darkens what nothing grows on.
  const auto part = [&](HavenCover cover, const char* name, size_t x, size_t y) {
    const auto images = HavenPainter(cache, cover).Paint(name);
    assert(images.size() == 1 && images[0].first == name);
    const auto& image   = images[0].second;
    const auto  picture = UnpackHavenTexture(image.width, image.height, image.alpha ? 12 : 10, image.data);
    return picture->texels[y * picture->size + x];
  };
  const auto sand = part(HavenCover::kSand, "roof_diff", 3, 3);
  assert(sand[0] > sand[2] + 0.2f);
  // Only where something faces up.
  assert(part(HavenCover::kSand, "wall_diff", 3, 3)[0] > 0.95f);
  assert(part(HavenCover::kMoss, "wall_diff", 3, 3)[0] < 0.5f);
  assert(part(HavenCover::kPlating, "roof_diff", 3, 3)[0] < 0.5f);

  assert(FindHavenCaches(cache) == std::vector{cache});
  fs::remove_all(cache);
  assert(HavenPainter(cache, HavenCover::kSnow).Names().empty());
  assert(FindHavenCaches(cache).empty() && FindHavenCaches({}).empty());

  // Two games beside each other, one of them installed twice.
  fs::create_directories(cache / "Other Ltd_Game" / "textures");
  fs::create_directories(cache / "Company Ltd__Old" / "prefab_planetary_1_textures");
  fs::create_directories(cache / "Company Ltd__New" / "prefab_planetary_1_textures");
  fs::last_write_time(cache / "Company Ltd__Old", fs::file_time_type::clock::now() - std::chrono::hours(1));
  assert((FindHavenCaches(cache) == std::vector{cache / "Company Ltd__New", cache / "Company Ltd__Old"}));
  fs::remove_all(cache);
}
} // namespace

int main()
{
  TestDxt1();
  TestDxt5();
  TestRefused();
  TestModels();
  TestBuiltIn();
  TestBuiltOver();
  TestTextures();
  TestBundles();
  TestPainting();
  std::cout << "Haven theme files passed\n";
}
