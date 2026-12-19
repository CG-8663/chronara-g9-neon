/* Native AppKit + Zero-Copy Unified-Memory IOSurface host for AArch64 NEON G91F live desktop. */
#import <Cocoa/Cocoa.h>
#import <CoreVideo/CoreVideo.h>
#import <IOSurface/IOSurface.h>
#import <QuartzCore/QuartzCore.h>
#include <mach/mach_time.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>

#include "g9_engine.h"

static NSString *gBackdropOverride = nil;

static NSArray<NSString *> *resolve_backdrop_candidates(void) {
    if (gBackdropOverride.length > 0) {
        return @[gBackdropOverride];
    }
    const char *envDir = getenv("G9_BACKDROP_DIR");
    NSString *baseDir = (envDir && envDir[0] != '\0')
        ? [NSString stringWithUTF8String:envDir]
        : [NSHomeDirectory() stringByAppendingPathComponent:@"Pictures/chronara"];
    return @[
        [baseDir stringByAppendingPathComponent:@"g9-live-a.png"],
        [baseDir stringByAppendingPathComponent:@"g9-live-b.png"],
        [baseDir stringByAppendingPathComponent:@"g9-live-preview.png"]
    ];
}

typedef struct {
    IOSurfaceRef surf[2];
    int          idx;
    int32_t      w;
    int32_t      h;
} g9_surface_pair_t;

static IOSurfaceRef create_bgra_surface(int32_t w, int32_t h) {
    size_t bpr = ((size_t)w * 4U + 63U) & ~63U;
    NSDictionary *props = @{
        (id)kIOSurfaceWidth: @(w),
        (id)kIOSurfaceHeight: @(h),
        (id)kIOSurfaceBytesPerElement: @4,
        (id)kIOSurfaceBytesPerRow: @(bpr),
        (id)kIOSurfaceAllocSize: @(bpr * (size_t)h),
        (id)kIOSurfacePixelFormat: @(kCVPixelFormatType_32BGRA)
    };
    IOSurfaceRef surf = IOSurfaceCreate((__bridge CFDictionaryRef)props);
    if (surf) {
        IOSurfaceSetValue(surf, kIOSurfaceColorSpace, kCGColorSpaceSRGB);
    }
    return surf;
}

static bool init_surface_pair(g9_surface_pair_t *p, int32_t w, int32_t h) {
    p->w = w;
    p->h = h;
    p->idx = 0;
    p->surf[0] = create_bgra_surface(w, h);
    p->surf[1] = create_bgra_surface(w, h);
    return (p->surf[0] != NULL && p->surf[1] != NULL);
}

static void destroy_surface_pair(g9_surface_pair_t *p) {
    for (int i = 0; i < 2; ++i) {
        if (p->surf[i]) {
            CFRelease(p->surf[i]);
            p->surf[i] = NULL;
        }
    }
}

static double now_us(void) {
    static mach_timebase_info_data_t tb = {0, 0};
    if (tb.denom == 0) {
        mach_timebase_info(&tb);
    }
    uint64_t t = mach_absolute_time();
    return ((double)t * (double)tb.numer) / ((double)tb.denom * 1e3);
}

@interface G9LiveDelegate : NSObject <NSApplicationDelegate> {
    NSWindow *_window;
    CALayer *_backdropLayer;
    CALayer *_medLayer;
    CALayer *_waveLayer;
    CALayer *_cpuSparkLayer;
    CALayer *_lanSparkLayer;
    CATextLayer *_hudLeftLayer;
    CATextLayer *_hudRightLayer;
    CALayer *_secBeacon;

    g9_surface_pair_t _medSurf;
    g9_surface_pair_t _waveSurf;
    g9_surface_pair_t _cpuSurf;
    g9_surface_pair_t _lanSurf;

    g9_engine_t _eng;
    NSDateFormatter *_fmtTz1;
    NSDateFormatter *_fmtTz2;
    NSDateFormatter *_fmtUtc;
    NSString *_tz1Label;
    NSString *_tz2Label;
    dispatch_source_t _timer;
    BOOL _sleeping;
    time_t _loadedMtime;
    double _lastFrameTs;
    uint32_t _lastIntervalMs;
    uint64_t _tickCount;
}
@end

@implementation G9LiveDelegate

