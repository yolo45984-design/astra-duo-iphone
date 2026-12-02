/*
 * Astra Duo iPhone — session de jeu.
 * Un fil dédié charge le moteur libretro, l'exécute à sa cadence native,
 * affiche chaque image avec Metal (textures logicielles ou images Vulkan
 * exportées par MoltenVK) et alimente AVAudioEngine par un anneau sans verrou.
 * GPL-3.0-or-later.
 */
#import "AstraEmulator.h"

#import <AVFoundation/AVFoundation.h>
#import <Metal/Metal.h>
#import <UIKit/UIKit.h>

#include <mach/mach_time.h>
#include <os/lock.h>
#include <stdatomic.h>

#include "AstraJIT.h"
#include "astra_audio.h"
#include "astra_core.h"
#include "astra_vulkan.h"

typedef struct
{
   float dst[4];
   float src[4];
} QuadUniforms;

static _Atomic(double) g_core_rate = 48000.0;
static _Atomic(double) g_out_rate = 48000.0;
static _Atomic(float) g_volume = 1.0f;
static _Atomic(bool) g_fast = false;
static _Atomic(bool) g_smooth = false;

@implementation AstraSessionConfig
@end

@interface AstraEmulator ()
- (void)presentSoftware:(const uint32_t *)bgra width:(unsigned)w height:(unsigned)h;
- (void)presentHardwareWidth:(unsigned)w height:(unsigned)h;
- (void)postMessage:(NSString *)text;
@end

/* ---------- services de plateforme pour le frontal C ---------- */

static void plat_video_sw(void *ctx, const uint32_t *bgra, unsigned w, unsigned h)
{
   [(__bridge AstraEmulator *)ctx presentSoftware:bgra width:w height:h];
}

static void plat_video_hw(void *ctx, unsigned w, unsigned h)
{
   [(__bridge AstraEmulator *)ctx presentHardwareWidth:w height:h];
}

static void plat_video_dupe(void *ctx)
{
   (void)ctx;
}

static bool plat_hw_request(void *ctx, const struct retro_hw_render_callback *cb)
{
   (void)ctx;
   return cb && cb->context_type == RETRO_HW_CONTEXT_VULKAN;
}

static void plat_hw_negotiation(void *ctx, const struct retro_hw_render_context_negotiation_interface *iface)
{
   (void)ctx;
   astra_vk_set_negotiation(iface);
}

static const struct retro_hw_render_interface *plat_hw_interface(void *ctx)
{
   (void)ctx;
   return astra_vk_interface();
}

static bool plat_exec_alloc(void *ctx, struct retro_exec_mem_alloc *a)
{
   (void)ctx;
   return astra_exec_mem_alloc(a);
}

static bool plat_exec_free(void *ctx, struct retro_exec_mem_free *f)
{
   (void)ctx;
   return astra_exec_mem_free(f);
}

static bool plat_jit_capable(void *ctx)
{
   (void)ctx;
   return astra_jit_capable_query();
}

static void plat_av_changed(void *ctx, const struct retro_system_av_info *info)
{
   (void)ctx;
   if (info && info->timing.sample_rate > 1000)
      atomic_store(&g_core_rate, info->timing.sample_rate);
}

static void plat_message(void *ctx, const char *text, unsigned ms)
{
   (void)ms;
   if (text && *text)
      [(__bridge AstraEmulator *)ctx postMessage:[NSString stringWithUTF8String:text] ?: @""];
}

static void plat_log(void *ctx, int level, const char *text)
{
   (void)ctx;
   if (level >= RETRO_LOG_ERROR)
      NSLog(@"[Astra] %s", text);
}

static uint64_t seconds_to_mach(double seconds)
{
   static mach_timebase_info_data_t tb;
   if (!tb.denom)
      mach_timebase_info(&tb);
   return (uint64_t)(seconds * 1e9 * (double)tb.denom / (double)tb.numer);
}

static double mach_to_seconds(uint64_t t)
{
   static mach_timebase_info_data_t tb;
   if (!tb.denom)
      mach_timebase_info(&tb);
   return (double)t * (double)tb.numer / (double)tb.denom / 1e9;
}

