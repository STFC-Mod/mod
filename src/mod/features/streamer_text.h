#pragma once

// What streamer mode shows in place of identifying text. Free of game types so tests can drive it.

#include <cstddef>
#include <string>
#include <string_view>

// The first and last few characters of an id, with stars between. Short ids are all stars.
inline std::string MaskId(std::string_view id)
{
  constexpr size_t kShown = 4;
  if (id.size() <= kShown * 2)
    return std::string(id.size(), '*');
  return std::string(id.substr(0, kShown)) + std::string(id.size() - kShown * 2, '*')
         + std::string(id.substr(id.size() - kShown));
}

// The first character of a name, whole even when it takes more than one UTF-8 byte.
inline std::string FirstLetter(std::string_view name)
{
  if (name.empty())
    return {};
  size_t length = 1;
  while (length < name.size() && (static_cast<unsigned char>(name[length]) & 0xC0) == 0x80)
    ++length;
  return std::string(name.substr(0, length));
}

// `text` with every `from` replaced by `to`. Unchanged when `from` is empty.
inline std::string ReplaceAll(std::string_view text, std::string_view from, std::string_view to)
{
  std::string result;
  if (from.empty())
    return std::string(text);
  size_t start = 0;
  for (size_t found = text.find(from); found != std::string_view::npos; found = text.find(from, start)) {
    result.append(text.substr(start, found - start)).append(to);
    start = found + from.size();
  }
  return result.append(text.substr(start));
}
