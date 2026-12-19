/* Native macOS ScreenSaverView powered by AArch64 NEON + Unified-Memory IOSurface. */
#import <Cocoa/Cocoa.h>
#import <CoreVideo/CoreVideo.h>
#import <IOSurface/IOSurface.h>
#import <QuartzCore/QuartzCore.h>
#import <ScreenSaver/ScreenSaver.h>

#include "../g9_engine.h"
#include "g9_saver_engine.h"

@interface ChronaraG9View : ScreenSaverView {
    CALayer *_canvasLayer;
    CATextLayer *_clockLayer;
    CATextLayer *_subLayer;
    CATextLayer *_telemetryLayer;
    IOSurfaceRef _surface;
    g9_saver_t _saver;
    g9_engine_t _telem;
    NSDateFormatter *_fmtMnl;
    NSDateFormatter *_fmtLon;
    NSDateFormatter *_fmtUtc;
    double _lastTs;
    uint64_t _frameCount;
}
@end

@implementation ChronaraG9View

static IOSurfaceRef create_saver_surface(int32_t w, int32_t h) {
    size_t bpr = ((size_t)w * 4U + 63U) & ~63U;
    NSDictionary *props = @{
        (id)kIOSurfaceWidth: @(w),
        (id)kIOSurfaceHeight: @(h),
        (id)kIOSurfaceBytesPerElement: @4,
        (id)kIOSurfaceBytesPerRow: @(bpr),
        (id)kIOSurfaceAllocSize: @(bpr * (size_t)h),
        (id)kIOSurfacePixelFormat: @(kCVPixelFormatType_32BGRA)
    };
    return IOSurfaceCreate((__bridge CFDictionaryRef)props);
}

- (instancetype)initWithFrame:(NSRect)frame isPreview:(BOOL)isPreview {
    self = [super initWithFrame:frame isPreview:isPreview];
    if (self) {
        self.animationTimeInterval = 1.0 / 60.0;
        self.wantsLayer = YES;
        self.layer.backgroundColor = [NSColor blackColor].CGColor;

        int32_t w = isPreview ? 640 : G9_SAVER_W;
        int32_t h = isPreview ? 180 : G9_SAVER_H;
        g9_saver_init(&_saver, w, h);
        g9_engine_init(&_telem);
        g9_engine_sample_telemetry(&_telem, NO);

        _surface = create_saver_surface(w, h);
        if (_surface) {
            IOSurfaceLock(_surface, 0, NULL);
            g9_saver_clear(&_saver,
                           (uint32_t *)IOSurfaceGetBaseAddress(_surface),
                           IOSurfaceGetBytesPerRow(_surface) / 4U);
            IOSurfaceUnlock(_surface, 0, NULL);
        }

        _canvasLayer = [CALayer layer];
        _canvasLayer.frame = self.bounds;
        _canvasLayer.autoresizingMask = kCALayerWidthSizable | kCALayerHeightSizable;
        _canvasLayer.contentsGravity = kCAGravityResizeAspectFill;
        _canvasLayer.opaque = YES;
        [self.layer addSublayer:_canvasLayer];

        CGFloat scale = isPreview ? 0.30 : 1.0;

        _clockLayer = [CATextLayer layer];
        _clockLayer.alignmentMode = kCAAlignmentCenter;
        _clockLayer.font = (__bridge CFTypeRef)[NSFont monospacedDigitSystemFontOfSize:78.0 * scale
                                                                                weight:NSFontWeightThin];
        _clockLayer.fontSize = 78.0 * scale;
        _clockLayer.foregroundColor = [NSColor colorWithSRGBRed:0.98 green:0.84 blue:0.46 alpha:0.92].CGColor;
        _clockLayer.shadowColor = [NSColor colorWithSRGBRed:0.13 green:0.83 blue:0.93 alpha:0.85].CGColor;
        _clockLayer.shadowRadius = 14.0 * scale;
        _clockLayer.shadowOpacity = 0.85;
        _clockLayer.shadowOffset = CGSizeZero;
        _clockLayer.contentsScale = 2.0;
        [self.layer addSublayer:_clockLayer];

        _subLayer = [CATextLayer layer];
        _subLayer.alignmentMode = kCAAlignmentCenter;
        _subLayer.font = (__bridge CFTypeRef)[NSFont monospacedSystemFontOfSize:18.0 * scale
                                                                         weight:NSFontWeightMedium];
        _subLayer.fontSize = 18.0 * scale;
        _subLayer.foregroundColor = [NSColor colorWithSRGBRed:0.22 green:0.86 blue:0.95 alpha:0.88].CGColor;
        _subLayer.contentsScale = 2.0;
        [self.layer addSublayer:_subLayer];

        _telemetryLayer = [CATextLayer layer];
        _telemetryLayer.alignmentMode = kCAAlignmentCenter;
        _telemetryLayer.font = (__bridge CFTypeRef)[NSFont monospacedSystemFontOfSize:14.0 * scale
                                                                               weight:NSFontWeightRegular];
        _telemetryLayer.fontSize = 14.0 * scale;
        _telemetryLayer.foregroundColor = [NSColor colorWithSRGBRed:0.88 green:0.74 blue:0.44 alpha:0.75].CGColor;
        _telemetryLayer.contentsScale = 2.0;
        [self.layer addSublayer:_telemetryLayer];

        _fmtMnl = [[NSDateFormatter alloc] init];
        _fmtMnl.dateFormat = @"HH:mm:ss";
        _fmtMnl.timeZone = [NSTimeZone timeZoneWithName:@"Asia/Manila"];
        _fmtLon = [[NSDateFormatter alloc] init];
        _fmtLon.dateFormat = @"HH:mm:ss";
        _fmtLon.timeZone = [NSTimeZone timeZoneWithName:@"Europe/London"];
        _fmtUtc = [[NSDateFormatter alloc] init];
        _fmtUtc.dateFormat = @"HH:mm:ss";
        _fmtUtc.timeZone = [NSTimeZone timeZoneWithAbbreviation:@"UTC"];

        [self layoutTextLayers];
    }
    return self;
}