@implementation AstraEmulator
{
   AstraSessionConfig *_config;
   CAMetalLayer *_layer;
   NSThread *_thread;
   NSCondition *_cond;
   NSMutableArray<dispatch_block_t> *_commands;
   BOOL _quit;
   BOOL _wantPause;
   BOOL _loopPaused;
   void (^_stopCompletion)(void);

   os_unfair_lock _layoutLock;
   astra_layout _layout;
   CGSize _viewSize;
   BOOL _hasLayout;

   id<MTLDevice> _device;
   id<MTLCommandQueue> _queue;
   id<MTLRenderPipelineState> _pipeline;
   id<MTLSamplerState> _nearest;
   id<MTLSamplerState> _linear;
   id<MTLTexture> _swTex[3];
   unsigned _swIndex;
   dispatch_semaphore_t _inflight;
   id<MTLTexture> _lastTexture;
   float _lastU, _lastV;

   AVAudioEngine *_engine;
   AVAudioSourceNode *_source;
   NSMutableArray *_observers;

   BOOL _resumePending;
   int _resumeTries;
   uint64_t _statFrames;
   double _statStart;
   double _lastFps;
   double _lastSram;
   BOOL _failed;
}

- (instancetype)initWithConfig:(AstraSessionConfig *)config layer:(CAMetalLayer *)layer
{
   if ((self = [super init]))
   {
      _config = config;
      _layer = layer;
      _cond = [NSCondition new];
      _commands = [NSMutableArray array];
      _layoutLock = OS_UNFAIR_LOCK_INIT;
      _inflight = dispatch_semaphore_create(3);
      _observers = [NSMutableArray array];
      _device = MTLCreateSystemDefaultDevice();
      _layer.device = _device;
      _layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
      _layer.framebufferOnly = YES;
      _layer.maximumDrawableCount = 3;
      _layer.opaque = YES;
      atomic_store(&g_fast, false);
      atomic_store(&g_smooth, false);
   }
   return self;
}

- (void)dealloc
{
   for (id o in _observers)
      [[NSNotificationCenter defaultCenter] removeObserver:o];
}

- (BOOL)started
{
   return _thread != nil;
}

- (BOOL)paused
{
   return _wantPause;
}

/* ---------- commandes vers le fil d'émulation ---------- */

- (void)enqueue:(dispatch_block_t)block
{
   @synchronized (_commands) {
      [_commands addObject:[block copy]];
   }
   [_cond lock];
   [_cond broadcast];
   [_cond unlock];
}

- (void)drainCommands
{
   NSArray<dispatch_block_t> *list;
   @synchronized (_commands) {
      if (!_commands.count)
         return;
      list = [_commands copy];
      [_commands removeAllObjects];
   }
   for (dispatch_block_t b in list)
      b();
}

- (void)postMessage:(NSString *)text
{
   __weak AstraEmulator *weakSelf = self;
   dispatch_async(dispatch_get_main_queue(), ^{
      [weakSelf.delegate emulatorShowMessage:text];
   });
}

- (void)fail:(NSString *)message
{
   _failed = YES;
   __weak AstraEmulator *weakSelf = self;
   dispatch_async(dispatch_get_main_queue(), ^{
      [weakSelf.delegate emulatorDidFailWithMessage:message];
   });
}

/* ---------- cycle de vie ---------- */

- (void)start
{
   if (_thread)
      return;
   _thread = [[NSThread alloc] initWithTarget:self selector:@selector(threadMain) object:nil];
   _thread.name = @"Astra · émulation";
   _thread.qualityOfService = NSQualityOfServiceUserInteractive;
   _thread.stackSize = 16 * 1024 * 1024;
   [_thread start];
}

- (void)pause
{
   [_cond lock];
   _wantPause = YES;
   [_cond broadcast];
   [_cond unlock];
}

- (void)pauseAndWait
{
   NSDate *limit = [NSDate dateWithTimeIntervalSinceNow:1.5];
   [_cond lock];
   _wantPause = YES;
   [_cond broadcast];
   while (_thread && !_loopPaused && !_quit && [limit timeIntervalSinceNow] > 0)
      [_cond waitUntilDate:limit];
   [_cond unlock];
}

- (void)resume
{
   [_cond lock];
   _wantPause = NO;
   [_cond broadcast];
   [_cond unlock];
}

