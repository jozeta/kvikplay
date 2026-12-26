#include "MacOSIntegration.h"
#include "formats/FormatRegistry.h"
#include <QWidget>
#include <QWindow>
#include <QDebug>
#include <QUrl>
#include <QDesktopServices>

#import <Cocoa/Cocoa.h>
#import <CoreServices/CoreServices.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <IOKit/pwr_mgt/IOPMLib.h>
#import <MediaPlayer/MediaPlayer.h>

// Receives mouse movement from an NSTrackingArea that is active even while another
// app is in front (Qt's own tracking only reports it for the active app).
// An NSResponder, so every mouse event AppKit sends to a tracking-area owner has a
// handler: a plain NSObject without mouseExited: crashed the app ("unrecognized
// selector") whenever the pointer left the window, e.g. when a dialog opened (1.1.0-1.2.0).
@interface KvikplayHoverTarget : NSResponder {
@public
    std::function<void()> onHover;
}
@end

@implementation KvikplayHoverTarget
- (void)mouseMoved:(NSEvent*)event {
    (void)event;
    if (![NSApp isActive] && onHover) onHover(); // Qt handles it when we are active
}
- (void)mouseEntered:(NSEvent*)event {
    [self mouseMoved:event];
}
- (void)mouseExited:(NSEvent*)event {
    (void)event; // nothing to do: the overlay hides on its own timer
}
@end

