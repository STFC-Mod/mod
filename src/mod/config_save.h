#pragma once

#include <filesystem>
#include <string>
#include <string_view>

std::string ReadConfigText(const std::filesystem::path& path);
bool        ReplaceConfigText(const std::filesystem::path& path, std::string_view bytes, std::string_view expected);