- (void)stopWithCompletion:(void (^)(void))completion
{
   if (!_thread)
   {
      if (completion)
         completion();
      return;
   }
   _stopCompletion = [completion copy];
   [_cond lock];
   _quit = YES;
   [_cond broadcast];
   [_cond unlock];
}

- (NSString *)statePath:(NSString *)name
{
   return [_config.stateDirectory stringByAppendingPathComponent:[name stringByAppendingPathExtension:@"state"]];
}

- (NSString *)sramPath
{
   return [_config.saveDirectory stringByAppendingPathComponent:@"battery.srm"];
}

- (void)saveStateNamed:(NSString *)name completion:(void (^)(BOOL))completion
{
   NSString *path = [self statePath:name];
   [self enqueue:^{
      BOOL ok = astra_core_loaded() && astra_core_save_state(path.fileSystemRepresentation);
      dispatch_async(dispatch_get_main_queue(), ^{ if (completion) completion(ok); });
   }];
}

- (void)loadStateNamed:(NSString *)name completion:(void (^)(BOOL))completion
{
   NSString *path = [self statePath:name];
   [self enqueue:^{
      BOOL ok = astra_core_loaded() && astra_core_load_state(path.fileSystemRepresentation);
      if (ok)
      {
         self->_resumePending = NO;
         astra_audio_clear();
      }
      dispatch_async(dispatch_get_main_queue(), ^{ if (completion) completion(ok); });
   }];
}

- (void)saveBackgroundState
{
   /* Appelé en quittant le premier plan, après pauseAndWait. */
   NSString *sram = [self sramPath];
   NSString *autoPath = [self statePath:@"auto"];
   BOOL allowed = _config.autoSaveAllowed;
   dispatch_semaphore_t done = dispatch_semaphore_create(0);
   [self enqueue:^{
      if (astra_core_loaded())
      {
         astra_core_save_sram(sram.fileSystemRepresentation, true);
         if (allowed && !self->_resumePending)
            astra_core_save_state(autoPath.fileSystemRepresentation);
      }
      dispatch_semaphore_signal(done);
   }];
   dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(3 * NSEC_PER_SEC)));
}

- (void)resetGame
{
   [self enqueue:^{ astra_core_reset(); }];
}

- (void)setOption:(NSString *)key value:(NSString *)value
{
   NSString *k = [key copy], *v = [value copy];
   [self enqueue:^{ astra_core_set_option(k.UTF8String, v.UTF8String); }];
}

- (void)setFastForward:(BOOL)fast
{
   atomic_store(&g_fast, (bool)fast);
}

- (void)setVolume:(float)volume
{
   atomic_store(&g_volume, volume);
}

- (void)setSmoothFilter:(BOOL)smooth
{
   atomic_store(&g_smooth, (bool)smooth);
   [self redrawIfPaused];
}

- (void)updateLayout:(const astra_layout *)layout viewSize:(CGSize)size scale:(CGFloat)scale
{
   CGSize pixels = CGSizeMake(round(size.width * scale), round(size.height * scale));
   if (!CGSizeEqualToSize(_layer.drawableSize, pixels) && pixels.width > 0 && pixels.height > 0)
      _layer.drawableSize = pixels;
   os_unfair_lock_lock(&_layoutLock);
   _layout = *layout;
   _viewSize = size;
   _hasLayout = YES;
   os_unfair_lock_unlock(&_layoutLock);
   [self redrawIfPaused];
}

- (void)redrawIfPaused
{
   if (!_wantPause)
      return;
   [self enqueue:^{
      if (self->_lastTexture)
         [self presentTexture:self->_lastTexture u:self->_lastU v:self->_lastV wait:YES];
   }];
}

/* ---------- Metal ---------- */

