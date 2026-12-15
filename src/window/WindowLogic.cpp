#include "WindowLogic.h"
#include <QAbstractButton>
#include <QAbstractSlider>
#include <QWidget>
#include <cmath>

namespace kvikplay {

int WheelAccumulator::add(int delta, Qt::ScrollPhase phase) {
    if (phase == Qt::ScrollMomentum) {
        return 0;
    }
    if (m_stepAtRest && phase == Qt::NoScrollPhase && m_rested && delta != 0) {
        m_rested = false;
        m_sum = 0;
        return delta > 0 ? 1 : -1;
    }
    m_rested = false;
    m_sum += delta;
    if (std::abs(m_sum) < m_threshold) {
        return 0;
    }
    const int step = m_sum > 0 ? 1 : -1;
    m_sum = 0;
    return step;
}

ResizeZone resizeZoneAt(const QPoint& pos, const QSize& size, int borderMargin, int cornerMargin,
                        bool overInteractiveChild) {
    if (overInteractiveChild) {
        return ResizeZone::None;
    }
    const int x = pos.x();
    const int y = pos.y();
    const int w = size.width();
    const int h = size.height();
    const int c = cornerMargin;
    const int m = borderMargin;

    if (x <= c && y <= c) return ResizeZone::TopLeft;
    if (x >= w - c && y <= c) return ResizeZone::TopRight;
    if (x <= c && y >= h - c) return ResizeZone::BottomLeft;
    if (x >= w - c && y >= h - c) return ResizeZone::BottomRight;
    if (x <= m) return ResizeZone::Left;
    if (x >= w - m) return ResizeZone::Right;
    if (y <= m) return ResizeZone::Top;
    if (y >= h - m) return ResizeZone::Bottom;
    return ResizeZone::None;
}

Qt::Edges edgesForZone(ResizeZone zone) {
    switch (zone) {
    case ResizeZone::Left: return Qt::LeftEdge;
    case ResizeZone::Right: return Qt::RightEdge;
    case ResizeZone::Top: return Qt::TopEdge;
    case ResizeZone::Bottom: return Qt::BottomEdge;
    case ResizeZone::TopLeft: return Qt::TopEdge | Qt::LeftEdge;
    case ResizeZone::TopRight: return Qt::TopEdge | Qt::RightEdge;
    case ResizeZone::BottomLeft: return Qt::BottomEdge | Qt::LeftEdge;
    case ResizeZone::BottomRight: return Qt::BottomEdge | Qt::RightEdge;
    case ResizeZone::None: break;
    }
    return Qt::Edges();
}

bool isInteractiveWidget(const QWidget* widget, const QWidget* top) {
    for (const QWidget* w = widget; w && w != top; w = w->parentWidget()) {
        if (qobject_cast<const QAbstractButton*>(w) || qobject_cast<const QAbstractSlider*>(w)) {
            return true;
        }
    }
    return false;
}

VideoParamsAction videoParamsAction(const std::optional<VideoSize>& previous, const VideoSize& next,
                                    bool fullscreen, bool pictureInPicture) {
    // No size: mpv dropped video-params while unloading, or the file has no video.
    if (next.displayWidth <= 0 || next.displayHeight <= 0) {
        return VideoParamsAction::Ignore;
    }
    if (previous && *previous == next) {
        return VideoParamsAction::Ignore;
    }
    if (fullscreen || pictureInPicture) {
        return VideoParamsAction::UpdateAspect;
    }
    return VideoParamsAction::ResizeWindow;
}

bool needsRefitAfterLeaving(const std::optional<VideoSize>& fitted, const std::optional<VideoSize>& current) {
    if (!current || current->displayWidth <= 0 || current->displayHeight <= 0) return false;
    return !fitted || *fitted != *current;
}

namespace {
// The activation itself and the click that caused it arrive within this window.
constexpr qint64 kActivationMs = 350;
// A mouse activation whose button release never arrives (Windows eats the activating
// click) stops counting after this; a quick right-click lasts at most the 0.5 s hold.
constexpr qint64 kMouseActivationMs = 1000;
} // namespace

void ClickActivation::activated(qint64 nowMs, bool byMouse) {
    m_lastMs = nowMs;
    if (byMouse) {
        m_byMouse = true;
    }
}

bool ClickActivation::justActivated(qint64 nowMs) const {
    const qint64 since = nowMs - m_lastMs;
    return since < kActivationMs || (m_byMouse && since < kMouseActivationMs);
}

bool isPlayerKeyModifierFree(Qt::KeyboardModifiers modifiers) {
    const bool command = modifiers & (Qt::ControlModifier | Qt::MetaModifier);
#ifdef Q_OS_WIN
    const bool altGr = (modifiers & Qt::ControlModifier) && (modifiers & Qt::AltModifier);
#else
    const bool altGr = false;
#endif
    return !command || altGr;
}

bool shouldPersistGeometry(bool fullscreen, bool pictureInPicture) {
    return !fullscreen && !pictureInPicture;
}

QPoint initialWindowCenter(const QPoint& savedPos, const QSize& savedSize, const QList<QRect>& screens,
                           const QRect& primaryScreen) {
    // (-1, -1) is the "never saved" default.
    if (savedPos != QPoint(-1, -1)) {
        const QPoint center(savedPos.x() + savedSize.width() / 2, savedPos.y() + savedSize.height() / 2);
        for (const QRect& screen : screens) {
            if (screen.contains(center)) {
                return center;
            }
        }
    }
    return primaryScreen.center();
}

} // namespace kvikplay
