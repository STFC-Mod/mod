#pragma once

#include <future>
#include <string>

// Asks for a PNG or JPEG file with the system's file dialog, titled `title`, without stopping the game. The path is
// absolute and UTF-8; it is empty when the player cancels, and the future throws when the dialog cannot open.
std::future<std::string> PickImageFile(std::string title);
