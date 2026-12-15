#include "TestCheck.h"
#include <QApplication>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <iostream>
#include "window/WindowLogic.h"

using namespace kvikplay;

static void testWheel() {
    std::cout << "[TestWindowLogic] Wheel: one step per notch, none for trackpad trickles..." << std::endl;
    WheelAccumulator v(120, false);
    CHECK(v.add(120, Qt::NoScrollPhase) == 1);   // classic wheel notch
    CHECK(v.add(-120, Qt::NoScrollPhase) == -1);
    // A trackpad swipe: many small deltas add up to one step, not one per event.
    int steps = 0;
    for (int i = 0; i < 20; ++i) steps += std::abs(v.add(6, Qt::ScrollUpdate));
    CHECK(steps == 1);
    v.reset();
    CHECK(v.pending() == 0);
    // Momentum after the fingers lift does nothing and is not counted.
    for (int i = 0; i < 50; ++i) CHECK(v.add(30, Qt::ScrollMomentum) == 0);
    CHECK(v.pending() == 0);

    WheelAccumulator h(40, false);
    CHECK(h.add(20, Qt::ScrollUpdate) == 0);
    CHECK(h.add(20, Qt::ScrollUpdate) == 1);
    CHECK(h.pending() == 0);
    CHECK(h.add(-60, Qt::ScrollMomentum) == 0);

    // A slow notch of a mouse that reports less than 120 per notch (macOS acceleration,
    // high-resolution wheels) still steps: a wheel event after a pause steps at once.
    WheelAccumulator slow(120, true);
    CHECK(slow.add(15, Qt::NoScrollPhase) == 1);
    slow.reset(); // the pause between notches
    CHECK(slow.add(-20, Qt::NoScrollPhase) == -1);
    // ...but a fast run of small wheel events steps once per 120, not once per event.
    slow.reset();
    steps = 0;
    for (int i = 0; i < 16; ++i) steps += std::abs(slow.add(15, Qt::NoScrollPhase));
    CHECK(steps == 2); // the first event, then 8 x 15 = 120 more (15 events in all)
    // Without that option (Windows: touchpads also arrive with no scroll phase), a small
    // event after a pause only accumulates.
    WheelAccumulator win(120, false);
    CHECK(win.add(6, Qt::NoScrollPhase) == 0);
    CHECK(win.add(120, Qt::NoScrollPhase) == 1);
    // A trackpad touch after a pause does not step on its own.
    WheelAccumulator pad(120, true);
    CHECK(pad.add(15, Qt::ScrollBegin) == 0);
    CHECK(pad.add(15, Qt::ScrollUpdate) == 0);
}

static void testResizeZones() {
    std::cout << "[TestWindowLogic] Resize zones, and never over a control..." << std::endl;
    const QSize s(800, 450);
    CHECK(resizeZoneAt({5, 5}, s, 16, 32, false) == ResizeZone::TopLeft);
    CHECK(resizeZoneAt({790, 10}, s, 16, 32, false) == ResizeZone::TopRight);
    CHECK(resizeZoneAt({10, 440}, s, 16, 32, false) == ResizeZone::BottomLeft);
    CHECK(resizeZoneAt({780, 430}, s, 16, 32, false) == ResizeZone::BottomRight);
    CHECK(resizeZoneAt({5, 200}, s, 16, 32, false) == ResizeZone::Left);
    CHECK(resizeZoneAt({795, 200}, s, 16, 32, false) == ResizeZone::Right);
    CHECK(resizeZoneAt({400, 3}, s, 16, 32, false) == ResizeZone::Top);
    CHECK(resizeZoneAt({400, 445}, s, 16, 32, false) == ResizeZone::Bottom);
    CHECK(resizeZoneAt({400, 200}, s, 16, 32, false) == ResizeZone::None);
    // Close button top-right, play bottom-left, fullscreen bottom-right.
    CHECK(resizeZoneAt({790, 10}, s, 16, 32, true) == ResizeZone::None);
    CHECK(resizeZoneAt({10, 440}, s, 16, 32, true) == ResizeZone::None);
    CHECK(resizeZoneAt({780, 430}, s, 16, 32, true) == ResizeZone::None);

    CHECK(edgesForZone(ResizeZone::TopLeft) == (Qt::TopEdge | Qt::LeftEdge));
    CHECK(edgesForZone(ResizeZone::BottomRight) == (Qt::BottomEdge | Qt::RightEdge));
    CHECK(edgesForZone(ResizeZone::Right) == Qt::Edges(Qt::RightEdge));
    CHECK(edgesForZone(ResizeZone::None) == Qt::Edges());
}

