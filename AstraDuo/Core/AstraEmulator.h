/*
 * Astra Duo iPhone — session de jeu : fil d'émulation, cadence, affichage
 * Metal, son AVAudioEngine, états et sauvegardes.
 * GPL-3.0-or-later.
 */
#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>
#import "astra_layout.h"

NS_ASSUME_NONNULL_BEGIN

@protocol AstraEmulatorDelegate <NSObject>
/* Toujours appelés sur le fil principal. */
- (void)emulatorDidStart;
- (void)emulatorDidFailWithMessage:(NSString *)message NS_SWIFT_NAME(emulatorDidFail(message:));
- (void)emulatorShowMessage:(NSString *)message NS_SWIFT_NAME(emulatorShow(message:));
- (void)emulatorDidUpdateFramesPerSecond:(double)fps NS_SWIFT_NAME(emulatorDidUpdate(fps:));
@end

@interface AstraSessionConfig : NSObject
@property (nonatomic, copy) NSString *corePath;
@property (nonatomic, copy) NSString *romPath;
@property (nonatomic, copy) NSString *systemDirectory;
@property (nonatomic, copy) NSString *saveDirectory;
@property (nonatomic, copy) NSString *stateDirectory;
@property (nonatomic, copy) NSString *logPath;
@property (nonatomic, copy) NSString *system;
@property (nonatomic, copy) NSDictionary<NSString *, NSString *> *options;
@property (nonatomic) BOOL resume;
@property (nonatomic) BOOL autoSaveAllowed;
@property (nonatomic) BOOL hardwareRendering; /* moteur Vulkan (GameCube, 3DS) */
@end

@interface AstraEmulator : NSObject

@property (nonatomic, weak, nullable) id<AstraEmulatorDelegate> delegate;
@property (nonatomic, readonly) BOOL started;
@property (nonatomic, readonly) BOOL paused;

- (instancetype)initWithConfig:(AstraSessionConfig *)config layer:(CAMetalLayer *)layer NS_SWIFT_NAME(init(config:layer:));

- (void)start;
- (void)pause;
/* Met en pause et attend que le moteur ait rendu la main (arrière-plan). */
- (void)pauseAndWait;
- (void)resume;
/* Écrit la sauvegarde de cartouche et la reprise, décharge le moteur. */
- (void)stopWithCompletion:(void (^)(void))completion NS_SWIFT_NAME(stop(completion:));

- (void)saveStateNamed:(NSString *)name completion:(void (^)(BOOL ok))completion NS_SWIFT_NAME(saveState(named:completion:));
- (void)loadStateNamed:(NSString *)name completion:(void (^)(BOOL ok))completion NS_SWIFT_NAME(loadState(named:completion:));
- (void)saveBackgroundState;
- (void)resetGame;

- (void)setOption:(NSString *)key value:(NSString *)value NS_SWIFT_NAME(setOption(_:value:));
- (void)setFastForward:(BOOL)fast;
- (void)setVolume:(float)volume;
- (void)setSmoothFilter:(BOOL)smooth;

/* Disposition des écrans (points) et taille de la vue. */
- (void)updateLayout:(const astra_layout *)layout viewSize:(CGSize)size scale:(CGFloat)scale NS_SWIFT_NAME(update(layout:viewSize:scale:));

- (NSString *)diagnostic;

@end

NS_ASSUME_NONNULL_END
