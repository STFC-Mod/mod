// macOS delivery for [ui] notify_banner_types. Authorization and posting use the game's bundle identity.
#include "features/desktop_notifications_mac.h"

#import <Foundation/Foundation.h>
#import <UserNotifications/UserNotifications.h>
#import <dispatch/dispatch.h>

#include <spdlog/spdlog.h>

#include <optional>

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
} // namespace

void InitializeMacDesktopNotifications()
{
  // Called on the game thread. A new selection allows another attempt after a transient service error.
  static std::optional<uint64_t> requested;
  const auto generation = mac_banners::generation.load(std::memory_order_relaxed);
  if (requested == generation)
    return;
  requested = generation;
  dispatch_async(dispatch_get_main_queue(), ^{
    @autoreleasepool {
      std::lock_guard lock(mac_banners::submission);
      if (mac_banners::generation.load(std::memory_order_relaxed) != generation)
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

void EmitMacDesktopNotification(std::string_view title, std::string_view body)
{
  InitializeMacDesktopNotifications();
  const auto generation = mac_banners::generation.load(std::memory_order_relaxed);
  @autoreleasepool {
    NSString* title_copy = [[NSString alloc] initWithBytes:title.data() length:title.size()
                                                encoding:NSUTF8StringEncoding];
    NSString* body_copy = [[NSString alloc] initWithBytes:body.data() length:body.size()
                                               encoding:NSUTF8StringEncoding];
    if (title_copy && body_copy) {
      dispatch_async(dispatch_get_main_queue(), ^{
        @autoreleasepool {
          UNUserNotificationCenter* center = MacDesktopNotificationCenter();
          if (!center || mac_banners::generation.load(std::memory_order_relaxed) != generation)
            return;
          [center getNotificationSettingsWithCompletionHandler:^(UNNotificationSettings* settings) {
            @autoreleasepool {
              if (mac_banners::generation.load(std::memory_order_relaxed) != generation)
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
                if (mac_banners::generation.load(std::memory_order_relaxed) == generation) {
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