- (BOOL)setupMetal
{
   NSError *error = nil;
   if (astra_core_uses_hw())
   {
      id<MTLDevice> vk = (__bridge id<MTLDevice>)astra_vk_metal_device();
      if (vk && vk != _device)
      {
         _device = vk;
         dispatch_sync(dispatch_get_main_queue(), ^{ self->_layer.device = vk; });
      }
   }
   _queue = [_device newCommandQueue];
   id<MTLLibrary> lib = [_device newDefaultLibrary];
   MTLRenderPipelineDescriptor *desc = [MTLRenderPipelineDescriptor new];
   desc.vertexFunction = [lib newFunctionWithName:@"astra_quad_vertex"];
   desc.fragmentFunction = [lib newFunctionWithName:@"astra_quad_fragment"];
   desc.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
   _pipeline = [_device newRenderPipelineStateWithDescriptor:desc error:&error];
   if (!_pipeline)
   {
      [self fail:[NSString stringWithFormat:@"Affichage Metal impossible : %@", error.localizedDescription]];
      return NO;
   }
   MTLSamplerDescriptor *s = [MTLSamplerDescriptor new];
   s.sAddressMode = MTLSamplerAddressModeClampToEdge;
   s.tAddressMode = MTLSamplerAddressModeClampToEdge;
   s.minFilter = MTLSamplerMinMagFilterNearest;
   s.magFilter = MTLSamplerMinMagFilterNearest;
   _nearest = [_device newSamplerStateWithDescriptor:s];
   s.minFilter = MTLSamplerMinMagFilterLinear;
   s.magFilter = MTLSamplerMinMagFilterLinear;
   _linear = [_device newSamplerStateWithDescriptor:s];
   return YES;
}

- (BOOL)presentTexture:(id<MTLTexture>)tex u:(float)us v:(float)vs wait:(BOOL)wait
{
   astra_layout layout;
   CGSize size;
   BOOL has;
   os_unfair_lock_lock(&_layoutLock);
   layout = _layout;
   size = _viewSize;
   has = _hasLayout;
   os_unfair_lock_unlock(&_layoutLock);
   if (!has || !_pipeline || !tex || size.width <= 0 || size.height <= 0)
      return NO;

   id<CAMetalDrawable> drawable = [_layer nextDrawable];
   if (!drawable)
      return NO;
   MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
   rp.colorAttachments[0].texture = drawable.texture;
   rp.colorAttachments[0].loadAction = MTLLoadActionClear;
   rp.colorAttachments[0].storeAction = MTLStoreActionStore;
   rp.colorAttachments[0].clearColor = MTLClearColorMake(0.035, 0.035, 0.043, 1.0);

   id<MTLCommandBuffer> cb = [_queue commandBuffer];
   id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:rp];
   [enc setRenderPipelineState:_pipeline];
   [enc setFragmentTexture:tex atIndex:0];
   [enc setFragmentSamplerState:atomic_load(&g_smooth) ? _linear : _nearest atIndex:0];
   for (int i = 0; i < layout.screen_count && i < 2; i++)
   {
      astra_rect r = layout.screen[i], s = layout.source[i];
      QuadUniforms u;
      if (r.w <= 0 || r.h <= 0)
         continue;
      u.dst[0] = (float)(r.x / size.width * 2.0 - 1.0);
      u.dst[1] = (float)(1.0 - r.y / size.height * 2.0);
      u.dst[2] = (float)(r.w / size.width * 2.0);
      u.dst[3] = (float)(r.h / size.height * 2.0);
      u.src[0] = s.x * us;
      u.src[1] = s.y * vs;
      u.src[2] = s.w * us;
      u.src[3] = s.h * vs;
      [enc setVertexBytes:&u length:sizeof(u) atIndex:0];
      [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
   }
   [enc endEncoding];
   if (!atomic_load(&g_fast) && !wait)
   {
      double fps = astra_core_av_info().timing.fps;
      [cb presentDrawable:drawable afterMinimumDuration:fps > 1 ? 1.0 / fps : 1.0 / 60.0];
   }
   else
      [cb presentDrawable:drawable];
   if (!wait)
   {
      dispatch_semaphore_t sem = _inflight;
      [cb addCompletedHandler:^(id<MTLCommandBuffer> b) { dispatch_semaphore_signal(sem); }];
   }
   [cb commit];
   if (wait)
      [cb waitUntilCompleted];
   return YES;
}

