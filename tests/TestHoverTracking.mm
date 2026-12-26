#include "TestCheck.h"
#include <QApplication>
#include <QThread>
#include <QWidget>
#include <iostream>
#include "platform/macos/MacOSIntegration.h"
#import <Cocoa/Cocoa.h>

// Regression test for the 1.1.0/1.2.0 crash: the hover tracking area's owner must answer
// every event its options ask AppKit to send. A missing mouseExited: raised
// "unrecognized selector" when the pointer left the window (e.g. when the update dialog
// opened) and aborted the app.
int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QWidget w;
    w.resize(320, 180);
    w.show();
    QApplication::processEvents();

    kvikplay::MacOSIntegration platform;
    platform.installHoverObserver(&w, [] {});

    NSView* view = (__bridge NSView*)(void*)w.winId();
    int checked = 0;
    for (NSTrackingArea* area in view.trackingAreas) {
        id owner = area.owner;
        if (![NSStringFromClass([owner class]) isEqualToString:@"KvikplayHoverTarget"]) continue;
        const NSTrackingAreaOptions o = area.options;
        if (o & NSTrackingMouseMoved) CHECK([owner respondsToSelector:@selector(mouseMoved:)]);
        if (o & NSTrackingMouseEnteredAndExited) {
            CHECK([owner respondsToSelector:@selector(mouseEntered:)]);
            CHECK([owner respondsToSelector:@selector(mouseExited:)]);
        }
        if (o & NSTrackingCursorUpdate) CHECK([owner respondsToSelector:@selector(cursorUpdate:)]);
        ++checked;
    }
    CHECK(checked == 1);

    // And actually deliver the exit event the way AppKit does: must not throw.
    NSEvent* exitEvent = [NSEvent enterExitEventWithType:NSEventTypeMouseExited location:NSZeroPoint
                                           modifierFlags:0 timestamp:0 windowNumber:view.window.windowNumber
                                                 context:nil eventNumber:0 trackingNumber:0 userData:nil];
    for (NSTrackingArea* area in view.trackingAreas) {
        id owner = area.owner;
        if ([NSStringFromClass([owner class]) isEqualToString:@"KvikplayHoverTarget"]) {
            @try {
                [owner mouseExited:exitEvent];
            } @catch (NSException* e) {
                std::cerr << "mouseExited: threw " << e.name.UTF8String << std::endl;
                CHECK(false);
            }
        }
    }
    // Leaving native fullscreen animates on macOS; the window is told when it has ended,
    // so PiP or a reshape can be applied after the animation instead of being undone by it.
    std::cout << "[TestHoverTracking] Fullscreen-exit notification reaches the window..." << std::endl;
    {
        int exited = 0;
        auto* fsPlatform = new kvikplay::MacOSIntegration;
        CHECK(fsPlatform->fullscreenExitIsAnimated());
        fsPlatform->installFullscreenExitObserver(&w, [&exited] { ++exited; });
        [[NSNotificationCenter defaultCenter] postNotificationName:NSWindowDidExitFullScreenNotification
                                                            object:view.window];
        QApplication::processEvents();
        CHECK(exited == 1);
        // Another window's notification is not ours.
        QWidget other;
        other.show();
        NSWindow* otherWindow = ((__bridge NSView*)(void*)other.winId()).window;
        [[NSNotificationCenter defaultCenter] postNotificationName:NSWindowDidExitFullScreenNotification
                                                            object:otherWindow];
        QApplication::processEvents();
        CHECK(exited == 1);
        // Exit, re-enter and exit again within one animation: the first exit's late
        // "did exit" must not count while the second exit is still animating.
        auto post = [&](NSNotificationName name) {
            [[NSNotificationCenter defaultCenter] postNotificationName:name object:view.window];
            QApplication::processEvents();
        };
        post(NSWindowWillExitFullScreenNotification);
        post(NSWindowWillExitFullScreenNotification);
        post(NSWindowDidExitFullScreenNotification);
        CHECK(exited == 1);
        post(NSWindowDidExitFullScreenNotification);
        CHECK(exited == 2);
        // A re-enter in between doesn't end the wait for the second exit either.
        post(NSWindowWillExitFullScreenNotification);
        post(NSWindowDidEnterFullScreenNotification);
        post(NSWindowWillExitFullScreenNotification);
        post(NSWindowDidExitFullScreenNotification);
        CHECK(exited == 2);
        post(NSWindowDidExitFullScreenNotification);
        CHECK(exited == 3);
        // An exit that never reported its end (a failed exit) must not block later ones:
        // one unfinished for longer than 3 s is no longer waited for, measured from its own
        // start, so exits started in between don't keep it alive.
        post(NSWindowWillExitFullScreenNotification);
        QThread::msleep(2000);
        post(NSWindowWillExitFullScreenNotification); // 2 s in: still a possible overlap
        post(NSWindowDidExitFullScreenNotification);
        CHECK(exited == 3);
        QThread::msleep(1200);
        post(NSWindowWillExitFullScreenNotification); // the failed one is 3.2 s old now
        post(NSWindowDidExitFullScreenNotification);
        CHECK(exited == 4);
        // After the integration is gone, a late notification must not call back.
        delete fsPlatform;
        [[NSNotificationCenter defaultCenter] postNotificationName:NSWindowDidExitFullScreenNotification
                                                            object:view.window];
        QApplication::processEvents();
        CHECK(exited == 4);
    }

    std::cout << "[TestHoverTracking] All tests passed!" << std::endl;
    return 0;
}