- (NSString *)latestBackdropPath:(time_t *)outMtime {
    NSArray<NSString *> *cands = resolve_backdrop_candidates();
    NSString *best = nil;
    time_t bestT = 0;
    for (NSString *p in cands) {
        struct stat st;
        if (stat(p.UTF8String, &st) == 0 && st.st_mtime > bestT) {
            bestT = st.st_mtime;
            best = p;
        }
    }
    if (outMtime) {
        *outMtime = bestT;
    }
    return best;
}

- (void)extractCropFromImage:(CGImageRef)cg
                         rect:(CGRect)topDownRect
                         into:(uint32_t *)dst
                            w:(size_t)w
                            h:(size_t)h {
    CGImageRef cropped = CGImageCreateWithImageInRect(cg, topDownRect);
    if (!cropped) {
        return;
    }
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGBitmapInfo bi = kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst;
    CGContextRef ctx = CGBitmapContextCreate(dst, w, h, 8, w * 4, cs, bi);
    if (ctx) {
        CGContextDrawImage(ctx, CGRectMake(0, 0, (CGFloat)w, (CGFloat)h), cropped);
        CGContextRelease(ctx);
    }
    CGColorSpaceRelease(cs);
    CGImageRelease(cropped);
}

- (void)reloadBackdropIfNewer {
    @autoreleasepool {
        time_t mt = 0;
        NSString *path = [self latestBackdropPath:&mt];
        if (!path || (mt > 0 && mt == _loadedMtime)) {
            return;
        }
        NSData *data = [NSData dataWithContentsOfFile:path];
        if (!data) {
            return;
        }
        CGDataProviderRef dp = CGDataProviderCreateWithCFData((__bridge CFDataRef)data);
        CGImageRef cg = dp ? CGImageCreateWithPNGDataProvider(dp, NULL, false, kCGRenderingIntentDefault) : NULL;
        if (dp) {
            CGDataProviderRelease(dp);
        }
        if (!cg) {
            return;
        }

        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        _backdropLayer.contents = (__bridge id)cg;
        [CATransaction commit];

        /* Extract only the 2 static crops (4.3 MB total) once every 5 minutes. */
        uint32_t *medTmp = (uint32_t *)calloc((size_t)G9_MED_W * (size_t)G9_MED_H, sizeof(uint32_t));
        if (medTmp) {
            [self extractCropFromImage:cg
                                  rect:CGRectMake(G9_MED_X, G9_MED_Y, G9_MED_W, G9_MED_H)
                                  into:medTmp
                                     w:G9_MED_W
                                     h:G9_MED_H];
            g9_engine_set_med_base(&_eng, medTmp, G9_MED_W);
            free(medTmp);
        }

        uint32_t *waveTmp = (uint32_t *)calloc((size_t)G9_WAVE_W * (size_t)G9_WAVE_H, sizeof(uint32_t));
        if (waveTmp) {
            [self extractCropFromImage:cg
                                  rect:CGRectMake(G9_WAVE_X, G9_WAVE_Y, G9_WAVE_W, G9_WAVE_H)
                                  into:waveTmp
                                     w:G9_WAVE_W
                                     h:G9_WAVE_H];
            g9_engine_set_wave_base(&_eng, waveTmp, G9_WAVE_W);
            free(waveTmp);
        }

        CGImageRelease(cg);
        _loadedMtime = mt;
    }
}

- (void)scheduleTimerWithMs:(uint32_t)ms {
    if (_timer) {
        dispatch_source_cancel(_timer);
        _timer = nil;
    }
    if (ms == 0) {
        _lastIntervalMs = 0;
        return;
    }
    _lastIntervalMs = ms;
    _timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    uint64_t intervalNs = (uint64_t)ms * NSEC_PER_MSEC;
    dispatch_source_set_timer(_timer, dispatch_time(DISPATCH_TIME_NOW, 0), intervalNs, intervalNs / 4);
    __weak typeof(self) weakSelf = self;
    dispatch_source_set_event_handler(_timer, ^{
        [weakSelf onTick];
    });
    dispatch_resume(_timer);
}