- (void)presentSoftware:(const uint32_t *)bgra width:(unsigned)w height:(unsigned)h
{
   if (!_device || !_pipeline)
      return;
   if (dispatch_semaphore_wait(_inflight, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(100 * NSEC_PER_MSEC))) != 0)
      return;
   id<MTLTexture> tex = _swTex[_swIndex];
   if (!tex || tex.width != w || tex.height != h)
   {
      MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
            width:w height:h mipmapped:NO];
      d.usage = MTLTextureUsageShaderRead;
      d.storageMode = MTLStorageModeShared;
      tex = [_device newTextureWithDescriptor:d];
      _swTex[_swIndex] = tex;
   }
   [tex replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:bgra bytesPerRow:(NSUInteger)w * 4];
   _lastTexture = tex;
   _lastU = 1.0f;
   _lastV = 1.0f;
   if (![self presentTexture:tex u:1.0f v:1.0f wait:NO])
      dispatch_semaphore_signal(_inflight);
   _swIndex = (_swIndex + 1) % 3;
}

- (void)presentHardwareWidth:(unsigned)w height:(unsigned)h
{
   id<MTLTexture> tex = (__bridge id<MTLTexture>)astra_vk_finish_frame();
   if (!tex || !tex.width || !tex.height)
      return;
   /* Une image Vulkan à plusieurs couches devient une texture 2D Metal (première couche). */
   if (tex.textureType != MTLTextureType2D)
   {
      id<MTLTexture> view = [tex newTextureViewWithPixelFormat:tex.pixelFormat textureType:MTLTextureType2D
            levels:NSMakeRange(0, 1) slices:NSMakeRange(0, 1)];
      if (!view)
         return;
      tex = view;
   }
   _lastTexture = tex;
   _lastU = (float)w / (float)tex.width;
   _lastV = (float)h / (float)tex.height;
   [self presentTexture:tex u:_lastU v:_lastV wait:YES];
}

/* ---------- son ---------- */

- (void)startAudio
{
   AVAudioSession *session = [AVAudioSession sharedInstance];
   NSError *error = nil;
   [session setCategory:AVAudioSessionCategoryPlayback mode:AVAudioSessionModeDefault
                options:AVAudioSessionCategoryOptionMixWithOthers error:&error];
   [session setPreferredIOBufferDuration:0.010 error:nil];
   [session setActive:YES error:nil];

   _engine = [AVAudioEngine new];
   double rate = [_engine.outputNode outputFormatForBus:0].sampleRate;
   if (rate < 8000)
      rate = 48000;
   atomic_store(&g_out_rate, rate);
   AVAudioFormat *fmt = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:rate channels:2];
   _source = [[AVAudioSourceNode alloc] initWithFormat:fmt
      renderBlock:^OSStatus(BOOL *silence, const AudioTimeStamp *ts, AVAudioFrameCount frames, AudioBufferList *out) {
         float *left = (float *)out->mBuffers[0].mData;
         float *right = out->mNumberBuffers > 1 ? (float *)out->mBuffers[1].mData : NULL;
         double in = atomic_load(&g_core_rate);
         astra_audio_read_resampled(left, right, frames, in, atomic_load(&g_out_rate),
               (size_t)(in * 0.06), 0.005, atomic_load(&g_volume));
         return noErr;
      }];
   [_engine attachNode:_source];
   [_engine connect:_source to:_engine.mainMixerNode format:fmt];
   [_engine prepare];
   if (![_engine startAndReturnError:&error])
      NSLog(@"[Astra] Son indisponible : %@", error);

   __weak AstraEmulator *weakSelf = self;
   void (^restart)(NSNotification *) = ^(NSNotification *note) {
      AstraEmulator *me = weakSelf;
      if (!me || !me->_engine)
         return;
      if ([note.name isEqualToString:AVAudioSessionInterruptionNotification] &&
            [note.userInfo[AVAudioSessionInterruptionTypeKey] unsignedIntegerValue] == AVAudioSessionInterruptionTypeBegan)
         return;
      [[AVAudioSession sharedInstance] setActive:YES error:nil];
      if (!me->_engine.isRunning)
         [me->_engine startAndReturnError:nil];
   };
   NSNotificationCenter *nc = [NSNotificationCenter defaultCenter];
   [_observers addObject:[nc addObserverForName:AVAudioSessionInterruptionNotification object:nil
         queue:[NSOperationQueue mainQueue] usingBlock:restart]];
   [_observers addObject:[nc addObserverForName:AVAudioEngineConfigurationChangeNotification object:_engine
         queue:[NSOperationQueue mainQueue] usingBlock:restart]];
}