namespace kvikplay {

MacOSIntegration::MacOSIntegration() = default;

MacOSIntegration::~MacOSIntegration() {
    removeFullscreenExitObservers();
    if (m_activationObserver) {
        id token = (id)m_activationObserver;
        [[NSNotificationCenter defaultCenter] removeObserver:token];
        [token release];
        m_activationObserver = nullptr;
    }
    if (m_hoverArea) {
        NSTrackingArea* area = (NSTrackingArea*)m_hoverArea;
        if (m_hoverView) {
            [(NSView*)m_hoverView removeTrackingArea:area];
            [(NSView*)m_hoverView release];
            m_hoverView = nullptr;
        }
        [area release];
        m_hoverArea = nullptr;
    }
    if (m_hoverTarget) {
        [(KvikplayHoverTarget*)m_hoverTarget release];
        m_hoverTarget = nullptr;
    }
    if (m_sleepAssertionId != 0) {
        IOPMAssertionRelease(m_sleepAssertionId);
        m_sleepAssertionId = 0;
    }
    [MPNowPlayingInfoCenter defaultCenter].nowPlayingInfo = nil;
    MPRemoteCommandCenter* commandCenter = [MPRemoteCommandCenter sharedCommandCenter];
    [commandCenter.playCommand removeTarget:nil];
    commandCenter.playCommand.enabled = NO;
    [commandCenter.pauseCommand removeTarget:nil];
    commandCenter.pauseCommand.enabled = NO;
    [commandCenter.togglePlayPauseCommand removeTarget:nil];
    commandCenter.togglePlayPauseCommand.enabled = NO;
    [commandCenter.nextTrackCommand removeTarget:nil];
    commandCenter.nextTrackCommand.enabled = NO;
    [commandCenter.previousTrackCommand removeTarget:nil];
    commandCenter.previousTrackCommand.enabled = NO;
    [commandCenter.changePlaybackPositionCommand removeTarget:nil];
    commandCenter.changePlaybackPositionCommand.enabled = NO;
}

void MacOSIntegration::setupFramelessWindow(QWidget* widget) {
    if (!widget) return;

    // Ensure the native view and window are realized
    widget->winId();
    NSView* view = (__bridge NSView*)(void*)widget->winId();
    if (!view) return;

    NSWindow* window = [view window];
    if (!window) return;

    // Enable native Cocoa resizing on the borderless window
    window.styleMask |= NSWindowStyleMaskResizable;

    // Support rounded corners and transparent window surface
    [window setOpaque:NO];
    [window setBackgroundColor:[NSColor clearColor]];

    view.wantsLayer = YES;
    view.layer.cornerRadius = 14.0;
    view.layer.masksToBounds = YES;

    // Window drop shadow
    [window setHasShadow:YES];
    [window invalidateShadow];

    // Maintain dark / modern appearance
    window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
}

void MacOSIntegration::setWindowRounded(QWidget* widget, bool rounded) {
    if (!widget) return;

    NSView* view = (__bridge NSView*)(void*)widget->winId();
    if (!view) return;

    view.layer.cornerRadius = rounded ? 14.0 : 0.0;
    view.layer.masksToBounds = YES;

    NSWindow* window = [view window];
    if (window) {
        [window setHasShadow:rounded ? YES : NO];
        [window invalidateShadow];
    }
}

void MacOSIntegration::setWindowAspectRatio(QWidget* widget, double ratio, int displayWidth, int displayHeight) {
    if (!widget) return;

    NSView* view = (__bridge NSView*)(void*)widget->winId();
    if (!view) return;

    NSWindow* window = [view window];
    if (!window) return;

    NSSize size;
    if (displayWidth > 0 && displayHeight > 0) {
        size = NSMakeSize(displayWidth, displayHeight);
    } else if (ratio > 0.01) {
        size = NSMakeSize(ratio * 1000.0, 1000.0);
    } else {
        size = NSMakeSize(16.0, 9.0);
    }

    [window setAspectRatio:size];
}

bool MacOSIntegration::isDefaultPlayerForExtension(const QString& ext) {
    QString cleanExt = ext.startsWith('.') ? ext.mid(1) : ext;
    NSString* nsExt = cleanExt.toNSString();

    UTType* utType = [UTType typeWithFilenameExtension:nsExt];
    if (!utType) return false;

    CFStringRef uti = (__bridge CFStringRef)utType.identifier;
    CFStringRef handler = LSCopyDefaultRoleHandlerForContentType(uti, kLSRolesAll);
    if (!handler) return false;

    NSString* currentAppId = [[NSBundle mainBundle] bundleIdentifier];
    if (!currentAppId) {
        currentAppId = @"com.kvikplay.player";
    }

    bool isMatch = [(__bridge NSString*)handler caseInsensitiveCompare:currentAppId] == NSOrderedSame;
    CFRelease(handler);
    return isMatch;
}

bool MacOSIntegration::registerFileAssociations(const QStringList& extensions) {
    NSString* bundleId = [[NSBundle mainBundle] bundleIdentifier];
    if (!bundleId) {
        bundleId = @"com.kvikplay.player";
    }

    bool success = true;
    for (const auto& ext : extensions) {
        QString cleanExt = ext.startsWith('.') ? ext.mid(1) : ext;
        NSString* nsExt = cleanExt.toNSString();

        UTType* utType = [UTType typeWithFilenameExtension:nsExt];
        if (utType) {
            CFStringRef uti = (__bridge CFStringRef)utType.identifier;
            OSStatus status = LSSetDefaultRoleHandlerForContentType(uti, kLSRolesAll, (__bridge CFStringRef)bundleId);
            if (status != noErr) {
                success = false;
            }
        }
    }

    return success;
}

void MacOSIntegration::openSystemDefaultAppsSettings() {
    [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:@"x-apple.systempreferences:"]];
}

void MacOSIntegration::installActivationObserver(QWidget* widget, std::function<void(bool activatedByMouse)> callback) {
    if (!widget) return;
    widget->winId();
    NSView* view = (__bridge NSView*)(void*)widget->winId();
    if (!view) return;
    NSWindow* window = [view window];
    if (!window) return;

    // Replace any earlier observer; the token is removed again in the destructor, so a
    // late notification can never call into a destroyed MainWindow.
    if (m_activationObserver) {
        id old = (id)m_activationObserver;
        [[NSNotificationCenter defaultCenter] removeObserver:old];
        [old release];
    }
    id token = [[NSNotificationCenter defaultCenter] addObserverForName:NSWindowDidBecomeKeyNotification
                                                      object:window
                                                       queue:[NSOperationQueue mainQueue]
                                                  usingBlock:^(NSNotification* /*note*/) {
        bool byMouse = ([NSEvent pressedMouseButtons] != 0);
        if (callback) {
            callback(byMouse);
        }
    }];
    m_activationObserver = (void*)[token retain];
}

