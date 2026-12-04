/* SPDX-License-Identifier: GPL-2.0-or-later */
#import "winios_bridge.h"

#include "hvsparse.h"
#include "share.h"
#include "winios_jit.h"
#include "winios_ram_plan.h"
#include "lintel_display_request.h"
#include "winvm.h"

#import <AVFoundation/AVFoundation.h>
#import <UIKit/UIKit.h>
#include <errno.h>
#include <mach/mach_time.h>
#include <math.h>
#include <os/lock.h>
#include <sys/stat.h>
#include <stdlib.h>

static WinIOSBridge *s_shared_bridge = nil;

@interface WinIOSBridge () {
    BOOL _vmRunning;
    BOOL _hasStarted;
    BOOL _creating;
    int _requestedCPUs;
    uint64_t _requestedRamMB;
    BOOL _unpacking;
    double _unpackProgress;
    NSString *_vmStatus;
    dispatch_queue_t _diagQueue;
    dispatch_source_t _diagTimer;
    CFAbsoluteTime _bootStartTime;
    uint64_t _configuredRamMB;
    int _configuredCPUs;
    CAMetalLayer *__weak _pendingLayer;
    uint64_t _diagTickCount;
    uint64_t _lastMachTicks;
    uint64_t _lastWfiTicks;
    double _lastWfiIdlePct;

    os_unfair_lock _metricsLock;
    CGSize _screenSizePts;
    CGFloat _screenScale;
    NSInteger _hingeStatus;
    double _hingeAngleDegrees;
}
- (void)handleVMExitWithReason:(NSString *)reason;
- (void)updateUnpackProgress:(double)frac;
- (void)startDiagTimer;
- (void)stopDiagTimer;
@end

static void vm_exit_trampoline(int reason) {
    NSString *r = [NSString stringWithUTF8String:hv_winvm_reason_name(reason)];
    dispatch_async(dispatch_get_main_queue(), ^{
        [s_shared_bridge handleVMExitWithReason:r];
    });
}

typedef struct UnpackCtx {
    __unsafe_unretained WinIOSBridge *bridge;
    CFAbsoluteTime lastUpdate;
} UnpackCtx;

static void unpack_progress_cb(uint64_t done, uint64_t total, void *opaque) {
    UnpackCtx *ctx = (UnpackCtx *)opaque;
    CFAbsoluteTime now = CFAbsoluteTimeGetCurrent();
    if (done < total && now - ctx->lastUpdate < 0.2) return;
    ctx->lastUpdate = now;
    double frac = total ? (double)done / (double)total : 0.0;
    WinIOSBridge *b = ctx->bridge;
    dispatch_async(dispatch_get_main_queue(), ^{
        [b updateUnpackProgress:frac];
    });
}

@implementation WinIOSBridge

+ (WinIOSBridge *)shared {
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        s_shared_bridge = [[WinIOSBridge alloc] init];
    });
    return s_shared_bridge;
}

- (instancetype)init {
    if ((self = [super init])) {
        _vmStatus = @"Ready to set up";
        _requestedCPUs = 4;
        _requestedRamMB = 4096;
        _metricsLock = OS_UNFAIR_LOCK_INIT;
        _screenSizePts = CGSizeZero;
        _screenScale = 3.0;
        _hingeStatus = 0;
        _hingeAngleDegrees = -1.0;
        NSUserDefaults *ud = [NSUserDefaults standardUserDefaults];
        BOOL safariDefault = [ud boolForKey:@"lintel.safariOAuth"];
        hv_share_set_url_handler_enabled(safariDefault ? 1 : 0);
        dispatch_queue_attr_t attr = dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0);
        _diagQueue = dispatch_queue_create("app.lintel.windows.diag", attr);
        NSNotificationCenter *nc = [NSNotificationCenter defaultCenter];
        [nc addObserver:self selector:@selector(onAppBackgroundOrTerminate:) name:UIApplicationDidEnterBackgroundNotification object:nil];
        [nc addObserver:self selector:@selector(onAppBackgroundOrTerminate:) name:UIApplicationWillTerminateNotification object:nil];
        [nc addObserver:self selector:@selector(onAudioInterruption:) name:AVAudioSessionInterruptionNotification object:nil];
    }
    return self;
}

