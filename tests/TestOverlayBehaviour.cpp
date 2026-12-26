#include "TestCheck.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QSignalSpy>
#include <QSlider>
#include <QTest>
#include <QThread>
#include <iostream>
#include "ui/OsdNotification.h"
#include "ui/PlaybackOverlay.h"
#include "ui/TimelinePreviewCard.h"
#include "ui/VolumeControl.h"

using namespace kvikplay;

// Overlay behaviour, offscreen: OSD while the controls are hidden, the timeline with an
// unknown length, interaction state during a drag, and stale thumbnails.
static void pump(int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(10);
    }
}

int main(int argc, char* argv[]) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);

    QWidget window;
    window.resize(1280, 720);
    auto* overlay = new PlaybackOverlay(&window);
    overlay->setGeometry(window.rect());
    window.show();
    pump(50);

    std::cout << "[TestOverlayBehaviour] OSD shows while the controls are hidden..." << std::endl;
    CHECK(!overlay->isVisible());
    overlay->showOsd(QStringLiteral("Resumed at 01:23"));
    pump(50);
    auto* osd = window.findChild<OsdNotification*>();
    CHECK(osd != nullptr);
    CHECK(osd->isVisible());
    CHECK(osd->accessibleDescription() == QStringLiteral("Resumed at 01:23"));
    // Shown, then the controls fade out: the message stays up.
    overlay->showOverlay();
    pump(250);
    overlay->showVolumeLevel(140, false);   // above 100 % is shown as it is, not capped
    CHECK(osd->accessibleDescription() == QStringLiteral("Volume 140%"));
    overlay->showVolumeLevel(40, false);
    overlay->hideOverlay();
    pump(300);
    CHECK(!overlay->isVisible());
    CHECK(osd->isVisible());
    // Above the controls when they come back and are raised.
    overlay->showOverlay();
    overlay->raise();
    pump(50);
    CHECK(window.children().indexOf(osd) > window.children().indexOf(overlay));

    auto* timeline = overlay->findChild<TimelineSlider*>();
    CHECK(timeline != nullptr);
    QSignalSpy seeks(overlay, &PlaybackOverlay::seekRequested);

    std::cout << "[TestOverlayBehaviour] Unknown length: a timeline click does not seek to 0..." << std::endl;
    overlay->setDuration(0.0);
    QTest::mousePress(timeline, Qt::LeftButton, {}, QPoint(timeline->width() / 2, 10));
    QTest::mouseMove(timeline, QPoint(timeline->width() / 3, 10));
    QTest::mouseRelease(timeline, Qt::LeftButton, {}, QPoint(timeline->width() / 3, 10));
    CHECK(seeks.isEmpty());
    CHECK(!overlay->isInteracting());

    std::cout << "[TestOverlayBehaviour] Dragging the timeline counts as interacting..." << std::endl;
    overlay->setDuration(600.0);
    QTest::mousePress(timeline, Qt::LeftButton, {}, QPoint(timeline->width() / 2, 10));
    CHECK(!seeks.isEmpty());
    CHECK(qAbs(seeks.last().at(0).toDouble() - 300.0) < 2.0);
    CHECK(overlay->isInteracting());
    QTest::mouseRelease(timeline, Qt::LeftButton, {}, QPoint(timeline->width() / 2, 10));
    CHECK(!overlay->isInteracting());

    std::cout << "[TestOverlayBehaviour] Volume slider held counts as interacting..." << std::endl;
    QSlider* volume = nullptr;
    for (QSlider* s : overlay->findChildren<QSlider*>())
        if (s->accessibleName() == QStringLiteral("Volume")) volume = s;
    CHECK(volume != nullptr);
    volume->setSliderDown(true);
    CHECK(overlay->isInteracting());
    volume->setSliderDown(false);
    CHECK(!overlay->isInteracting());

    std::cout << "[TestOverlayBehaviour] Volume goes to 150 %, above 100 % shown as boosted..." << std::endl;
    {
        auto* vc = overlay->findChild<VolumeControl*>();
        CHECK(vc != nullptr);
        CHECK(volume->maximum() == 150);
        vc->setVolume(140);
        CHECK(volume->value() == 140 && vc->volume() == 140 && vc->isBoosted());
        vc->setVolume(90);
        CHECK(!vc->isBoosted());
        vc->setVolume(400);
        CHECK(vc->volume() == 150);
        vc->setVolume(100);
        CHECK(!vc->isBoosted());
    }

    std::cout << "[TestOverlayBehaviour] A thumbnail for an older hover is dropped..." << std::endl;
    auto* card = overlay->findChild<TimelinePreviewCard*>();
    CHECK(card != nullptr);
    QTest::mouseMove(timeline, QPoint(timeline->width() / 4, 10)); // hover at 150 s
    pump(20);
    CHECK(card->isVisible());
    QImage thumb(160, 90, QImage::Format_RGB32);
    thumb.fill(Qt::red);
    overlay->setThumbnail(450.0, thumb); // answer to an earlier request
    CHECK(!card->hasThumbnail());
    overlay->setThumbnail(150.0, thumb);
    CHECK(card->hasThumbnail());

    std::cout << "[TestOverlayBehaviour] All tests passed!" << std::endl;
    return 0;
}
