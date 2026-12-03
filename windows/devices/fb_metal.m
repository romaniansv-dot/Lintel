/* SPDX-License-Identifier: GPL-2.0-or-later */
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>
#import <TargetConditionals.h>

#include <os/lock.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fb_display.h"
#include "fb_damage.h"

/* This is host GPU presentation, not a Windows Direct3D device. */
static NSString *const kFbShaderSource =
    @"#include <metal_stdlib>\n"
     "using namespace metal;\n"
     "struct VOut { float4 pos [[position]]; float2 uv; };\n"
     "vertex VOut fb_vs(uint vid [[vertex_id]], constant float2 &scale [[buffer(0)]]) {\n"
     "  const float2 p[4] = { float2(-1,-1),float2(1,-1),float2(-1,1),float2(1,1) };\n"
     "  const float2 t[4] = { float2(0,1),float2(1,1),float2(0,0),float2(1,0) };\n"
     "  VOut o; o.pos=float4(p[vid]*scale,0,1); o.uv=t[vid]; return o;\n"
     "}\n"
     "fragment float4 fb_fs(VOut in [[stage_in]], texture2d<float> tex [[texture(0)]]) {\n"
     "  constexpr sampler s(mag_filter::linear,min_filter::linear,address::clamp_to_edge);\n"
     "  return float4(tex.sample(s,in.uv).rgb,1);\n"
     "}\n";

enum { kUploadSlots = 3 };
/* Bound presentation memory independently of guest RAM. 4K RGBA fits. */
static const size_t kMaxUploadBytes = 64u * 1024u * 1024u;

@interface HvFbMetalPresenter : NSObject {
@public
    HvFbDisplay *fb;
    /* Only the layer reference/generation cross the UI and renderer threads. */
    os_unfair_lock layerLock;
    CAMetalLayer *layer;
    uint64_t layerGeneration;
    dispatch_queue_t renderQueue;
    dispatch_source_t timer;
    id<MTLDevice> device;
    id<MTLCommandQueue> queue;
    id<MTLRenderPipelineState> pipeline;
    /* All resources/geometry below are renderQueue-owned. The GPU only reads
     * staging slots marked busy; the CPU never mutates an in-flight slot. */
    id<MTLBuffer> uploads[kUploadSlots];
    _Atomic(bool) busy[kUploadSlots];
    id<MTLTexture> texture;
    uint8_t *previous;
    uint32_t texW, texH;
    size_t uploadStride, uploadBytes;
    CGSize lastDrawableSize;
    uint64_t renderedGeneration;
    BOOL forceFullUpload;
    _Atomic(bool) retryFull;
    _Atomic(uint64_t) framesCompleted;
    _Atomic(uint64_t) framesSubmitted;
    _Atomic(uint64_t) framesSkippedBusy;
    _Atomic(uint64_t) bytesUploaded;
    _Atomic(uint64_t) commandFailures;
    _Atomic(int) state;
}
- (instancetype)initWithDisplay:(HvFbDisplay *)display;
- (void)setTargetLayer:(CAMetalLayer *)newLayer;
- (BOOL)prepareWidth:(uint32_t)w height:(uint32_t)h;
- (void)tick;
@end

@implementation HvFbMetalPresenter
- (instancetype)initWithDisplay:(HvFbDisplay *)display {
    if ((self = [super init])) {
        fb = display;
        for (unsigned i = 0; i < kUploadSlots; ++i) atomic_init(&busy[i], false);
        atomic_init(&retryFull, false);
        atomic_init(&framesCompleted, 0);
        atomic_init(&framesSubmitted, 0);
        atomic_init(&framesSkippedBusy, 0);
        atomic_init(&bytesUploaded, 0);
        atomic_init(&commandFailures, 0);
        atomic_init(&state, HV_FB_METAL_UNAVAILABLE);
        layerLock = OS_UNFAIR_LOCK_INIT;
        forceFullUpload = YES;
        device = MTLCreateSystemDefaultDevice();
        if (device) {
            queue = [device newCommandQueue];
            NSError *error = nil;
            id<MTLLibrary> lib = [device newLibraryWithSource:kFbShaderSource options:nil error:&error];
            if (lib) {
                MTLRenderPipelineDescriptor *pd = [[MTLRenderPipelineDescriptor alloc] init];
                pd.vertexFunction = [lib newFunctionWithName:@"fb_vs"];
                pd.fragmentFunction = [lib newFunctionWithName:@"fb_fs"];
                pd.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
                pipeline = [device newRenderPipelineStateWithDescriptor:pd error:&error];
            }
            if (!pipeline || !queue) NSLog(@"Lintel Metal initialization failed: %@", error);
        }
        atomic_store(&state, device && queue && pipeline ? HV_FB_METAL_READY : HV_FB_METAL_UNAVAILABLE);
        renderQueue = dispatch_queue_create("app.lintel.metal-presentation", DISPATCH_QUEUE_SERIAL);
        timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, renderQueue);
        dispatch_source_set_timer(timer, DISPATCH_TIME_NOW, NSEC_PER_SEC / 60, 2 * NSEC_PER_MSEC);
        __weak HvFbMetalPresenter *weakSelf = self;
        dispatch_source_set_event_handler(timer, ^{ [weakSelf tick]; });
        dispatch_resume(timer);
    }
    return self;
}