- (void)configureAudioSessionAndMicPermission {
    AVAudioSession *session = [AVAudioSession sharedInstance];
    BOOL microphone = [[NSUserDefaults standardUserDefaults] boolForKey:@"lintel.microphone"];
    if (!microphone) {
        [session setCategory:AVAudioSessionCategoryPlayback error:nil];
        [session setActive:YES error:nil];
        return;
    }
    [session setCategory:AVAudioSessionCategoryPlayAndRecord
            withOptions:AVAudioSessionCategoryOptionDefaultToSpeaker | AVAudioSessionCategoryOptionAllowBluetooth
                  error:nil];
    [AVAudioApplication requestRecordPermissionWithCompletionHandler:^(BOOL granted) {
        dispatch_async(dispatch_get_main_queue(), ^{
            [[AVAudioSession sharedInstance] setCategory:granted ? AVAudioSessionCategoryPlayAndRecord : AVAudioSessionCategoryPlayback error:nil];
            [[AVAudioSession sharedInstance] setActive:YES error:nil];
        });
    }];
    [session setPreferredSampleRate:48000 error:nil];
    [session setActive:YES error:nil];
}

- (void)onAudioInterruption:(NSNotification *)note {
    NSNumber *typeNum = note.userInfo[AVAudioSessionInterruptionTypeKey];
    if (typeNum && typeNum.unsignedIntegerValue == AVAudioSessionInterruptionTypeEnded) {
        [[AVAudioSession sharedInstance] setActive:YES error:nil];
    }
}

- (void)onAppBackgroundOrTerminate:(NSNotification *)note {
    (void)note;
    if (_vmRunning) {
        dispatch_async(_diagQueue, ^{
            hv_winvm_flush_disks();
        });
    }
}

- (void)notifyChanged {
    if ([NSThread isMainThread]) {
        if (self.onStateChanged) self.onStateChanged();
    } else {
        dispatch_async(dispatch_get_main_queue(), ^{
            if (self.onStateChanged) self.onStateChanged();
        });
    }
}

- (void)updateScreenSize:(CGSize)size scale:(CGFloat)scale {
    os_unfair_lock_lock(&_metricsLock);
    _screenSizePts = size;
    if (scale > 0.0) _screenScale = scale;
    os_unfair_lock_unlock(&_metricsLock);
}

- (void)updateHingeStatus:(NSInteger)status angleDegrees:(double)angleDegrees {
    os_unfair_lock_lock(&_metricsLock);
    _hingeStatus = status;
    _hingeAngleDegrees = angleDegrees;
    os_unfair_lock_unlock(&_metricsLock);
}

- (void)installTrapGuard {
    winios_jit_install_trap_handler();
    UIScreen *mainScreen = [UIScreen mainScreen];
    [self updateScreenSize:mainScreen.bounds.size scale:mainScreen.scale];
    [self notifyChanged];
}

- (BOOL)tryAcquireJIT:(BOOL)detachAfter {
    NSInteger selected = [[NSUserDefaults standardUserDefaults] integerForKey:@"lintel.ramMB"];
    if (selected < 2048) selected = 4096;
    uint64_t physicalMB = [NSProcessInfo processInfo].physicalMemory >> 20;
    uint64_t maximumMB = (physicalMB / 256) * 256;
    BOOL tryMaximum = maximumMB >= 2048 && (uint64_t)selected == maximumMB;
    BOOL ok = winios_jit_acquire(WINIOS_JIT_DEFAULT_BYTES, detachAfter, (uint64_t)selected, tryMaximum);
    dispatch_async(_diagQueue, ^{
        [self writeDiagnosticsSnapshot];
    });
    [self notifyChanged];
    return ok;
}

- (BOOL)isJITLive {
    return winios_jit_is_live();
}

- (BOOL)isDebuggerAttached {
    return winios_jit_is_debugger_attached();
}

- (BOOL)isVMRunning {
    return _vmRunning;
}

- (BOOL)isUnpacking {
    return _unpacking;
}

- (double)unpackProgress {
    return _unpackProgress;
}

- (NSString *)jitStatusText {
    return [NSString stringWithUTF8String:winios_jit_status_text()];
}

- (NSString *)vmStatusText {
    return _vmStatus;
}

- (uint32_t)framebufferWidth {
    uint32_t w = 0, h = 0;
    if (_vmRunning && hv_winvm_display_size(&w, &h) == 0) return w;
    return 0;
}

- (uint32_t)framebufferHeight {
    uint32_t w = 0, h = 0;
    if (_vmRunning && hv_winvm_display_size(&w, &h) == 0) return h;
    return 0;
}

