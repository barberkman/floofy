#include "platform/Permissions.h"

#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>

namespace Permissions {

bool has(Kind kind)
{
    return kind == Input ? AXIsProcessTrusted() : CGPreflightScreenCaptureAccess();
}

void request(Kind kind)
{
    static bool asked[2] = {};
    if (asked[kind]) {
        // macOS asks only once, so show where it can be changed.
        NSString *page = kind == Input ? @"Privacy_Accessibility" : @"Privacy_ScreenCapture";
        NSString *address = [@"x-apple.systempreferences:com.apple.preference.security?" stringByAppendingString:page];
        [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:address]];
        return;
    }
    asked[kind] = true;
    if (kind == Input)
        AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef) @{ (__bridge NSString *) kAXTrustedCheckOptionPrompt: @YES });
    else
        CGRequestScreenCaptureAccess();
}

} // namespace Permissions
