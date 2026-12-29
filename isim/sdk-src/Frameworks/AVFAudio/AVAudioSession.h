#pragma once
#import <Foundation/Foundation.h>
#if !defined(__swift__)
NS_ASSUME_NONNULL_BEGIN
typedef NSString *AVAudioSessionCategory NS_TYPED_EXTENSIBLE_ENUM;
typedef NSString *AVAudioSessionMode NS_TYPED_EXTENSIBLE_ENUM;
typedef NSString *AVAudioSessionPort NS_TYPED_EXTENSIBLE_ENUM;
FOUNDATION_EXPORT AVAudioSessionCategory const AVAudioSessionCategoryAmbient, AVAudioSessionCategorySoloAmbient, AVAudioSessionCategoryPlayback,
    AVAudioSessionCategoryRecord, AVAudioSessionCategoryPlayAndRecord, AVAudioSessionCategoryMultiRoute;
FOUNDATION_EXPORT AVAudioSessionMode const AVAudioSessionModeDefault, AVAudioSessionModeGameChat, AVAudioSessionModeMoviePlayback,
    AVAudioSessionModeSpokenAudio, AVAudioSessionModeVoiceChat, AVAudioSessionModeVideoChat, AVAudioSessionModeVideoRecording,
    AVAudioSessionModeMeasurement, AVAudioSessionModeVoicePrompt;
FOUNDATION_EXPORT AVAudioSessionPort const AVAudioSessionPortBuiltInSpeaker, AVAudioSessionPortBuiltInReceiver, AVAudioSessionPortBuiltInMic,
    AVAudioSessionPortHeadphones, AVAudioSessionPortHeadsetMic, AVAudioSessionPortBluetoothA2DP, AVAudioSessionPortBluetoothHFP,
    AVAudioSessionPortBluetoothLE, AVAudioSessionPortCarAudio, AVAudioSessionPortAirPlay, AVAudioSessionPortHDMI, AVAudioSessionPortUSBAudio,
    AVAudioSessionPortLineOut, AVAudioSessionPortLineIn;
FOUNDATION_EXPORT NSNotificationName const AVAudioSessionInterruptionNotification, AVAudioSessionRouteChangeNotification,
    AVAudioSessionMediaServicesWereResetNotification, AVAudioSessionSilenceSecondaryAudioHintNotification;
FOUNDATION_EXPORT NSString * const AVAudioSessionInterruptionTypeKey, * const AVAudioSessionInterruptionOptionKey,
    * const AVAudioSessionRouteChangeReasonKey, * const AVAudioSessionRouteChangePreviousRouteKey;
typedef NS_OPTIONS(NSUInteger, AVAudioSessionCategoryOptions) {
    AVAudioSessionCategoryOptionMixWithOthers = 0x1, AVAudioSessionCategoryOptionDuckOthers = 0x2, AVAudioSessionCategoryOptionAllowBluetooth = 0x4,
    AVAudioSessionCategoryOptionDefaultToSpeaker = 0x8, AVAudioSessionCategoryOptionInterruptSpokenAudioAndMixWithOthers = 0x11,
    AVAudioSessionCategoryOptionAllowBluetoothA2DP = 0x20, AVAudioSessionCategoryOptionAllowAirPlay = 0x40,
    AVAudioSessionCategoryOptionOverrideMutedMicrophoneInterruption = 0x80,
};
typedef NS_ENUM(NSUInteger, AVAudioSessionRouteSharingPolicy) {
    AVAudioSessionRouteSharingPolicyDefault = 0, AVAudioSessionRouteSharingPolicyLongFormAudio = 1,
    AVAudioSessionRouteSharingPolicyLongForm __attribute__((deprecated("use AVAudioSessionRouteSharingPolicyLongFormAudio"))) = 1,
    AVAudioSessionRouteSharingPolicyIndependent = 2, AVAudioSessionRouteSharingPolicyLongFormVideo = 3,
};
typedef NS_OPTIONS(NSUInteger, AVAudioSessionSetActiveOptions) { AVAudioSessionSetActiveOptionNotifyOthersOnDeactivation = 1 };

@interface AVAudioSessionPortDescription : NSObject
@property (readonly, nonatomic) AVAudioSessionPort portType;
@property (readonly, nonatomic) NSString *portName;
@property (readonly, nonatomic) NSString *UID;
@end
@interface AVAudioSessionRouteDescription : NSObject
@property (readonly, nonatomic) NSArray<AVAudioSessionPortDescription *> *inputs;
@property (readonly, nonatomic) NSArray<AVAudioSessionPortDescription *> *outputs;
@end
typedef NS_ENUM(NSInteger, AVAudioSessionErrorCode) {
    AVAudioSessionErrorCodeNone = 0, AVAudioSessionErrorCodeResourceNotAvailable = 0x21726573
};
typedef NS_ENUM(NSUInteger, AVAudioSessionInterruptionType) {
    AVAudioSessionInterruptionTypeEnded = 0, AVAudioSessionInterruptionTypeBegan = 1
};
@interface AVAudioSession : NSObject
+ (AVAudioSession *)sharedInstance;
- (BOOL)setPreferredSampleRate:(double)sampleRate error:(NSError **)outError;
@property (readonly) AVAudioSessionCategory category;
@property (readonly) AVAudioSessionMode mode;
@property (readonly) AVAudioSessionCategoryOptions categoryOptions;
- (BOOL)setCategory:(AVAudioSessionCategory)category error:(NSError **)outError;
- (BOOL)setCategory:(AVAudioSessionCategory)category withOptions:(AVAudioSessionCategoryOptions)options error:(NSError **)outError;
- (BOOL)setCategory:(AVAudioSessionCategory)category mode:(AVAudioSessionMode)mode options:(AVAudioSessionCategoryOptions)options error:(NSError **)outError;
- (BOOL)setMode:(AVAudioSessionMode)mode error:(NSError **)outError;
- (BOOL)setCategory:(AVAudioSessionCategory)category mode:(AVAudioSessionMode)mode routeSharingPolicy:(AVAudioSessionRouteSharingPolicy)policy
            options:(AVAudioSessionCategoryOptions)options error:(NSError **)outError;
@property (readonly) AVAudioSessionRouteSharingPolicy routeSharingPolicy;
@property (readonly) BOOL prefersNoInterruptionsFromSystemAlerts;
- (BOOL)setPrefersNoInterruptionsFromSystemAlerts:(BOOL)inValue error:(NSError **)outError;
@property (readonly) BOOL prefersEchoCancelledInput API_AVAILABLE(ios(18.2));
- (BOOL)setPrefersEchoCancelledInput:(BOOL)value error:(NSError **)error API_AVAILABLE(ios(18.2));
@property (readonly, getter=isEchoCancelledInputEnabled) BOOL echoCancelledInputEnabled API_AVAILABLE(ios(18.2));
@property (readonly, getter=isEchoCancelledInputAvailable) BOOL echoCancelledInputAvailable API_AVAILABLE(ios(18.2));
- (BOOL)setActive:(BOOL)active error:(NSError **)outError;
- (BOOL)setActive:(BOOL)active withOptions:(AVAudioSessionSetActiveOptions)options error:(NSError **)outError;
@property (readonly) float outputVolume;
@property (readonly) double sampleRate;
@property (readonly) NSInteger outputNumberOfChannels;
@property (readonly, getter=isOtherAudioPlaying) BOOL otherAudioPlaying;
@property (readonly) BOOL secondaryAudioShouldBeSilencedHint;
@property (readonly) AVAudioSessionRouteDescription *currentRoute;
@end
NS_ASSUME_NONNULL_END
#endif