- (uint64_t)presentedFrames {
    return _vmRunning ? hv_winvm_display_frames() : 0;
}

- (uint64_t)availableMemoryMB {
    return (uint64_t)(winios_available_memory_bytes() >> 20);
}

- (BOOL)usbKeyboardReady {
    if (!_vmRunning) return NO;
    int kr = 0;
    hv_winvm_usb_stats(&kr, NULL, NULL);
    return kr != 0;
}

- (BOOL)usbTabletReady {
    if (!_vmRunning) return NO;
    int tr = 0;
    hv_winvm_usb_stats(NULL, &tr, NULL);
    return tr != 0;
}

- (uint64_t)usbEventsDelivered {
    if (!_vmRunning) return 0;
    uint64_t d = 0;
    hv_winvm_usb_stats(NULL, NULL, &d);
    return d;
}

- (NSString *)documentsPath {
    return NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject ?: NSTemporaryDirectory();
}

- (NSString *)machineDirectory {
    NSString *dir = [[self documentsPath] stringByAppendingPathComponent:@"Machines/Win11"];
    [[NSFileManager defaultManager] createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    return dir;
}

- (BOOL)hasRawDiskImageAt:(NSString *)dir {
    NSString *raw = [dir stringByAppendingPathComponent:@"windows11.img"];
    NSDictionary *attrs = [[NSFileManager defaultManager] attributesOfItemAtPath:raw error:nil];
    return attrs && [attrs fileSize] >= (64ull << 20);
}

- (BOOL)configureCPUCount:(int)count memoryMB:(uint64_t)memoryMB {
    if (_vmRunning || _unpacking || _creating || _hasStarted) return NO;
    int maxCPUs = HV_MAX_CPUS;
    uint64_t physicalMB = [NSProcessInfo processInfo].physicalMemory >> 20;
    if (count < 1 || count > maxCPUs || memoryMB < 2048 ||
        !physicalMB || memoryMB > physicalMB || memoryMB % 256) return NO;
    _requestedCPUs = count;
    _requestedRamMB = memoryMB;
    return YES;
}

- (BOOL)needsSparseUnpack {
    NSString *dir = [self machineDirectory];
    // A raw disk always wins: it may contain the user's most recent writes.
    if ([[NSFileManager defaultManager] fileExistsAtPath:[dir stringByAppendingPathComponent:@"windows11.img"]]) return NO;
    return [[NSFileManager defaultManager] fileExistsAtPath:[dir stringByAppendingPathComponent:@"windows11.hvsparse"]];
}

- (BOOL)hasProvisionedMachine {
    NSString *dir = [self machineDirectory];
    NSFileManager *fm = [NSFileManager defaultManager];
    if (![fm fileExistsAtPath:[dir stringByAppendingPathComponent:@"code.fd"]]) return NO;
    if (![fm fileExistsAtPath:[dir stringByAppendingPathComponent:@"vars.fd"]]) return NO;
    return [self hasRawDiskImageAt:dir] || [self needsSparseUnpack];
}

- (void)updateUnpackProgress:(double)frac {
    _unpackProgress = frac;
    _vmStatus = [NSString stringWithFormat:@"Unpacking Windows 11 NVMe image (%.0f%%)...", frac * 100.0];
    dispatch_async(_diagQueue, ^{
        [self writeDiagnosticsSnapshot];
    });
    [self notifyChanged];
}

- (void)bindMetalLayer:(nullable CAMetalLayer *)layer {
    _pendingLayer = layer;
    if (_vmRunning) {
        hv_winvm_set_display_layer((__bridge void *)layer);
    }
}

- (void)prepareAndStartWithLayer:(nullable CAMetalLayer *)layer {
    if (layer) _pendingLayer = layer;
    if (_vmRunning || _unpacking || _creating) return;
    if (_hasStarted) {
        _vmStatus = @"Close and reopen Lintel before starting another session.";
        [self notifyChanged];
        return;
    }

    if (!self.isJITLive) {
        [self tryAcquireJIT:YES];
        if (!self.isJITLive) {
            _vmStatus = @"JIT required. Enable it with StikDebug or the documented LLDB launcher.";
            dispatch_async(_diagQueue, ^{ [self writeDiagnosticsSnapshot]; });
            [self notifyChanged];
            return;
        }
    }

    if (![self hasProvisionedMachine]) {
        _vmStatus = @"Place code.fd, vars.fd, and windows11.hvsparse in Documents/Machines/Win11";
        dispatch_async(_diagQueue, ^{ [self writeDiagnosticsSnapshot]; });
        [self notifyChanged];
        return;
    }

    NSString *dir = [self machineDirectory];
    if ([self needsSparseUnpack]) {
        _unpacking = YES;
        _unpackProgress = 0.0;
        _vmStatus = @"Unpacking Windows 11 NVMe image (0%)...";
        dispatch_async(_diagQueue, ^{ [self writeDiagnosticsSnapshot]; });
        [self notifyChanged];

        NSString *src = [dir stringByAppendingPathComponent:@"windows11.hvsparse"];
        NSString *dst = [dir stringByAppendingPathComponent:@"windows11.img"];
        NSString *tmpDst = [dir stringByAppendingPathComponent:@"windows11.img.unpacking"];

        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            unlink(tmpDst.fileSystemRepresentation);
            UnpackCtx ctx = {.bridge = self, .lastUpdate = 0};
            HvSparseError unpackError = {0};
            int rc = hv_sparse_unpack_ex(src.fileSystemRepresentation, tmpDst.fileSystemRepresentation, unpack_progress_cb, &ctx, &unpackError);
            dispatch_async(dispatch_get_main_queue(), ^{
                self->_unpacking = NO;
                if (rc == 0) {
                    // link() atomically refuses to overwrite a disk imported during unpacking.
                    if (link(tmpDst.fileSystemRepresentation, dst.fileSystemRepresentation) == 0) {
                        unlink(tmpDst.fileSystemRepresentation);
                        self->_unpackProgress = 1.0;
                        [self startConfiguredVMInDirectory:dir];
                    } else {
                        unlink(tmpDst.fileSystemRepresentation);
                        self->_vmStatus = @"Could not publish the unpacked disk. Existing files were preserved.";
                        [self notifyChanged];
                    }
                    // Keep the packed source; the user can remove it in Files after verification.
                } else {
                    unlink(tmpDst.fileSystemRepresentation);
                    NSString *detail;
                    if (unpackError.system_errno == ENOSPC || unpackError.system_errno == EDQUOT) {
                        detail = @"Not enough free storage to unpack Windows. Free space and try again; keep the original file.";
                    } else if (unpackError.kind == HV_SPARSE_BAD_FORMAT) {
                        detail = @"The Windows disk file is incomplete or invalid. Verify its SHA-256 against the converter's SHA256SUMS and copy it again if needed.";
                    } else if (unpackError.kind == HV_SPARSE_MEMORY) {
                        detail = @"Not enough memory to unpack Windows. Close other apps and try again.";
                    } else {
                        NSString *stage = @"unpacking";
                        if (unpackError.kind == HV_SPARSE_SOURCE_OPEN || unpackError.kind == HV_SPARSE_SOURCE_READ) stage = @"reading the packed disk";
                        else if (unpackError.kind == HV_SPARSE_DEST_CREATE || unpackError.kind == HV_SPARSE_DEST_SIZE || unpackError.kind == HV_SPARSE_DEST_WRITE || unpackError.kind == HV_SPARSE_DEST_SYNC) stage = @"creating the Windows disk";
                        NSString *reason = unpackError.system_errno ? [NSError errorWithDomain:NSPOSIXErrorDomain code:unpackError.system_errno userInfo:nil].localizedDescription : @"unknown error";
                        detail = [NSString stringWithFormat:@"Error %@: %@ (code %d). The original disk is preserved.", stage, reason, unpackError.system_errno];
                    }
                    self->_vmStatus = detail;
                    dispatch_async(self->_diagQueue, ^{ [self writeDiagnosticsSnapshot]; });
                    [self notifyChanged];
                }
            });
        });
        return;
    }

    [self startConfiguredVMInDirectory:dir];
}

