#pragma once
/* isim Core Media for C: the video dimensions and persistent track ID types, so C and Objective-C interfaces
   (AVFoundation's capture and editing) can name them. */
#include <CoreFoundation/CoreFoundation.h>
#if !defined(__swift__)
typedef int32_t CMPersistentTrackID;
enum { kCMPersistentTrackID_Invalid = 0 };
typedef struct { int32_t width; int32_t height; } CMVideoDimensions;
typedef struct opaqueCMFormatDescription *CMFormatDescriptionRef;
typedef CMFormatDescriptionRef CMVideoFormatDescriptionRef;
typedef uint32_t CMMediaType;
enum { kCMMediaType_Video = 'vide', kCMMediaType_Audio = 'soun',
       kCMPixelFormat_16LE555 = 'L555', kCMPixelFormat_16LE5551 = '5551', kCMPixelFormat_16LE565 = 'L565',
       kCMPixelFormat_24RGB = 24, kCMPixelFormat_32ARGB = 32, kCMPixelFormat_32BGRA = 'BGRA',
       kCMPixelFormat_422YpCbCr8 = '2vuy', kCMPixelFormat_422YpCbCr8_yuvs = 'yuvs' };
CF_EXTERN_C_BEGIN
CMMediaType CMFormatDescriptionGetMediaType(CMFormatDescriptionRef desc);
uint32_t CMFormatDescriptionGetMediaSubType(CMFormatDescriptionRef desc);
CMVideoDimensions CMVideoFormatDescriptionGetDimensions(CMVideoFormatDescriptionRef desc);
CF_EXTERN_C_END
#endif
