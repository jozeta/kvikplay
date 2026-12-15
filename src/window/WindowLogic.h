#pragma once

// Small, pure decisions behind MainWindow's input and geometry handling, kept apart so
// they can be unit tested without a player, an OpenGL surface or a native window.

#include <QList>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <Qt>
#include <optional>

class QWidget;

namespace kvikplay {

// Sums scroll deltas until they reach a threshold, then reports one step (+1 or -1)
// and starts over. Trackpads and smooth-scrolling mice send many small events per
// gesture; a classic wheel sends 120 per notch. Momentum (the glide after the fingers
// lift) is ignored. With stepAtRest (macOS, where only real mouse wheels arrive without
// a scroll phase), a wheel event after a pause (reset()) steps at once, so a slow notch
// that reports less than 120 still does something. Not on Windows: precision touchpads
// arrive there without a scroll phase too.
class WheelAccumulator {
public:
    explicit WheelAccumulator(int threshold, bool stepAtRest) : m_threshold(threshold), m_stepAtRest(stepAtRest) {}

    // Returns +1, -1 or 0 (nothing to do yet).
    int add(int delta, Qt::ScrollPhase phase);
    void reset() { m_sum = 0; m_rested = true; }
    int pending() const { return m_sum; }

private:
    int m_threshold;
    bool m_stepAtRest;
    int m_sum{0};
    bool m_rested{true};
};

// Where a point on the frameless window resizes it from.
enum class ResizeZone { None, Left, Right, Top, Bottom, TopLeft, TopRight, BottomLeft, BottomRight };

// Corner zones (cornerMargin) win over edges (borderMargin). A point over an interactive
// control (a button or slider of the overlay) is never a resize zone, so the controls
// that sit in the corners stay clickable.
ResizeZone resizeZoneAt(const QPoint& pos, const QSize& size, int borderMargin, int cornerMargin,
                        bool overInteractiveChild);
Qt::Edges edgesForZone(ResizeZone zone);

// True if `widget`, or one of its parents below `top`, is a control the user clicks or
// drags (a button or a slider).
bool isInteractiveWidget(const QWidget* widget, const QWidget* top);

// What a change of mpv's video-params means for the window.
struct VideoSize {
    int displayWidth{0};
    int displayHeight{0};
    double aspect{0.0};
    bool operator==(const VideoSize&) const = default;
};
enum class VideoParamsAction { Ignore, UpdateAspect, ResizeWindow };
VideoParamsAction videoParamsAction(const std::optional<VideoSize>& previous, const VideoSize& next,
                                    bool fullscreen, bool pictureInPicture);

// After leaving fullscreen or PiP: true if the video now playing differs from the one the
// normal window was last fitted to (it changed while only the aspect could follow).
bool needsRefitAfterLeaving(const std::optional<VideoSize>& fitted, const std::optional<VideoSize>& current);

// Tells a right-click that focused the window apart from one on a window that already
// had focus: only the latter plays/pauses.
class ClickActivation {
public:
    void activated(qint64 nowMs, bool byMouse);
    // The click that brought the window forward is over.
    void mouseClickFinished() { m_byMouse = false; }
    bool justActivated(qint64 nowMs) const;

private:
    qint64 m_lastMs{0};
    bool m_byMouse{false};
};

// Player shortcuts are single keys (Shift allowed); with Cmd/Ctrl (or the macOS Control
// key) held they belong to the system, e.g. Cmd+C, Cmd+M. On Windows Ctrl+Alt is AltGr,
// which types [ and ] on many layouts, so it stays a player key there (on macOS it is
// Cmd+Option, a system chord).
bool isPlayerKeyModifierFree(Qt::KeyboardModifiers modifiers);

// Window geometry is remembered only for the normal window, not fullscreen or PiP.
bool shouldPersistGeometry(bool fullscreen, bool pictureInPicture);

// Centre for the first window: the saved one if it is on a connected screen (which can
// have negative coordinates, left of or above the main one), else the main screen's.
QPoint initialWindowCenter(const QPoint& savedPos, const QSize& savedSize, const QList<QRect>& screens,
                           const QRect& primaryScreen);

} // namespace kvikplay
