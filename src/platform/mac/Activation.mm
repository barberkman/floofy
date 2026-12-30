#include "platform/Activation.h"

#import <AppKit/AppKit.h>

@interface FloofyReopenHandler : NSObject
@end

@implementation FloofyReopenHandler {
@public
    std::function<void()> then;
}

- (void)handle:(NSAppleEventDescriptor *)event reply:(NSAppleEventDescriptor *)reply
{
    then();
}

@end

namespace Activation {

void allowOtherProcessToFront()
{
}

void whenOpenedAgain(std::function<void()> then)
{
    static FloofyReopenHandler *handler = [[FloofyReopenHandler alloc] init];
    handler->then = std::move(then);
    // While it starts, AppKit puts a handler of its own there, so this one comes after that.
    [NSNotificationCenter.defaultCenter addObserverForName:NSApplicationDidFinishLaunchingNotification object:nil queue:nil
                                                usingBlock:^(NSNotification *) {
        [NSAppleEventManager.sharedAppleEventManager setEventHandler:handler andSelector:@selector(handle:reply:)
                                                       forEventClass:kCoreEventClass andEventID:kAEReopenApplication];
    }];
}

void keepResponsive()
{
    static id activity = nil; // for as long as Floofy runs
    if (!activity) {
        activity = [NSProcessInfo.processInfo
            beginActivityWithOptions:NSActivityUserInitiatedAllowingIdleSystemSleep | NSActivityLatencyCritical
                              reason:@"Keyboard and mouse input must not be late"];
    }
}

} // namespace Activation