- (void)startConfiguredVMInDirectory:(NSString *)dir {
    if (_vmRunning) return;
    [self configureAudioSessionAndMicPermission];
    BOOL micAllowed = [[NSUserDefaults standardUserDefaults] boolForKey:@"lintel.microphone"] &&
        [AVAudioSession sharedInstance].recordPermission == AVAudioSessionRecordPermissionGranted;
    setenv("LINTEL_ALLOW_MICROPHONE", micAllowed ? "1" : "0", 1);

    WinIosDualMapping jit = winios_jit_mapping();
    if (!jit.rx_addr || !jit.rw_addr) {
        _vmStatus = @"Error: JIT region missing";
        [self notifyChanged];
        return;
    }

    NSString *ramBacking = [NSTemporaryDirectory() stringByAppendingPathComponent:@"win11_guest_ram.bin"];
    setenv("HV_RAM_FILE", ramBacking.fileSystemRepresentation, 1);

    uint64_t preallocBytes = 0;
    void *preallocRam = winios_jit_guest_ram(&preallocBytes);
    uint64_t ramMB = _requestedRamMB;
    uint64_t budgetMB = preallocRam ? (preallocBytes >> 20) : [self availableMemoryMB];
    if (!preallocRam) budgetMB = budgetMB > 768 ? budgetMB - 768 : 0;
    ramMB = winios_ram_for_start(ramMB, budgetMB);
    if (ramMB == 0) {
        _vmStatus = @"Not enough memory to start Windows. Close other apps and reopen Lintel.";
        [self notifyChanged];
        return;
    }

    NSString *sharedDir = [[self documentsPath] stringByAppendingPathComponent:@"Shared"];
    [[NSFileManager defaultManager] createDirectoryAtPath:sharedDir withIntermediateDirectories:YES attributes:nil error:nil];
    /* Keep AF_UNIX sun_path well under Darwin's 104-byte limit (~82 bytes vs 106 bytes) */
    NSString *rawTmp = [NSTemporaryDirectory() stringByReplacingOccurrencesOfString:@"/private/var/" withString:@"/var/"];
    NSString *shareSock = [rawTmp stringByAppendingPathComponent:@"s"];
    unlink(shareSock.fileSystemRepresentation);

    NSString *codePath = [dir stringByAppendingPathComponent:@"code.fd"];
    NSString *varsPath = [dir stringByAppendingPathComponent:@"vars.fd"];
    NSString *hdCode = [dir stringByAppendingPathComponent:@"code-display.fd"];
    BOOL hdRequested = [[NSUserDefaults standardUserDefaults] boolForKey:@"lintel.screenAwareDisplay"];
    uint32_t displayWidth = 0, displayHeight = 0;
    if (hdRequested) {
        NSFileManager *fm = [NSFileManager defaultManager];
        if (![fm fileExistsAtPath:hdCode]) {
            _vmStatus = @"Import the experimental display firmware in Settings, or turn off Screen-matched display.";
            [self notifyChanged]; return;
        }
        // This is intentionally a separate NVRAM file. Never overwrite existing vars.fd.
        NSString *hdVars = [dir stringByAppendingPathComponent:@"vars-display.fd"];
        if (![fm fileExistsAtPath:hdVars]) {
            NSString *stage = [dir stringByAppendingPathComponent:[NSString stringWithFormat:@".vars-display-%@", NSUUID.UUID.UUIDString]];
            NSError *copyError = nil;
            if (![fm copyItemAtPath:varsPath toPath:stage error:&copyError] ||
                ![fm moveItemAtPath:stage toPath:hdVars error:&copyError]) {
                [fm removeItemAtPath:stage error:nil];
                _vmStatus = [NSString stringWithFormat:@"Could not prepare separate display firmware settings: %@", copyError.localizedDescription];
                [self notifyChanged]; return;
            }
        }
        codePath = hdCode; varsPath = hdVars;
        os_unfair_lock_lock(&_metricsLock);
        CGSize size = _screenSizePts; CGFloat pixelScale = _screenScale;
        os_unfair_lock_unlock(&_metricsLock);
        if (!lintel_display_request(size.width, size.height, pixelScale, &displayWidth, &displayHeight)) {
            _vmStatus = @"Could not determine the screen size. Reopen Lintel with the screen visible and try again.";
            [self notifyChanged]; return;
        }
    }
    NSString *diskPath = [dir stringByAppendingPathComponent:@"windows11.img"];
    NSString *driverPath = [dir stringByAppendingPathComponent:@"network-drivers.img"];
    NSFileManager *fileManager = [NSFileManager defaultManager];
    BOOL hasDriverDisk = [fileManager fileExistsAtPath:driverPath];
    /* Never let Windows write to the imported image. Give it a fresh, writable
       temporary copy so it can mount FAT media and update volume metadata. */
    NSString *driverWorkPath = nil;
    if (hasDriverDisk) {
        NSString *name = [NSString stringWithFormat:@"lintel-net-%@.img", NSUUID.UUID.UUIDString];
        driverWorkPath = [NSTemporaryDirectory() stringByAppendingPathComponent:name];
        NSError *copyError = nil;
        if (![fileManager copyItemAtPath:driverPath toPath:driverWorkPath error:&copyError]) {
            _vmStatus = [NSString stringWithFormat:@"Could not prepare the network driver disk: %@", copyError.localizedDescription];
            [self notifyChanged];
            return;
        }
    }

    _configuredRamMB = ramMB;
    _configuredCPUs = _requestedCPUs;

    NSString *dxmtPath = [[[NSBundle mainBundle].bundlePath
        stringByAppendingPathComponent:@"Frameworks"]
        stringByAppendingPathComponent:@"libdxmt-native.dylib"];
    if ([[NSFileManager defaultManager] fileExistsAtPath:dxmtPath]) {
        const char *nativeDXMT = dxmtPath.fileSystemRepresentation;
        setenv("NPT_BACKEND", "dxmt", 1);
        setenv("NPT_D3D11_LIBRARY_PATH", nativeDXMT, 1);
        setenv("NPT_DXGI_LIBRARY_PATH", nativeDXMT, 1);
        setenv("NPT_D3D12_LIBRARY_PATH", nativeDXMT, 1);
    } else {
        unsetenv("NPT_BACKEND");
        unsetenv("NPT_D3D11_LIBRARY_PATH");
        unsetenv("NPT_DXGI_LIBRARY_PATH");
        unsetenv("NPT_D3D12_LIBRARY_PATH");
    }

    HvWinVmConfig cfg = {
        .code_fd = codePath.fileSystemRepresentation,
        .vars_fd = varsPath.fileSystemRepresentation,
        .disk0 = diskPath.fileSystemRepresentation,
        .disk1 = driverWorkPath ? driverWorkPath.fileSystemRepresentation : NULL,
        .share_dir = sharedDir.fileSystemRepresentation,
        .share_sock = shareSock.fileSystemRepresentation,
        .ncpus = _configuredCPUs,
        .ram_mb = _configuredRamMB,
        .jit_bytes = jit.size,
        .jit_rx = jit.rx_addr,
        .jit_rw = jit.rw_addr,
        .prealloc_ram = preallocRam,
        .no_net = [[NSUserDefaults standardUserDefaults] boolForKey:@"lintel.networkDisabled"] ? 1 : 0,
        .enable_sound = 1,
        .log = 0,
        .stats_interval = 0,
        .disk1_writable = driverWorkPath ? 1 : 0,
        .display_width = displayWidth,
        .display_height = displayHeight,
    };

    _creating = YES;
    _hasStarted = YES; // The upstream engine does not yet support safe reinitialization.
    char err[256] = {0};
    int createResult = hv_winvm_create(&cfg, err, sizeof err);
    /* The engine has opened the file; unlinking leaves its open fd usable. */
    if (driverWorkPath) [fileManager removeItemAtPath:driverWorkPath error:nil];
    if (createResult != 0) {
        _creating = NO;
        _vmStatus = [NSString stringWithFormat:@"VM create failed: %s. Reopen Lintel before retrying.", err];
        dispatch_async(_diagQueue, ^{ [self writeDiagnosticsSnapshot]; });
        [self notifyChanged];
        return;
    }

    CAMetalLayer *layer = _pendingLayer;
    if (layer) {
        hv_winvm_set_display_layer((__bridge void *)layer);
    }

    _creating = NO;
    _vmRunning = YES;
    _bootStartTime = CFAbsoluteTimeGetCurrent();
    _diagTickCount = 0;
    _lastMachTicks = mach_absolute_time();
    _lastWfiTicks = 0;
    _lastWfiIdlePct = 0.0;
    _vmStatus = _configuredRamMB < _requestedRamMB
        ? [NSString stringWithFormat:@"Running with %llu MB RAM (requested %llu MB). iOS memory is limited; reopen Lintel after changing memory.", _configuredRamMB, _requestedRamMB]
        : [NSString stringWithFormat:@"Running Windows 11 ARM64 (%d vCPUs, %llu MB RAM)", _configuredCPUs, _configuredRamMB];
    [[UIApplication sharedApplication] setIdleTimerDisabled:YES];

    hv_winvm_start(1, vm_exit_trampoline);

    [self startDiagTimer];
    dispatch_async(_diagQueue, ^{ [self writeDiagnosticsSnapshot]; });
    [self notifyChanged];
}