- (void)dealloc {
    if (timer) dispatch_source_cancel(timer);
    free(previous);
}

- (void)setTargetLayer:(CAMetalLayer *)newLayer {
    /* UIKit/layer configuration stays on the main thread. Do not hold the
     * lock while waiting for drawable acquisition or a GPU completion. */
    dispatch_block_t bind = ^{
        if (newLayer && self->device) {
            newLayer.device = self->device;
            newLayer.pixelFormat = MTLPixelFormatBGRA8Unorm;
            newLayer.framebufferOnly = YES;
            newLayer.maximumDrawableCount = 3;
            newLayer.allowsNextDrawableTimeout = YES;
        }
        os_unfair_lock_lock(&self->layerLock);
        if (self->layer != newLayer) {
            self->layer = newLayer;
            ++self->layerGeneration;
        }
        os_unfair_lock_unlock(&self->layerLock);
    };
    if ([NSThread isMainThread]) bind();
    else dispatch_async(dispatch_get_main_queue(), bind);
}

- (BOOL)prepareWidth:(uint32_t)w height:(uint32_t)h {
    if (texture && texW == w && texH == h) return YES;
    /* A mode switch must not replace buffers owned by in-flight work. */
    for (unsigned i = 0; i < kUploadSlots; ++i)
        if (atomic_load_explicit(&busy[i], memory_order_acquire)) return NO;
    size_t stride = ((size_t)w * 4 + 255) & ~(size_t)255;
    if (!w || !h || w > 8192 || h > 8192 || stride > kMaxUploadBytes / h) {
        atomic_store(&state, HV_FB_METAL_RESOURCE_LIMIT);
        return NO;
    }
    size_t bytes = stride * h;
    /* Release the old mode before allocating a new one to bound peak usage. */
    texture = nil;
    for (unsigned i = 0; i < kUploadSlots; ++i) uploads[i] = nil;
    free(previous);
    previous = NULL;
    texW = texH = 0;
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                             width:w height:h mipmapped:NO];
    td.usage = MTLTextureUsageShaderRead;
    td.storageMode = MTLStorageModePrivate;
    texture = [device newTextureWithDescriptor:td];
    previous = calloc(1, bytes);
    if (!texture || !previous) {
        texture = nil;
        free(previous);
        previous = NULL;
        atomic_store(&state, HV_FB_METAL_RESOURCE_LIMIT);
        return NO;
    }
    texture.label = @"Lintel GPU-private Windows scanout";
    texW = w; texH = h;
    uploadStride = stride; uploadBytes = bytes;
    forceFullUpload = YES;
    return YES;
}