void MacOSIntegration::removeFullscreenExitObservers() {
    for (void** slot : {&m_fullscreenWillExitObserver, &m_fullscreenExitObserver,
                        &m_fullscreenDidEnterObserver}) {
        if (!*slot) continue;
        id token = (id)*slot;
        [[NSNotificationCenter defaultCenter] removeObserver:token];
        [token release];
        *slot = nullptr;
    }
}

void MacOSIntegration::installFullscreenExitObserver(QWidget* widget, std::function<void()> onExited) {
    if (!widget) return;
    NSView* view = (__bridge NSView*)(void*)widget->winId();
    NSWindow* window = view ? [view window] : nil;
    if (!window) return;

    // Replaced, and removed again in the destructor, like the activation observer: a late
    // notification can never call into a destroyed MainWindow (nor touch m_exitsInFlight).
    removeFullscreenExitObservers();
    m_exitsInFlight = 0;
    int* inFlight = &m_exitsInFlight;

    // AppKit posts "will exit" and "did exit" for every exit animation it runs. Exiting,
    // re-entering and exiting again can overlap two of them: report only the end of the
    // last one, so the first one's late "did exit" doesn't cut the second one short.
    NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
    id willToken = [center addObserverForName:NSWindowWillExitFullScreenNotification
                                       object:window
                                        queue:[NSOperationQueue mainQueue]
                                   usingBlock:^(NSNotification* /*note*/) {
        ++*inFlight;
    }];
    id didToken = [center addObserverForName:NSWindowDidExitFullScreenNotification
                                      object:window
                                       queue:[NSOperationQueue mainQueue]
                                  usingBlock:^(NSNotification* /*note*/) {
        if (*inFlight > 0) --*inFlight;
        if (*inFlight == 0 && onExited) {
            onExited();
        }
    }];
    // A failed exit posts "will" but no "did". Once an enter has completed, no exit can
    // still be running: start counting afresh, so later exits are reported again.
    id enterToken = [center addObserverForName:NSWindowDidEnterFullScreenNotification
                                        object:window
                                         queue:[NSOperationQueue mainQueue]
                                    usingBlock:^(NSNotification* /*note*/) {
        *inFlight = 0;
    }];
    m_fullscreenDidEnterObserver = (void*)[enterToken retain];
    m_fullscreenWillExitObserver = (void*)[willToken retain];
    m_fullscreenExitObserver = (void*)[didToken retain];
}

void MacOSIntegration::setAlwaysOnTop(QWidget* widget, bool top) {
    if (!widget) return;
    NSView* view = (__bridge NSView*)(void*)widget->winId();
    NSWindow* window = view ? [view window] : nil;
    if (!window) return;
    // Changes the level of the existing window; nothing is recreated.
    window.level = top ? NSFloatingWindowLevel : NSNormalWindowLevel;
}

void MacOSIntegration::installHoverObserver(QWidget* widget, std::function<void()> onHover) {
    if (!widget || m_hoverArea) return;
    NSView* view = (__bridge NSView*)(void*)widget->winId();
    if (!view) return;

    KvikplayHoverTarget* target = [[KvikplayHoverTarget alloc] init];
    target->onHover = std::move(onHover);
    NSTrackingArea* area = [[NSTrackingArea alloc]
        initWithRect:NSZeroRect
             options:(NSTrackingMouseMoved | NSTrackingMouseEnteredAndExited |
                      NSTrackingActiveAlways | NSTrackingInVisibleRect)
               owner:target
            userInfo:nil];
    [view addTrackingArea:area];
    m_hoverTarget = (void*)target;
    m_hoverArea = (void*)area;
    m_hoverView = (void*)[view retain]; // released with the tracking area
}

void MacOSIntegration::setDisplaySleepInhibited(bool inhibit) {
    if (inhibit) {
        if (m_sleepAssertionId == 0) {
            CFStringRef reason = CFSTR("Kvikplay Media Playback");
            IOPMAssertionID assertion = 0;
            IOReturn ret = IOPMAssertionCreateWithName(
                kIOPMAssertionTypePreventUserIdleDisplaySleep,
                kIOPMAssertionLevelOn,
                reason,
                &assertion
            );
            if (ret == kIOReturnSuccess) {
                m_sleepAssertionId = assertion;
            }
        }
    } else {
        if (m_sleepAssertionId != 0) {
            IOPMAssertionRelease(m_sleepAssertionId);
            m_sleepAssertionId = 0;
        }
    }
}