- (void)startDiagTimer {
    [self stopDiagTimer];
    dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, _diagQueue);
    dispatch_source_set_timer(timer,
                              dispatch_time(DISPATCH_TIME_NOW, (int64_t)(5 * NSEC_PER_SEC)),
                              8ull * NSEC_PER_SEC,
                              1ull * NSEC_PER_SEC);
    __weak typeof(self) weakSelf = self;
    dispatch_source_set_event_handler(timer, ^{
        typeof(self) strongSelf = weakSelf;
        if (!strongSelf) return;
        [strongSelf onDiagTickBackground];
    });
    _diagTimer = timer;
    dispatch_resume(timer);
}

- (void)stopDiagTimer {
    if (_diagTimer) {
        dispatch_source_cancel(_diagTimer);
        _diagTimer = nil;
    }
}

- (void)onDiagTickBackground {
    _diagTickCount++;
    [self writeDiagnosticsSnapshot];
    if (_vmRunning) {
        if ((_diagTickCount % 4u) == 0u) {
            hv_winvm_flush_disks();
        }
        if (getenv("LINTEL_DEBUG_SCREENSHOT") != NULL) {
            NSString *docs = [self documentsPath];
            NSString *tmpPng = [docs stringByAppendingPathComponent:@"latest_screen.png.tmp"];
            NSString *dstPng = [docs stringByAppendingPathComponent:@"latest_screen.png"];
            if (hv_winvm_save_png(tmpPng.fileSystemRepresentation) == 0) {
                rename(tmpPng.fileSystemRepresentation, dstPng.fileSystemRepresentation);
            }
        }
    }
    [self notifyChanged];
}