static void testInteractiveWidgets() {
    std::cout << "[TestWindowLogic] Buttons and sliders count as controls..." << std::endl;
    QWidget window;
    window.resize(400, 300);
    auto* overlay = new QWidget(&window);
    overlay->setGeometry(window.rect());
    auto* button = new QPushButton(overlay);
    button->setGeometry(360, 0, 40, 40);
    auto* sliderBox = new QWidget(overlay);
    sliderBox->setGeometry(0, 250, 200, 50);
    auto* slider = new QSlider(Qt::Horizontal, sliderBox);
    slider->setGeometry(0, 0, 200, 50);
    auto* label = new QLabel(QStringLiteral("title"), overlay);
    label->setGeometry(0, 0, 100, 20);
    window.show();

    CHECK(isInteractiveWidget(window.childAt(QPoint(380, 20)), &window));
    CHECK(isInteractiveWidget(window.childAt(QPoint(10, 260)), &window));
    CHECK(!isInteractiveWidget(window.childAt(QPoint(10, 10)), &window));   // a label
    CHECK(!isInteractiveWidget(window.childAt(QPoint(200, 150)), &window)); // bare overlay
    CHECK(!isInteractiveWidget(nullptr, &window));
    // A hidden control (overlay faded out) is not there: resizing works again.
    button->hide();
    CHECK(!isInteractiveWidget(window.childAt(QPoint(380, 20)), &window));
}

static void testVideoParams() {
    std::cout << "[TestWindowLogic] Video params: resize only for a real new size..." << std::endl;
    const VideoSize hd{1920, 1080, 16.0 / 9.0};
    const VideoSize sd{640, 480, 4.0 / 3.0};
    const VideoSize none{0, 0, 16.0 / 9.0}; // video-params gone while unloading
    CHECK(videoParamsAction(std::nullopt, hd, false, false) == VideoParamsAction::ResizeWindow);
    CHECK(videoParamsAction(hd, sd, false, false) == VideoParamsAction::ResizeWindow);
    CHECK(videoParamsAction(hd, none, false, false) == VideoParamsAction::Ignore);
    CHECK(videoParamsAction(std::nullopt, none, false, false) == VideoParamsAction::Ignore);
    CHECK(videoParamsAction(hd, hd, false, false) == VideoParamsAction::Ignore);
    CHECK(videoParamsAction(hd, sd, false, true) == VideoParamsAction::UpdateAspect);  // PiP
    CHECK(videoParamsAction(hd, sd, true, false) == VideoParamsAction::UpdateAspect);  // fullscreen

    // A new video while in fullscreen/PiP only changes the aspect; leaving must refit the
    // normal window to it, or the window keeps the old shape under the new aspect lock.
    CHECK(needsRefitAfterLeaving(hd, sd));
    CHECK(needsRefitAfterLeaving(std::nullopt, sd));
    CHECK(!needsRefitAfterLeaving(sd, sd));
    CHECK(!needsRefitAfterLeaving(hd, std::nullopt));
    CHECK(!needsRefitAfterLeaving(hd, none));
}

