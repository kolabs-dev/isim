#pragma once
#if !defined(__swift__)
#import <UIKit/UIInteraction.h>
typedef NS_OPTIONS(NSUInteger, GCUIEventTypes) {
    GCUIEventTypeGamepad = 1 << 0,
    GCUIEventTypeStylus = 1 << 1,
};
API_AVAILABLE(ios(17.0))
@interface GCEventInteraction : NSObject <UIInteraction>
@property (nonatomic) GCUIEventTypes handledEventTypes API_AVAILABLE(ios(18.0));
@end
#endif