- (void)writeDiagnosticsSnapshot {
    NSString *docs = [self documentsPath];
    NSString *statusFile = [docs stringByAppendingPathComponent:@"boot_status.txt"];
    BOOL running = _vmRunning;
    double uptime = running ? (CFAbsoluteTimeGetCurrent() - _bootStartTime) : 0.0;
    uint32_t w = [self framebufferWidth], h = [self framebufferHeight];
    uint64_t frames = [self presentedFrames];

    int kbdReady = 0, tabReady = 0;
    uint64_t usbDelivered = 0;
    uint64_t jitUsedBytes = 0, jitCapBytes = 0, jitFullFlushes = 0, wfiTicks = 0;
    double wfiIdlePct = _lastWfiIdlePct;
    if (running) {
        hv_winvm_usb_stats(&kbdReady, &tabReady, &usbDelivered);
        hv_winvm_engine_stats(&jitUsedBytes, &jitCapBytes, &jitFullFlushes, &wfiTicks);
        uint64_t nowMach = mach_absolute_time();
        if (_lastMachTicks > 0 && nowMach > _lastMachTicks && wfiTicks >= _lastWfiTicks && _configuredCPUs > 0) {
            double pct = 100.0 * (double)(wfiTicks - _lastWfiTicks) /
                         ((double)(nowMach - _lastMachTicks) * (double)_configuredCPUs);
            if (pct < 0.0) pct = 0.0;
            if (pct > 100.0) pct = 100.0;
            wfiIdlePct = pct;
            _lastWfiIdlePct = pct;
        }
        _lastMachTicks = nowMach;
        _lastWfiTicks = wfiTicks;
    }

    os_unfair_lock_lock(&_metricsLock);
    CGSize pt = _screenSizePts;
    CGFloat scale = _screenScale;
    NSInteger hingeStatus = _hingeStatus;
    double hingeDeg = _hingeAngleDegrees;
    os_unfair_lock_unlock(&_metricsLock);

    NSString *txt = [NSString stringWithFormat:
        @"vm_running: %@\n"
        @"vm_status: %@\n"
        @"jit_live: %@\n"
        @"jit_status: %@\n"
        @"uptime_sec: %.1f\n"
        @"cpus: %d\n"
        @"ram_mb: %llu\n"
        @"avail_mem_mb: %llu\n"
        @"jit_used_mb: %.1f\n"
        @"jit_cap_mb: %.0f\n"
        @"jit_full_flushes: %llu\n"
        @"wfi_idle_pct: %.1f\n"
        @"fb_size: %ux%u\n"
        @"frames_presented: %llu\n"
        @"usb_kbd_ready: %d\n"
        @"usb_tab_ready: %d\n"
        @"usb_delivered: %llu\n"
        @"share_up: %d\n"
        @"oauth_safari: %d\n"
        @"hinge_status: %ld\n"
        @"hinge_angle_deg: %.1f\n"
        @"screen_pts: %.0fx%.0f @%.0fx\n",
        running ? @"true" : @"false",
        _vmStatus ?: @"",
        self.isJITLive ? @"true" : @"false",
        self.jitStatusText ?: @"",
        uptime,
        _configuredCPUs,
        _configuredRamMB,
        [self availableMemoryMB],
        (double)jitUsedBytes / (1024.0 * 1024.0),
        (double)jitCapBytes / (1024.0 * 1024.0),
        jitFullFlushes,
        wfiIdlePct,
        w, h,
        frames,
        kbdReady,
        tabReady,
        usbDelivered,
        running ? hv_winvm_share_up() : 0,
        hv_share_url_handler_enabled(),
        (long)hingeStatus,
        hingeDeg,
        pt.width, pt.height, scale];
    [txt writeToFile:statusFile atomically:YES encoding:NSUTF8StringEncoding error:nil];
}