void MacOSIntegration::setNowPlayingInfo(const NowPlayingInfo& info) {
    MPNowPlayingInfoCenter* center = [MPNowPlayingInfoCenter defaultCenter];
    if (info.title.isEmpty() && info.duration <= 0.0) {
        center.nowPlayingInfo = nil;
        return;
    }

    NSMutableDictionary* dict = [NSMutableDictionary dictionary];
    dict[MPMediaItemPropertyTitle] = info.title.toNSString();
    if (!info.artist.isEmpty()) {
        dict[MPMediaItemPropertyArtist] = info.artist.toNSString();
    }
    if (info.duration > 0.0) {
        dict[MPMediaItemPropertyPlaybackDuration] = @(info.duration);
    }
    dict[MPNowPlayingInfoPropertyElapsedPlaybackTime] = @(std::max(0.0, info.position));
    dict[MPNowPlayingInfoPropertyPlaybackRate] = @(info.playbackRate);

    center.nowPlayingInfo = dict;
}

void MacOSIntegration::clearNowPlayingInfo() {
    [MPNowPlayingInfoCenter defaultCenter].nowPlayingInfo = nil;
}

void MacOSIntegration::setupMediaKeyCommands(const MediaKeyCallbacks& callbacks) {
    m_mediaCallbacks = callbacks;
    MPRemoteCommandCenter* commandCenter = [MPRemoteCommandCenter sharedCommandCenter];

    auto onPlay = callbacks.onPlay;
    [commandCenter.playCommand removeTarget:nil];
    [commandCenter.playCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent* /*event*/) {
        if (onPlay) onPlay();
        return MPRemoteCommandHandlerStatusSuccess;
    }];
    commandCenter.playCommand.enabled = YES;

    auto onPause = callbacks.onPause;
    [commandCenter.pauseCommand removeTarget:nil];
    [commandCenter.pauseCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent* /*event*/) {
        if (onPause) onPause();
        return MPRemoteCommandHandlerStatusSuccess;
    }];
    commandCenter.pauseCommand.enabled = YES;

    auto onTogglePlayPause = callbacks.onTogglePlayPause;
    [commandCenter.togglePlayPauseCommand removeTarget:nil];
    [commandCenter.togglePlayPauseCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent* /*event*/) {
        if (onTogglePlayPause) onTogglePlayPause();
        return MPRemoteCommandHandlerStatusSuccess;
    }];
    commandCenter.togglePlayPauseCommand.enabled = YES;

    auto onNextTrack = callbacks.onNextTrack;
    [commandCenter.nextTrackCommand removeTarget:nil];
    [commandCenter.nextTrackCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent* /*event*/) {
        if (onNextTrack) onNextTrack();
        return MPRemoteCommandHandlerStatusSuccess;
    }];
    commandCenter.nextTrackCommand.enabled = YES;

    auto onPreviousTrack = callbacks.onPreviousTrack;
    [commandCenter.previousTrackCommand removeTarget:nil];
    [commandCenter.previousTrackCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent* /*event*/) {
        if (onPreviousTrack) onPreviousTrack();
        return MPRemoteCommandHandlerStatusSuccess;
    }];
    commandCenter.previousTrackCommand.enabled = YES;

    auto onSeek = callbacks.onSeek;
    [commandCenter.changePlaybackPositionCommand removeTarget:nil];
    [commandCenter.changePlaybackPositionCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent* event) {
        if (onSeek && [event isKindOfClass:[MPChangePlaybackPositionCommandEvent class]]) {
            MPChangePlaybackPositionCommandEvent* posEvent = (MPChangePlaybackPositionCommandEvent*)event;
            onSeek(posEvent.positionTime);
            return MPRemoteCommandHandlerStatusSuccess;
        }
        return MPRemoteCommandHandlerStatusCommandFailed;
    }];
    commandCenter.changePlaybackPositionCommand.enabled = YES;
}

} // namespace kvikplay
