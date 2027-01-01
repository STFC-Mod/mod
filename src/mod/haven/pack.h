#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <span>
#include <string_view>
#include <vector>

// The index comes from this build, never from the optional file. Offsets and
// allocation sizes are fixed even for truncated or mismatched installations.
class HavenPack
{
  struct Entry {
    std::string_view name;
    size_t           offset, size;
    uint32_t         crc;
  };
#include "haven_index.inc"

  static uint32_t Checksum(std::span<const uint8_t> bytes)
  {
    static constexpr auto table = [] {
      std::array<uint32_t, 256> values{};
      for (uint32_t i = 0; i < values.size(); ++i) {
        auto n = i;
        for (int bit = 0; bit < 8; ++bit)
          n = (n >> 1) ^ ((n & 1) ? 0xedb88320u : 0u);
        values[i] = n;
      }
      return values;
    }();
    uint32_t crc = 0xffffffffu;
    for (auto byte : bytes)
      crc = table[(crc ^ byte) & 255] ^ (crc >> 8);
    return ~crc;
  }

  std::mutex                                           mutex_;
  std::ifstream                                        input_;
  std::array<std::vector<uint8_t>, std::size(entries)> cache_;
  std::array<bool, std::size(entries)>                 attempted_{};

public:
  bool Open(const std::filesystem::path& path)
  {
    std::lock_guard lock(mutex_);
    if (input_.is_open())
      return true;
    std::error_code error;
    const auto&     last = entries[std::size(entries) - 1];
    if (!std::filesystem::is_regular_file(path, error)
        || std::filesystem::file_size(path, error) != last.offset + last.size)
      return false;
    std::ifstream                      file(path, std::ios::binary);
    std::array<char, signature.size()> header{};
    if (!file.read(header.data(), header.size()) || std::string_view(header.data(), header.size()) != signature)
      return false;
    input_ = std::move(file);
    return true;
  }

  // Painting runs on a worker. Publish immutable, stable spans until exit.
  std::span<const uint8_t> Read(std::string_view name)
  {
    const auto* entry = std::ranges::find(entries, name, &Entry::name);
    if (entry == std::end(entries))
      return {};
    std::lock_guard lock(mutex_);
    if (!input_.is_open())
      return {};
    const auto index = entry - entries;
    auto&      bytes = cache_[index];
    if (!attempted_[index]) {
      attempted_[index] = true;
      std::vector<uint8_t> data(entry->size);
      input_.clear();
      if (input_.seekg(entry->offset) && input_.read(reinterpret_cast<char*>(data.data()), data.size())
          && Checksum(data) == entry->crc)
        bytes = std::move(data);
    }
    return bytes;
  }
};

inline HavenPack& HavenAssets()
{
  // Worker threads may still be unwinding when the game tears down the mod.
  static auto* pack = new HavenPack;
  return *pack;
}