- (void)handleVMExitWithReason:(NSString *)reason {
    _vmRunning = NO;
    [self stopDiagTimer];
    [[UIApplication sharedApplication] setIdleTimerDisabled:NO];
    _vmStatus = [NSString stringWithFormat:@"Stopped (%@). Close and reopen Lintel before starting again.", reason];
    dispatch_async(_diagQueue, ^{ [self writeDiagnosticsSnapshot]; });
    [self notifyChanged];
}

- (void)sendTabletNormalizedX:(double)x y:(double)y buttons:(uint8_t)buttons wheel:(int8_t)wheel {
    if (!_vmRunning) return;
    hv_winvm_tablet(x, y, buttons, wheel);
}

- (void)sendKeyHid:(uint8_t)usage down:(BOOL)down {
    if (!_vmRunning) return;
    hv_winvm_key_hid(usage, down ? 1 : 0);
}

- (void)tapKeyHid:(uint8_t)usage {
    if (!_vmRunning) return;
    hv_winvm_key_hid(usage, 1);
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(35 * NSEC_PER_MSEC)), dispatch_get_main_queue(), ^{
        hv_winvm_key_hid(usage, 0);
    });
}

- (void)sendKeyComboWithModifiers:(NSArray<NSNumber *> *)modifiers key:(uint8_t)usage {
    if (!_vmRunning) return;
    for (NSNumber *m in modifiers) {
        hv_winvm_key_hid((uint8_t)m.unsignedCharValue, 1);
    }
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(18 * NSEC_PER_MSEC)), dispatch_get_main_queue(), ^{
        if (usage != 0) hv_winvm_key_hid(usage, 1);
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(38 * NSEC_PER_MSEC)), dispatch_get_main_queue(), ^{
            if (usage != 0) hv_winvm_key_hid(usage, 0);
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(15 * NSEC_PER_MSEC)), dispatch_get_main_queue(), ^{
                for (NSNumber *m in [modifiers reverseObjectEnumerator]) {
                    hv_winvm_key_hid((uint8_t)m.unsignedCharValue, 0);
                }
            });
        });
    });
}