static void testClickActivation() {
    std::cout << "[TestWindowLogic] Right-click after a focusing left-click plays/pauses..." << std::endl;
    ClickActivation a;
    CHECK(!a.justActivated(100000));
    a.activated(100000, true);              // left click focuses the window
    CHECK(a.justActivated(100100));         // that same moment: not a play/pause
    a.mouseClickFinished();                 // left button released
    CHECK(!a.justActivated(100400));        // a quick right-click now toggles

    // Activation by a right-click: its own release (up to the 0.5 s hold) must not toggle.
    ClickActivation b;
    b.activated(200000, true);
    CHECK(b.justActivated(200450));
    // Windows eats the activating click, so no release clears the flag: it expires.
    CHECK(!b.justActivated(202000));

    ClickActivation c;
    c.activated(300000, false);             // Cmd+Tab / Alt+Tab
    CHECK(c.justActivated(300200));
    CHECK(!c.justActivated(300400));
}

static void testModifiers() {
    std::cout << "[TestWindowLogic] Cmd/Ctrl combos are not player keys..." << std::endl;
    CHECK(isPlayerKeyModifierFree(Qt::NoModifier));
    CHECK(isPlayerKeyModifierFree(Qt::ShiftModifier));
    CHECK(isPlayerKeyModifierFree(Qt::KeypadModifier));
    CHECK(!isPlayerKeyModifierFree(Qt::ControlModifier)); // Cmd on macOS
    CHECK(!isPlayerKeyModifierFree(Qt::MetaModifier));    // Control on macOS
    CHECK(!isPlayerKeyModifierFree(Qt::ControlModifier | Qt::ShiftModifier));
    CHECK(isPlayerKeyModifierFree(Qt::AltModifier));
#ifdef Q_OS_WIN
    // AltGr on Windows arrives as Ctrl+Alt: [ and ] on Nordic/German layouts are typed so.
    CHECK(isPlayerKeyModifierFree(Qt::ControlModifier | Qt::AltModifier));
#else
    // On macOS Ctrl+Alt is Cmd+Option: a system chord, not a player key.
    CHECK(!isPlayerKeyModifierFree(Qt::ControlModifier | Qt::AltModifier));
#endif
}

static void testPersistence() {
    std::cout << "[TestWindowLogic] PiP and fullscreen geometry is not remembered..." << std::endl;
    CHECK(shouldPersistGeometry(false, false));
    CHECK(!shouldPersistGeometry(true, false));
    CHECK(!shouldPersistGeometry(false, true));
}

static void testInitialCenter() {
    std::cout << "[TestWindowLogic] Saved position on a monitor left of the main one..." << std::endl;
    const QRect primary(0, 0, 1920, 1080);
    const QRect left(-2560, 0, 2560, 1440);
    const QList<QRect> screens{primary, left};
    // Never saved: main screen centre.
    CHECK(initialWindowCenter({-1, -1}, {960, 540}, screens, primary) == primary.center());
    // On the left monitor (negative x): kept.
    CHECK(initialWindowCenter({-2000, 100}, {960, 540}, screens, QRect(primary)) == QPoint(-1520, 370));
    // Above the main one (negative y).
    const QRect above(0, -1080, 1920, 1080);
    CHECK(initialWindowCenter({200, -900}, {960, 540}, {primary, above}, primary) == QPoint(680, -630));
    // A monitor that is gone: back to the main screen.
    CHECK(initialWindowCenter({-2000, 100}, {960, 540}, {primary}, primary) == primary.center());
    // Plain case on the main screen.
    CHECK(initialWindowCenter({100, 100}, {960, 540}, screens, primary) == QPoint(580, 370));
}

int main(int argc, char* argv[]) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    testWheel();
    testResizeZones();
    testInteractiveWidgets();
    testVideoParams();
    testClickActivation();
    testModifiers();
    testPersistence();
    testInitialCenter();
    std::cout << "[TestWindowLogic] All tests passed!" << std::endl;
    return 0;
}
