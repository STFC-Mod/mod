#pragma once

#include <filesystem>
#include <string>
#include <string_view>

std::string ReadConfigText(const std::filesystem::path& path);
bool        ReplaceConfigText(const std::filesystem::path& path, std::string_view bytes, std::string_view expected);
#if _WIN32
bool RestoreConfigBackupIfMissing(const std::filesystem::path& destination, const std::filesystem::path& backup,
                                  std::string_view expected);
#endif