- (void)sendWindowsKey {
    [self tapKeyHid:0xe3]; /* Left GUI / Windows key */
}

- (void)sendEscape {
    [self tapKeyHid:0x29]; /* Escape */
}

- (void)sendAltTab {
    [self sendKeyComboWithModifiers:@[@(0xe2)] key:0x2b];
}

- (void)sendCtrlAltDel {
    if (!_vmRunning) return;
    hv_winvm_send_ctrl_alt_del();
}

- (void)pressPowerButton {
    if (!_vmRunning) return;
    hv_winvm_power_button();
}

- (void)flushDisks {
    if (!_vmRunning) return;
    hv_winvm_flush_disks();
}

- (void)stopVM {
    if (!_vmRunning) return;
    hv_winvm_stop();
}

- (BOOL)useSafariForGuestLinks {
    return hv_share_url_handler_enabled() != 0;
}

- (void)setUseSafariForGuestLinks:(BOOL)useSafariForGuestLinks {
    hv_share_set_url_handler_enabled(useSafariForGuestLinks ? 1 : 0);
    [[NSUserDefaults standardUserDefaults] setBool:useSafariForGuestLinks forKey:@"lintel.safariOAuth"];
}

- (nullable NSString *)takeGuestOpenURL {
    char *raw = hv_share_take_open_url();
    if (!raw) return nil;
    NSString *s = [NSString stringWithUTF8String:raw];
    free(raw);
    return s;
}

- (BOOL)takeGuestOAuthDone {
    return hv_share_take_oauth_done() != 0;
}

@end
