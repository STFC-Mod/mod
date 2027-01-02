#pragma once

// Text helpers that never touch the game, so the tests can use them: ASCII case and trimming for settings, server
// timestamps, ship name matching and search box matching.

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

constexpr std::string_view StripAsciiWhitespace(std::string_view str)
{
  constexpr std::string_view kSpace = " \t\n\r\f\v";
  while (!str.empty() && kSpace.contains(str.front()))
    str.remove_prefix(1);
  while (!str.empty() && kSpace.contains(str.back()))
    str.remove_suffix(1);
  return str;
}

constexpr std::string AsciiStrToUpper(std::string_view s)
{
  std::string str(s);
  for (auto& c : str)
    if (c >= 'a' && c <= 'z')
      c = static_cast<char>(c - 'a' + 'A');
  return str;
}

constexpr std::string AsciiStrToLower(std::string_view s)
{
  std::string str(s);
  for (auto& c : str)
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c - 'A' + 'a');
  return str;
}

// Splits on `delimiter`, trims each piece, and drops the empty ones: "a, ,b" -> {"a", "b"}.
constexpr std::vector<std::string> StrSplit(std::string_view input, char delimiter)
{
  std::vector<std::string> result;
  for (const auto piece : std::views::split(input, delimiter))
    if (const auto token = StripAsciiWhitespace(std::string_view(piece)); !token.empty())
      result.emplace_back(token);
  return result;
}

// Standard base64 with padding, as protobuf JSON writes bytes.
constexpr std::string Base64(std::string_view bytes)
{
  constexpr std::string_view kDigits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string                text;
  text.reserve((bytes.size() + 2) / 3 * 4);
  for (size_t i = 0; i < bytes.size(); i += 3) {
    const size_t   left  = bytes.size() - i;
    const uint32_t group = static_cast<uint32_t>(static_cast<uint8_t>(bytes[i])) << 16
                           | (left > 1 ? static_cast<uint32_t>(static_cast<uint8_t>(bytes[i + 1])) << 8 : 0)
                           | (left > 2 ? static_cast<uint32_t>(static_cast<uint8_t>(bytes[i + 2])) : 0);
    text += kDigits[group >> 18];
    text += kDigits[group >> 12 & 63];
    text += left > 1 ? kDigits[group >> 6 & 63] : '=';
    text += left > 2 ? kDigits[group & 63] : '=';
  }
  return text;
}

// Seconds since the Unix epoch for a "YYYY-MM-DDTHH:MM:SS" server timestamp, which is UTC. A fraction or
// zone suffix after the seconds is ignored.
inline std::optional<int64_t> ParseUtcTimestamp(std::string_view timestamp)
{
  using namespace std::chrono;
  // Field widths and the separator that follows each one.
  constexpr std::array<std::pair<size_t, char>, 6> kFields{{{4, '-'}, {2, '-'}, {2, 'T'}, {2, ':'}, {2, ':'}, {2, 0}}};
  std::array<int, 6>                               values{};
  for (size_t i = 0; i < kFields.size(); ++i) {
    const auto [width, separator] = kFields[i];
    if (timestamp.size() < width)
      return std::nullopt;
    const auto [end, error] = std::from_chars(timestamp.data(), timestamp.data() + width, values[i]);
    if (error != std::errc{} || end != timestamp.data() + width)
      return std::nullopt;
    timestamp.remove_prefix(width);
    if (separator) {
      if (timestamp.empty() || timestamp.front() != separator)
        return std::nullopt;
      timestamp.remove_prefix(1);
    }
  }
  const auto [year_, month_, day_, hour, minute, second] = values;
  const year_month_day date{std::chrono::year{year_}, std::chrono::month(static_cast<unsigned>(month_)),
                            std::chrono::day(static_cast<unsigned>(day_))};
  // 60 allows a leap second.
  if (!date.ok() || hour > 23 || minute > 59 || second > 60)
    return std::nullopt;
  const auto time = sys_days{date} + hours{hour} + minutes{minute} + seconds{second};
  return time.time_since_epoch() / seconds{1};
}

// Ship names for pinned_ships and the instant_warp_* filters are compared as words, so a setting can name a ship
// by its last words: "Athena" matches "Academy Athena". Names are normalized first: upper case, '_' and '-' as
// spaces, '.' and '\'' dropped, single spaces, no leading "USS": "U.S.S. Enterprise-D" -> "ENTERPRISE D".
inline std::string NormalizeShipName(std::string_view name)
{
  std::string normalized;
  normalized.reserve(name.size());
  for (char c : AsciiStrToUpper(name)) {
    if (c == '.' || c == '\'')
      continue;
    if (c == '_' || c == '-')
      c = ' ';
    if (c == ' ' && (normalized.empty() || normalized.back() == ' '))
      continue;
    normalized.push_back(c);
  }
  if (normalized.ends_with(' '))
    normalized.pop_back();
  if (normalized.starts_with("USS "))
    normalized.erase(0, 4);
  return normalized;
}

inline std::vector<std::string> ShipNameWords(std::string_view name)
{
  // Normalized names have single spaces and none at either end, so no word is empty.
  std::vector<std::string> words;
  for (const auto word : std::views::split(NormalizeShipName(name), ' '))
    words.emplace_back(std::string_view(word));
  return words;
}

// Whether `pattern` is the last words of `name`; both from ShipNameWords.
inline bool ShipNameMatches(std::span<const std::string> name, std::span<const std::string> pattern)
{ return !pattern.empty() && std::ranges::ends_with(name, pattern); }

// Lower case with ASCII punctuation and symbols dropped, for search matching: "K't'inga" -> "ktinga". Letters, digits,
// whitespace and non-ASCII bytes stay, with accented Latin and Cyrillic capitals in lower case too.
constexpr std::string SearchText(std::string_view text)
{
  std::string result;
  for (char c : AsciiStrToLower(text))
    if (static_cast<unsigned char>(c) >= 0x80 || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' '
        || c == '\t')
      result.push_back(c);
  for (size_t i = 0; i + 1 < result.size(); ++i) {
    const auto lead = static_cast<unsigned char>(result[i]), last = static_cast<unsigned char>(result[i + 1]);
    // U+00C0 to U+00DE but the multiplication sign, and U+0410 to U+041F: the small letter is 32 further.
    if ((lead == 0xC3 && last >= 0x80 && last <= 0x9E && last != 0x97)
        || (lead == 0xD0 && last >= 0x90 && last <= 0x9F)) {
      result[i + 1] = static_cast<char>(last + 0x20);
    } else if (lead == 0xD0 && ((last >= 0x80 && last <= 0x8F) || (last >= 0xA0 && last <= 0xAF))) {
      // U+0400 to U+040F and U+0420 to U+042F have theirs under the next lead byte.
      result[i]     = static_cast<char>(0xD1);
      result[i + 1] = static_cast<char>(last >= 0xA0 ? last - 0x20 : last + 0x10);
    }
  }
  return result;
}

// Search box matching: every word of `query` appears somewhere in `text`, ignoring ASCII case and symbols, so
// "temp shard" finds "Temporal Shard" and "ktinga" finds "K't'inga Scale". A query with no words matches everything.
inline bool SearchMatches(std::string_view text, std::string_view query)
{
  const auto haystack = SearchText(text);
  return std::ranges::all_of(StrSplit(SearchText(query), ' '),
                             [&haystack](const std::string& word) { return haystack.contains(word); });
}