- (void)onTick {
    if (_sleeping) {
        return;
    }
    @autoreleasepool {
        double now = CACurrentMediaTime();
        double dt = (_lastFrameTs > 0.0) ? (now - _lastFrameTs) : 0.05;
        if (dt > 0.5) dt = 0.5;
        _lastFrameTs = now;

        _tickCount++;
        if (_lastIntervalMs >= 200 || (_tickCount % 4 == 0)) {
            g9_engine_sample_telemetry(&_eng, NO);
        }
        if (_tickCount % 120 == 0) {
            [self reloadBackdropIfNewer];
        }

        double t0 = now_us();
        g9_engine_step_phase(&_eng, dt);

        /* Render directly into double-buffered Unified-Memory IOSurfaces (zero allocs!). */
        IOSurfaceRef medS = _medSurf.surf[_medSurf.idx ^= 1];
        IOSurfaceLock(medS, 0, NULL);
        g9_engine_render_medallion(&_eng,
                                   (uint32_t *)IOSurfaceGetBaseAddress(medS),
                                   IOSurfaceGetBytesPerRow(medS) / 4U);
        IOSurfaceUnlock(medS, 0, NULL);

        IOSurfaceRef waveS = _waveSurf.surf[_waveSurf.idx ^= 1];
        IOSurfaceLock(waveS, 0, NULL);
        g9_engine_render_wave(&_eng,
                              (uint32_t *)IOSurfaceGetBaseAddress(waveS),
                              IOSurfaceGetBytesPerRow(waveS) / 4U);
        IOSurfaceUnlock(waveS, 0, NULL);

        IOSurfaceRef cpuS = _cpuSurf.surf[_cpuSurf.idx ^= 1];
        IOSurfaceLock(cpuS, 0, NULL);
        g9_engine_render_sparkline(&_eng,
                                   (uint32_t *)IOSurfaceGetBaseAddress(cpuS),
                                   IOSurfaceGetBytesPerRow(cpuS) / 4U,
                                   G9_CPU_SPARK_W, G9_CPU_SPARK_H, false);
        IOSurfaceUnlock(cpuS, 0, NULL);

        IOSurfaceRef lanS = _lanSurf.surf[_lanSurf.idx ^= 1];
        IOSurfaceLock(lanS, 0, NULL);
        g9_engine_render_sparkline(&_eng,
                                   (uint32_t *)IOSurfaceGetBaseAddress(lanS),
                                   IOSurfaceGetBytesPerRow(lanS) / 4U,
                                   G9_LAN_SPARK_W, G9_LAN_SPARK_H, true);
        IOSurfaceUnlock(lanS, 0, NULL);

        _eng.last.frame_us = (uint32_t)(now_us() - t0);

        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        _medLayer.contents = (__bridge id)medS;
        _waveLayer.contents = (__bridge id)waveS;
        _cpuSparkLayer.contents = (__bridge id)cpuS;
        _lanSparkLayer.contents = (__bridge id)lanS;

        struct timeval tv;
        gettimeofday(&tv, NULL);
        double secInMin = (double)(tv.tv_sec % 60) + ((double)tv.tv_usec / 1e6);
        double secAngle = (M_PI / 2.0) - (secInMin / 60.0) * (2.0 * M_PI);
        CGFloat sx = (CGFloat)(G9_FRAME_W / 2.0) + (CGFloat)(cos(secAngle) * 445.0);
        CGFloat sy = (CGFloat)(G9_FRAME_H - 575.0) + (CGFloat)(sin(secAngle) * 445.0);
        _secBeacon.position = CGPointMake(sx, sy);

        NSDate *nowDate = [NSDate date];
        _hudLeftLayer.string = [NSString stringWithFormat:
            @"NEON LIVE %u FPS (%u us)  ·  CPU %.1f%%  ·  RAM %.1f / %.0f GB  ·  10G LAN %.1f MB/s",
            _eng.last.target_fps,
            _eng.last.frame_us,
            _eng.last.cpu_pct,
            _eng.last.mem_used_gb,
            _eng.last.mem_total_gb,
            _eng.last.lan_rx_mbps + _eng.last.lan_tx_mbps];
        _hudRightLayer.string = [NSString stringWithFormat:
            @"LIVE CLOCK  ·  %@ %@  |  %@ %@  |  UTC %@",
            _tz1Label, [_fmtTz1 stringFromDate:nowDate],
            _tz2Label, [_fmtTz2 stringFromDate:nowDate],
            [_fmtUtc stringFromDate:nowDate]];
        [CATransaction commit];

        uint32_t nextMs = _eng.last.interval_ms;
        if (nextMs > 0 && nextMs != _lastIntervalMs) {
            [self scheduleTimerWithMs:nextMs];
        }
    }
}

- (void)onSleep:(NSNotification *)n {
    (void)n;
    _sleeping = YES;
    [self scheduleTimerWithMs:0];
}

