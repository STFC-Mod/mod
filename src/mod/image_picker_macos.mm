// PickImageFile on macOS.
#include "image_picker.h"

#import <AppKit/AppKit.h>

#include <memory>

std::future<std::string> PickImageFile(std::string title)
{
  auto result = std::make_shared<std::promise<std::string>>();
  auto future = result->get_future();
  // Later on the main queue, so the panel does not open in the middle of a game frame.
  dispatch_async(dispatch_get_main_queue(), ^{
    @autoreleasepool {
      NSOpenPanel* panel            = [NSOpenPanel openPanel];
      panel.title                   = [NSString stringWithUTF8String:title.c_str()];
      panel.canChooseFiles          = YES;
      panel.canChooseDirectories    = NO;
      panel.allowsMultipleSelection = NO;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
      panel.allowedFileTypes = @[ @"png", @"jpg", @"jpeg" ];
#pragma clang diagnostic pop
      [panel beginWithCompletionHandler:^(NSModalResponse response) {
        const char* path = response == NSModalResponseOK ? panel.URL.path.UTF8String : nullptr;
        result->set_value(path ? path : "");
      }];
    }
  });
  return future;
}
