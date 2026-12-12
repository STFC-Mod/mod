#pragma once

#if __APPLE__
#include <string_view>

void InitializeMacDesktopNotifications();
void InvalidatePendingMacDesktopNotifications();
void EmitMacDesktopNotification(std::string_view title, std::string_view body);
#endif