- (void)stopAudio
{
   [_engine stop];
   if (_source)
      [_engine detachNode:_source];
   _source = nil;
   _engine = nil;
   for (id o in _observers)
      [[NSNotificationCenter defaultCenter] removeObserver:o];
   [_observers removeAllObjects];
   astra_audio_clear();
}

/* ---------- fil d'émulation ---------- */

- (void)threadMain
{
   @autoreleasepool {
      char err[600] = { 0 };
      astra_platform platform;
      astra_load_params params;
      AstraSessionConfig *c = _config;

      astra_core_clear_overrides();
      [c.options enumerateKeysAndObjectsUsingBlock:^(NSString *k, NSString *v, BOOL *stop) {
         astra_core_set_override(k.UTF8String, v.UTF8String);
      }];
      astra_audio_init(65536);
      astra_audio_reset_resampler();

      memset(&platform, 0, sizeof(platform));
      platform.ctx = (__bridge void *)self;
      platform.video_sw = plat_video_sw;
      platform.video_hw = plat_video_hw;
      platform.video_dupe = plat_video_dupe;
      platform.hw_render_request = c.hardwareRendering ? plat_hw_request : NULL;
      platform.hw_negotiation = plat_hw_negotiation;
      platform.hw_interface = plat_hw_interface;
      platform.preferred_hw = c.hardwareRendering ? RETRO_HW_CONTEXT_VULKAN : RETRO_HW_CONTEXT_NONE;
      platform.exec_mem_alloc = plat_exec_alloc;
      platform.exec_mem_free = plat_exec_free;
      platform.jit_capable = plat_jit_capable;
      platform.av_info_changed = plat_av_changed;
      platform.message = plat_message;
      platform.log = plat_log;

      memset(&params, 0, sizeof(params));
      params.core_path = c.corePath.fileSystemRepresentation;
      params.rom_path = c.romPath.fileSystemRepresentation;
      params.system_dir = c.systemDirectory.fileSystemRepresentation;
      params.save_dir = c.saveDirectory.fileSystemRepresentation;
      params.log_path = c.logPath.length ? c.logPath.fileSystemRepresentation : NULL;
      params.language = RETRO_LANGUAGE_FRENCH;

      if (!astra_core_load(&params, &platform, err, sizeof(err)))
      {
         [self fail:[NSString stringWithUTF8String:err] ?: @"Ouverture du jeu impossible."];
         [self finishThread];
         return;
      }
      if (astra_core_uses_hw())
      {
         if (!astra_vk_create(err, sizeof(err)))
         {
            astra_core_unload();
            astra_vk_destroy();
            [self fail:[NSString stringWithUTF8String:err] ?: @"Vulkan indisponible."];
            [self finishThread];
            return;
         }
         astra_core_hw_context_reset();
      }
      if (![self setupMetal])
      {
         astra_core_unload();
         astra_vk_destroy();
         [self finishThread];
         return;
      }
      astra_core_load_sram([self sramPath].fileSystemRepresentation);
      {
         struct retro_system_av_info av = astra_core_av_info();
         if (av.timing.sample_rate > 1000)
            atomic_store(&g_core_rate, av.timing.sample_rate);
      }
      [self startAudio];
      _resumePending = c.resume && [[NSFileManager defaultManager] fileExistsAtPath:[self statePath:@"auto"]];
      _resumeTries = 0;
      _statStart = CACurrentMediaTime();
      _lastSram = _statStart;

      __weak AstraEmulator *weakSelf = self;
      dispatch_async(dispatch_get_main_queue(), ^{ [weakSelf.delegate emulatorDidStart]; });

      [self runLoop];
      [self teardown];
      [self finishThread];
   }
}

