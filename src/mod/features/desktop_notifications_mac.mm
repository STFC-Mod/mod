// macOS delivery for [ui] notify_banner_types and notify_private_message. Both use the game's bundle identity.
#include "features/desktop_notifications_mac.h"

#import <Foundation/Foundation.h>
#import <UserNotifications/UserNotifications.h>
#import <dispatch/dispatch.h>

#include <spdlog/spdlog.h>

#include <optional>
#include <utility>

namespace
{
UNUserNotificationCenter* MacDesktopNotificationCenter()
{
  if ([NSBundle mainBundle].bundleIdentifier.length == 0)
    return nil;
  @try {
    return [UNUserNotificationCenter currentNotificationCenter];
  } @catch (NSException*) {
    return nil;
  }
}

// Both kinds of notification share authorization, but retire their pending deliveries independently.
auto MacNotificationSelection()
{
  return std::pair{mac_banners::generation.load(std::memory_order_relaxed),
                   mac_banners::private_messages.load(std::memory_order_relaxed)};
}
} // namespace

void InitializeMacDesktopNotifications()
{
  // Called on the game thread. A new selection allows another attempt after a transient service error.
  static std::optional<std::pair<uint64_t, uint64_t>> requested;
  const auto selection = MacNotificationSelection();
  if (requested == selection)
    return;
  requested = selection;
  dispatch_async(dispatch_get_main_queue(), ^{
    @autoreleasepool {
      std::lock_guard lock(mac_banners::submission);
      if (MacNotificationSelection() != selection)
        return;
      UNUserNotificationCenter* center = MacDesktopNotificationCenter();
      if (!center) {
        spdlog::warn("[Toasts] macOS notification center unavailable for the game application");
        return;
      }
      [center requestAuthorizationWithOptions:UNAuthorizationOptionAlert
                             completionHandler:^(BOOL, NSError* error) {
        if (error)
          spdlog::warn("[Toasts] macOS notification authorization failed (code {})", error.code);
      }];
    }
  });
}

void EmitMacDesktopNotification(std::string_view title, std::string_view body, const std::atomic<uint64_t>& selection)
{
  InitializeMacDesktopNotifications();
  const auto generation = selection.load(std::memory_order_relaxed);
  @autoreleasepool {
    NSString* title_copy = [[NSString alloc] initWithBytes:title.data() length:title.size()
                                                encoding:NSUTF8StringEncoding];
    NSString* body_copy = [[NSString alloc] initWithBytes:body.data() length:body.size()
                                               encoding:NSUTF8StringEncoding];
    if (title_copy && body_copy) {
      dispatch_async(dispatch_get_main_queue(), ^{
        @autoreleasepool {
          UNUserNotificationCenter* center = MacDesktopNotificationCenter();
          if (!center || selection.load(std::memory_order_relaxed) != generation)
            return;
          [center getNotificationSettingsWithCompletionHandler:^(UNNotificationSettings* settings) {
            @autoreleasepool {
              if (selection.load(std::memory_order_relaxed) != generation)
                return;
              if (settings.authorizationStatus != UNAuthorizationStatusAuthorized
                  && settings.authorizationStatus != UNAuthorizationStatusProvisional)
                return;
              UNMutableNotificationContent* content = [[UNMutableNotificationContent alloc] init];
              content.title = title_copy;
              content.body = body_copy;
              UNNotificationRequest* request = [UNNotificationRequest requestWithIdentifier:[NSUUID UUID].UUIDString
                                                                                      content:content trigger:nil];
              {
                std::lock_guard lock(mac_banners::submission);
                if (selection.load(std::memory_order_relaxed) == generation) {
                  [center addNotificationRequest:request withCompletionHandler:^(NSError* error) {
                    static std::atomic_flag delivery_error_reported;
                    if (error && !delivery_error_reported.test_and_set(std::memory_order_relaxed))
                      spdlog::warn("[Toasts] macOS notification delivery failed (code {})", error.code);
                  }];
                }
              }
#if !__has_feature(objc_arc)
              [content release];
#endif
            }
          }];
        }
      });
    }
#if !__has_feature(objc_arc)
    [title_copy release];
    [body_copy release];
#endif
  }
}