- (void)dealloc {
    if (_surface) {
        CFRelease(_surface);
        _surface = NULL;
    }
    g9_engine_destroy(&_telem);
}

- (void)layoutTextLayers {
    CGRect b = self.bounds;
    CGFloat driftX = (CGFloat)sin(_saver.time_sec * 0.14) * (b.size.width * 0.04);
    CGFloat driftY = (CGFloat)cos(_saver.time_sec * 0.11) * (b.size.height * 0.03);
    CGFloat cy = b.size.height * 0.50 + driftY;

    _clockLayer.frame = CGRectMake(driftX, cy - 10.0, b.size.width, 96.0);
    _subLayer.frame = CGRectMake(driftX, cy - 42.0, b.size.width, 28.0);
    _telemetryLayer.frame = CGRectMake(0, 26.0, b.size.width, 24.0);
}

- (void)resizeWithOldSuperviewSize:(NSSize)oldSize {
    [super resizeWithOldSuperviewSize:oldSize];
    [self layoutTextLayers];
}

- (void)animateOneFrame {
    @autoreleasepool {
        if (!_surface) {
            return;
        }
        double now = CACurrentMediaTime();
        double dt = (_lastTs > 0.0) ? (now - _lastTs) : (1.0 / 60.0);
        if (dt > 0.1) dt = 0.1;
        _lastTs = now;
        _frameCount++;

        if (_frameCount % 30 == 0) {
            g9_engine_sample_telemetry(&_telem, NO);
        }

        /* Single persistent IOSurface rendered in-place with NEON phosphor decay. */
        IOSurfaceLock(_surface, 0, NULL);
        g9_saver_render(&_saver,
                        (uint32_t *)IOSurfaceGetBaseAddress(_surface),
                        IOSurfaceGetBytesPerRow(_surface) / 4U,
                        dt,
                        _telem.last.activity_score);
        IOSurfaceUnlock(_surface, 0, NULL);

        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        _canvasLayer.contents = nil;
        _canvasLayer.contents = (__bridge id)_surface;
        [self layoutTextLayers];

        if (_frameCount % 12 == 1) {
            static NSArray<NSString *> *kTaglines = nil;
            if (!kTaglines) {
                kTaglines = @[
                    @"CHRONARA 432Hz  ·  TERVIT CHRONOMETER  ·  AARCH64 NEON",
                    @"MODELMULE  ·  TENSORFOLD  ·  SOVEREIGN LOCAL AI",
                    @"ODYSSEY G91F  ·  5120x1440  ·  ZERO-COPY UNIFIED MEMORY"
                ];
            }
            NSDate *d = [NSDate date];
            _clockLayer.string = [_fmtMnl stringFromDate:d];
            NSUInteger idx = (NSUInteger)((_frameCount / 360) % kTaglines.count);
            _subLayer.string = [NSString stringWithFormat:@"%@   |   LON %@   ·   UTC %@",
                                kTaglines[idx],
                                [_fmtLon stringFromDate:d],
                                [_fmtUtc stringFromDate:d]];
            _telemetryLayer.string = [NSString stringWithFormat:
                @"NEON 60 FPS (%u us/frame)  ·  CPU %.1f%%  ·  RAM %.1f/%.0f GB  ·  10G LAN %.1f MB/s",
                _saver.frame_us,
                _telem.last.cpu_pct,
                _telem.last.mem_used_gb,
                _telem.last.mem_total_gb,
                _telem.last.lan_rx_mbps + _telem.last.lan_tx_mbps];
        }
        [CATransaction commit];
    }
}

- (BOOL)hasConfigureSheet {
    return NO;
}

@end