- (void)tick {
    @autoreleasepool {
        os_unfair_lock_lock(&layerLock);
        CAMetalLayer *target = layer;
        uint64_t generation = layerGeneration;
        os_unfair_lock_unlock(&layerLock);
        if (!target || !device || !queue || !pipeline) return;
        const uint8_t *px = NULL;
        uint32_t w = 0, h = 0, stride = 0;
        if (hv_fb_display_get_frame(fb, &px, &w, &h, &stride) != 0) return;
        CGSize size = target.drawableSize;
        if (size.width < 4 || size.height < 4) return;
        if (![self prepareWidth:w height:h]) return;
        unsigned slot = kUploadSlots;
        for (unsigned i = 0; i < kUploadSlots; ++i) {
            bool expected = false;
            if (atomic_compare_exchange_strong_explicit(&busy[i], &expected, true,
                                                        memory_order_acquire, memory_order_relaxed)) {
                slot = i; break;
            }
        }
        if (slot == kUploadSlots) {
            atomic_fetch_add(&framesSkippedBusy, 1);
            return; /* Bounded latency: skip a poll instead of queueing forever. */
        }
        if (!uploads[slot]) {
            uploads[slot] = [device newBufferWithLength:uploadBytes options:MTLResourceStorageModeShared];
            [uploads[slot] setLabel:@"Lintel owned scanout staging"];
        }
        if (!uploads[slot]) {
            atomic_store(&state, HV_FB_METAL_RESOURCE_LIMIT);
            atomic_store_explicit(&busy[slot], false, memory_order_release);
            return;
        }
        BOOL rebind = generation != renderedGeneration;
        BOOL retry = atomic_exchange(&retryFull, false);
        HvFbDamage damage = hv_fb_snapshot_rows(px, stride, [uploads[slot] contents],
                                               uploadStride, previous, w, h,
                                               forceFullUpload || rebind || retry);
        BOOL resized = !CGSizeEqualToSize(size, lastDrawableSize);
        if (!damage.row_count && !resized && !rebind) {
            atomic_store_explicit(&busy[slot], false, memory_order_release);
            return;
        }
        id<CAMetalDrawable> drawable = [target nextDrawable];
        id<MTLCommandBuffer> command = drawable ? [queue commandBuffer] : nil;
        if (!command) {
            forceFullUpload = YES; /* Snapshot advanced but no upload happened. */
            atomic_store_explicit(&busy[slot], false, memory_order_release);
            return;
        }
        command.label = @"Lintel scanout upload and GPU scaling";
        uint64_t uploaded = 0;
        if (damage.row_count) {
            id<MTLBlitCommandEncoder> blit = [command blitCommandEncoder];
            if (!blit) {
                forceFullUpload = YES;
                atomic_store_explicit(&busy[slot], false, memory_order_release);
                return;
            }
            [blit copyFromBuffer:uploads[slot]
                    sourceOffset:(size_t)damage.first_row * uploadStride
               sourceBytesPerRow:uploadStride
             sourceBytesPerImage:uploadBytes
                      sourceSize:MTLSizeMake(w, damage.row_count, 1)
                       toTexture:texture destinationSlice:0 destinationLevel:0
               destinationOrigin:MTLOriginMake(0, damage.first_row, 0)];
            [blit endEncoding];
            uploaded = (uint64_t)w * 4 * damage.row_count;
        }
        float dstAspect = (float)(drawable.texture.width) / (float)(drawable.texture.height);
        float srcAspect = (float)w / (float)h;
        float scale[2] = {1, 1};
        if (dstAspect > srcAspect) scale[0] = srcAspect / dstAspect;
        else scale[1] = dstAspect / srcAspect;
        MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
        pass.colorAttachments[0].texture = drawable.texture;
        pass.colorAttachments[0].loadAction = MTLLoadActionClear;
        pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
        pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        id<MTLRenderCommandEncoder> encoder = [command renderCommandEncoderWithDescriptor:pass];
        if (!encoder) {
            forceFullUpload = YES;
            atomic_store_explicit(&busy[slot], false, memory_order_release);
            return;
        }
        [encoder setRenderPipelineState:pipeline];
        [encoder setVertexBytes:scale length:sizeof(scale) atIndex:0];
        [encoder setFragmentTexture:texture atIndex:0];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        [encoder endEncoding];
        [command presentDrawable:drawable];
        [command addCompletedHandler:^(id<MTLCommandBuffer> done) {
            if (done.status == MTLCommandBufferStatusCompleted) {
                atomic_fetch_add(&self->framesCompleted, 1);
                atomic_store(&self->state, HV_FB_METAL_ACTIVE);
            } else {
                atomic_fetch_add(&self->commandFailures, 1);
                atomic_store(&self->retryFull, true);
                atomic_store(&self->state, HV_FB_METAL_COMMAND_ERROR);
                NSLog(@"Lintel Metal command failed: %@", done.error);
            }
            atomic_store_explicit(&self->busy[slot], false, memory_order_release);
        }];
        [command commit];
        atomic_fetch_add(&framesSubmitted, 1);
        atomic_fetch_add(&bytesUploaded, uploaded);
        forceFullUpload = NO;
        lastDrawableSize = size;
        renderedGeneration = generation;
    }
}
@end

