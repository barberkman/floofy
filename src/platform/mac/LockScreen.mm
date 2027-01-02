#include "LockScreen.h"

#include "CfPtr.h"

#include <CoreGraphics/CoreGraphics.h>

#import <Foundation/Foundation.h>

namespace LockScreen {

bool isUp()
{
    @autoreleasepool {
        const CfPtr<CFDictionaryRef> session(CGSessionCopyCurrentDictionary());
        return session && [((__bridge NSDictionary *) session.get())[@"CGSSessionScreenIsLocked"] boolValue];
    }
}

} // namespace LockScreen