- (void)onWake:(NSNotification *)n {
    (void)n;
    _sleeping = NO;
    [self reloadBackdropIfNewer];
    g9_engine_sample_telemetry(&_eng, NO);
    [self scheduleTimerWithMs:(_eng.last.interval_ms > 0 ? _eng.last.interval_ms : 500)];
}

static CALayer *make_dirty_layer(int32_t x, int32_t topY, int32_t w, int32_t h) {
    CALayer *l = [CALayer layer];
    l.frame = CGRectMake(x, G9_FRAME_H - topY - h, w, h);
    l.opaque = YES;
    return l;
}

- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    (void)notification;
    if (g9_engine_init(&_eng) != G9_OK ||
        !init_surface_pair(&_medSurf, G9_MED_W, G9_MED_H) ||
        !init_surface_pair(&_waveSurf, G9_WAVE_W, G9_WAVE_H) ||
        !init_surface_pair(&_cpuSurf, G9_CPU_SPARK_W, G9_CPU_SPARK_H) ||
        !init_surface_pair(&_lanSurf, G9_LAN_SPARK_W, G9_LAN_SPARK_H)) {
        [NSApp terminate:nil];
        return;
    }

    NSScreen *screen = [NSScreen mainScreen];
    NSRect frame = screen ? screen.frame : NSMakeRect(0, 0, G9_FRAME_W, G9_FRAME_H);

    _window = [[NSWindow alloc] initWithContentRect:frame
                                          styleMask:NSWindowStyleMaskBorderless
                                            backing:NSBackingStoreBuffered
                                              defer:NO];
    _window.level = CGWindowLevelForKey(kCGDesktopWindowLevelKey) + 1;
    _window.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces |
                                 NSWindowCollectionBehaviorStationary |
                                 NSWindowCollectionBehaviorIgnoresCycle;
    _window.ignoresMouseEvents = YES;
    _window.opaque = YES;
    _window.backgroundColor = [NSColor blackColor];
    _window.hasShadow = NO;

    NSView *view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, frame.size.width, frame.size.height)];
    view.wantsLayer = YES;
    _backdropLayer = view.layer;
    _backdropLayer.contentsGravity = kCAGravityResizeAspectFill;

    _medLayer = make_dirty_layer(G9_MED_X, G9_MED_Y, G9_MED_W, G9_MED_H);
    _medLayer.cornerRadius = (CGFloat)G9_MED_W * 0.5;
    _medLayer.masksToBounds = YES;
    _waveLayer = make_dirty_layer(G9_WAVE_X, G9_WAVE_Y, G9_WAVE_W, G9_WAVE_H);
    _cpuSparkLayer = make_dirty_layer(G9_CPU_SPARK_X, G9_CPU_SPARK_Y, G9_CPU_SPARK_W, G9_CPU_SPARK_H);
    _cpuSparkLayer.cornerRadius = 6.0;
    _cpuSparkLayer.masksToBounds = YES;
    _lanSparkLayer = make_dirty_layer(G9_LAN_SPARK_X, G9_LAN_SPARK_Y, G9_LAN_SPARK_W, G9_LAN_SPARK_H);
    _lanSparkLayer.cornerRadius = 6.0;
    _lanSparkLayer.masksToBounds = YES;
    [_backdropLayer addSublayer:_medLayer];
    [_backdropLayer addSublayer:_waveLayer];
    [_backdropLayer addSublayer:_cpuSparkLayer];
    [_backdropLayer addSublayer:_lanSparkLayer];

    const char *envTz1 = getenv("G9_TZ1");
    const char *envTz2 = getenv("G9_TZ2");
    NSTimeZone *tz1 = (envTz1 && envTz1[0])
        ? [NSTimeZone timeZoneWithName:[NSString stringWithUTF8String:envTz1]]
        : [NSTimeZone localTimeZone];
    if (!tz1) tz1 = [NSTimeZone localTimeZone];
    NSTimeZone *tz2 = (envTz2 && envTz2[0])
        ? [NSTimeZone timeZoneWithName:[NSString stringWithUTF8String:envTz2]]
        : [NSTimeZone timeZoneWithName:@"Europe/London"];
    if (!tz2) tz2 = [NSTimeZone timeZoneWithAbbreviation:@"UTC"];

    _tz1Label = tz1.abbreviation ?: @"LOC";
    _tz2Label = tz2.abbreviation ?: @"ALT";
    _fmtTz1 = [[NSDateFormatter alloc] init];
    _fmtTz1.dateFormat = @"HH:mm:ss";
    _fmtTz1.timeZone = tz1;
    _fmtTz2 = [[NSDateFormatter alloc] init];
    _fmtTz2.dateFormat = @"HH:mm:ss";
    _fmtTz2.timeZone = tz2;
    _fmtUtc = [[NSDateFormatter alloc] init];
    _fmtUtc.dateFormat = @"HH:mm:ss";
    _fmtUtc.timeZone = [NSTimeZone timeZoneWithAbbreviation:@"UTC"];

    _secBeacon = [CALayer layer];
    _secBeacon.bounds = CGRectMake(0, 0, 14, 14);
    _secBeacon.cornerRadius = 7.0;
    CGColorRef cyanCG = [NSColor colorWithSRGBRed:0.13 green:0.83 blue:0.93 alpha:1.0].CGColor;
    _secBeacon.backgroundColor = cyanCG;
    _secBeacon.shadowColor = cyanCG;
    _secBeacon.shadowRadius = 10.0;
    _secBeacon.shadowOpacity = 1.0;
    _secBeacon.shadowOffset = CGSizeZero;
    [_backdropLayer addSublayer:_secBeacon];

    _hudLeftLayer = [CATextLayer layer];
    _hudLeftLayer.frame = CGRectMake(110, G9_FRAME_H - 94, 1470, 26);
    _hudLeftLayer.alignmentMode = kCAAlignmentLeft;
    _hudLeftLayer.font = (__bridge CFTypeRef)[NSFont monospacedSystemFontOfSize:16 weight:NSFontWeightSemibold];
    _hudLeftLayer.fontSize = 16.0;
    _hudLeftLayer.foregroundColor = [NSColor colorWithSRGBRed:0.13 green:0.83 blue:0.93 alpha:0.92].CGColor;
    _hudLeftLayer.contentsScale = screen ? screen.backingScaleFactor : 1.0;
    [_backdropLayer addSublayer:_hudLeftLayer];

    _hudRightLayer = [CATextLayer layer];
    _hudRightLayer.frame = CGRectMake(3540, G9_FRAME_H - 94, 1470, 26);
    _hudRightLayer.alignmentMode = kCAAlignmentRight;
    _hudRightLayer.font = (__bridge CFTypeRef)[NSFont monospacedSystemFontOfSize:16 weight:NSFontWeightSemibold];
    _hudRightLayer.fontSize = 16.0;
    _hudRightLayer.foregroundColor = [NSColor colorWithSRGBRed:0.96 green:0.72 blue:0.25 alpha:0.92].CGColor;
    _hudRightLayer.contentsScale = screen ? screen.backingScaleFactor : 1.0;
    [_backdropLayer addSublayer:_hudRightLayer];

    [self reloadBackdropIfNewer];
    g9_engine_sample_telemetry(&_eng, NO);

    _window.contentView = view;
    [_window orderBack:nil];

    NSNotificationCenter *wc = [[NSWorkspace sharedWorkspace] notificationCenter];
    [wc addObserver:self selector:@selector(onSleep:) name:NSWorkspaceScreensDidSleepNotification object:nil];
    [wc addObserver:self selector:@selector(onWake:) name:NSWorkspaceScreensDidWakeNotification object:nil];
    [wc addObserver:self selector:@selector(onSleep:) name:NSWorkspaceSessionDidResignActiveNotification object:nil];
    [wc addObserver:self selector:@selector(onWake:) name:NSWorkspaceSessionDidBecomeActiveNotification object:nil];

    [self scheduleTimerWithMs:500];
}

- (void)applicationWillTerminate:(NSNotification *)notification {
    (void)notification;
    if (_timer) {
        dispatch_source_cancel(_timer);
        _timer = nil;
    }
    destroy_surface_pair(&_medSurf);
    destroy_surface_pair(&_waveSurf);
    destroy_surface_pair(&_cpuSurf);
    destroy_surface_pair(&_lanSurf);
    g9_engine_destroy(&_eng);
}

@end

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        for (int i = 1; i + 1 < argc; ++i) {
            if (strcmp(argv[i], "--backdrop") == 0) {
                gBackdropOverride = [NSString stringWithUTF8String:argv[i + 1]];
                break;
            }
        }
        NSApplication *app = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyAccessory];
        G9LiveDelegate *delegate = [[G9LiveDelegate alloc] init];
        app.delegate = delegate;
        [app run];
    }
    return 0;
}