- (void)runLoop
{
   uint64_t next = mach_absolute_time();
   BOOL hw = astra_core_uses_hw();
   NSString *autoPath = [self statePath:@"auto"];
   NSString *sram = [self sramPath];

   for (;;)
   {
      @autoreleasepool {
         BOOL wasPaused = NO, quit;
         [self drainCommands];
         [_cond lock];
         while (_wantPause && !_quit)
         {
            if (!_loopPaused)
            {
               _loopPaused = YES;
               [_cond broadcast];
               astra_input_release_all();
            }
            wasPaused = YES;
            [_cond waitUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.25]];
            [_cond unlock];
            [self drainCommands];
            [_cond lock];
         }
         _loopPaused = NO;
         quit = _quit;
         [_cond unlock];
         if (quit)
            break;
         if (wasPaused)
         {
            next = mach_absolute_time();
            astra_audio_clear();
         }

         astra_core_run_frame();

         if (_resumePending && astra_core_frames_run() >= (hw ? 2u : 1u))
         {
            if (astra_core_load_state(autoPath.fileSystemRepresentation))
            {
               _resumePending = NO;
               astra_audio_clear();
            }
            else if (!hw || ++_resumeTries >= 120)
            {
               _resumePending = NO;
               [self postMessage:@"La reprise automatique n'a pas pu être restaurée : le jeu démarre normalement."];
            }
         }
         if (astra_core_shutdown_requested())
            break;

         {
            double now = CACurrentMediaTime();
            _statFrames++;
            if (now - _statStart >= 1.0)
            {
               double fps = _statFrames / (now - _statStart);
               __weak AstraEmulator *weakSelf = self;
               _lastFps = fps;
               _statFrames = 0;
               _statStart = now;
               dispatch_async(dispatch_get_main_queue(), ^{ [weakSelf.delegate emulatorDidUpdateFramesPerSecond:fps]; });
            }
            if (now - _lastSram > 15.0)
            {
               astra_core_save_sram(sram.fileSystemRepresentation, true);
               _lastSram = now;
            }
         }

         {
            bool fast = atomic_load(&g_fast);
            double fps = astra_core_av_info().timing.fps;
            uint64_t now;
            if (fps < 1.0 || fps > 240.0)
               fps = 60.0;
            next += seconds_to_mach(1.0 / (fps * (fast ? 2.0 : 1.0)));
            now = mach_absolute_time();
            if (now < next)
               mach_wait_until(next);
            else if (mach_to_seconds(now - next) > 0.1)
               next = now; /* trop de retard : on ne rattrape pas en accéléré */
            if (fast)
               astra_audio_clear();
         }
      }
   }
}

- (void)teardown
{
   if (astra_core_loaded())
   {
      astra_core_save_sram([self sramPath].fileSystemRepresentation, false);
      if (_config.autoSaveAllowed && !_resumePending && !_failed)
         astra_core_save_state([self statePath:@"auto"].fileSystemRepresentation);
   }
   _lastTexture = nil;
   for (int i = 0; i < 3; i++)
      _swTex[i] = nil;
   astra_core_unload();
   astra_vk_destroy();
   astra_exec_mem_reset();
   dispatch_sync(dispatch_get_main_queue(), ^{ [self stopAudio]; });
   astra_audio_free();
}

- (void)finishThread
{
   void (^completion)(void) = _stopCompletion;
   _stopCompletion = nil;
   [_cond lock];
   _loopPaused = YES;
   [_cond broadcast];
   [_cond unlock];
   if (completion)
      dispatch_async(dispatch_get_main_queue(), completion);
}

- (NSString *)diagnostic
{
   char log[4096];
   struct retro_system_av_info av = astra_core_av_info();
   astra_core_last_log(log, sizeof(log));
   return [NSString stringWithFormat:
      @"Moteur : %s %s\nImage : %u × %u · cadence %.2f i/s · mesurée %.1f i/s\n"
      @"Son : %.0f Hz → %.0f Hz · manques %llu · pertes %llu\n"
      @"Rendu : %@\nJIT : %s\nImages exécutées : %llu · affichées : %llu\n\nDerniers avertissements :\n%s",
      astra_core_library_name(), astra_core_library_version(),
      av.geometry.base_width, av.geometry.base_height, av.timing.fps, _lastFps,
      atomic_load(&g_core_rate), atomic_load(&g_out_rate),
      (unsigned long long)astra_audio_underruns(), (unsigned long long)astra_audio_dropped(),
      astra_core_uses_hw() ? [NSString stringWithFormat:@"Vulkan (MoltenVK) · %s", astra_vk_device_name()] : @"logiciel → Metal",
      astra_jit_status(),
      (unsigned long long)astra_core_frames_run(), (unsigned long long)astra_core_frames_video(),
      log[0] ? log : "(aucun)"];
}

@end