static HvFbMetalPresenter *ensure_presenter(HvFbDisplay *fb) {
    if (!fb) return nil;
    pthread_mutex_lock(&fb->mu);
    HvFbMetalPresenter *p = (__bridge HvFbMetalPresenter *)fb->metal;
    if (!p) {
        p = [[HvFbMetalPresenter alloc] initWithDisplay:fb];
        fb->metal = (__bridge_retained void *)p;
    }
    pthread_mutex_unlock(&fb->mu);
    return p;
}

/* Do not instantiate a renderer just to read diagnostics. */
static HvFbMetalPresenter *existing_presenter(HvFbDisplay *fb) {
    if (!fb) return nil;
    pthread_mutex_lock(&fb->mu);
    HvFbMetalPresenter *p = (__bridge HvFbMetalPresenter *)fb->metal;
    pthread_mutex_unlock(&fb->mu);
    return p;
}

void hv_fb_metal_set_layer(HvFbDisplay *fb, void *ca_metal_layer) {
    [ensure_presenter(fb) setTargetLayer:(__bridge CAMetalLayer *)ca_metal_layer];
}

uint64_t hv_fb_metal_frames(HvFbDisplay *fb) {
    HvFbMetalPresenter *p = existing_presenter(fb);
    return p ? atomic_load_explicit(&p->framesCompleted, memory_order_relaxed) : 0;
}

void hv_fb_metal_get_stats(HvFbDisplay *fb, HvFbMetalStats *out) {
    if (!out) return;
    memset(out, 0, sizeof *out);
    HvFbMetalPresenter *p = existing_presenter(fb);
    if (!p) return;
    out->state = atomic_load(&p->state);
    if (p->device.name) snprintf(out->device_name, sizeof out->device_name, "%s", p->device.name.UTF8String);
    out->submitted = atomic_load(&p->framesSubmitted);
    out->completed = atomic_load(&p->framesCompleted);
    out->skipped_busy = atomic_load(&p->framesSkippedBusy);
    out->uploaded_bytes = atomic_load(&p->bytesUploaded);
    out->command_failures = atomic_load(&p->commandFailures);
}

int hv_fb_save_png(HvFbDisplay *fb, const char *path) {
    if (!fb || !path) return -1;
    const uint8_t *px = NULL;
    uint32_t w = 0, h = 0, stride = 0;
    if (hv_fb_display_get_frame(fb, &px, &w, &h, &stride) != 0) return -1;

    @autoreleasepool {
        size_t total = (size_t)stride * h;
        uint8_t *copy = malloc(total);
        if (!copy) return -1;
        memcpy(copy, px, total);
        /* Ensure alpha byte is 0xff (XRGB8888 leaves X=0x00) */
        for (uint32_t y = 0; y < h; y++) {
            uint8_t *row = copy + (size_t)y * stride;
            for (uint32_t x = 0; x < w; x++) row[x * 4 + 3] = 0xff;
        }

        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        CGDataProviderRef prov = CGDataProviderCreateWithData(NULL, copy, total, NULL);
        CGBitmapInfo bmi = kCGBitmapByteOrder32Little | (CGBitmapInfo)kCGImageAlphaNoneSkipFirst;
        CGImageRef img = CGImageCreate(w, h, 8, 32, stride, cs, bmi, prov, NULL, false, kCGRenderingIntentDefault);
        int rc = -1;
        if (img) {
            NSURL *url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path]];
            CGImageDestinationRef dst = CGImageDestinationCreateWithURL((__bridge CFURLRef)url, CFSTR("public.png"), 1, NULL);
            if (dst) {
                CGImageDestinationAddImage(dst, img, NULL);
                if (CGImageDestinationFinalize(dst)) rc = 0;
                CFRelease(dst);
            }
            CGImageRelease(img);
        }
        CGDataProviderRelease(prov);
        CGColorSpaceRelease(cs);
        free(copy);
        return rc;
    }
}
