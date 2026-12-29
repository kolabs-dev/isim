#pragma once
#import <Foundation/Foundation.h>
@protocol EAGLDrawable <NSObject>
@property(copy) NSDictionary *drawableProperties;
@end
FOUNDATION_EXPORT NSString *const kEAGLDrawablePropertyRetainedBacking, *const kEAGLDrawablePropertyColorFormat;
FOUNDATION_EXPORT NSString *const kEAGLColorFormatRGBA8, *const kEAGLColorFormatRGB565, *const kEAGLColorFormatSRGBA8;
