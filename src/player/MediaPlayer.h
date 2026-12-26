#pragma once

#include <QObject>
#include <memory>
#include <vector>
#include "MpvController.h"
#include "PlaybackState.h"
#include "MediaInfo.h"

namespace kvikplay {

class MediaPlayer : public QObject {
    Q_OBJECT

public:
    explicit MediaPlayer(QObject* parent = nullptr);
    ~MediaPlayer() override = default;

    // Window: video goes to the window through the render API (the app). Headless: no
    // video output at all (tests, tools).
    enum class VideoOutput { Window, Headless };
    bool initialize(VideoOutput output = VideoOutput::Window);

    MpvController* controller() { return m_controller.get(); }
    const MpvController* controller() const { return m_controller.get(); }

    void openMedia(const QString& filePath);
    void play();
    void pause();
    void togglePlayPause();
    void stop();

    void seekRelative(double seconds);
    void seekAbsolute(double seconds, bool exact = true);
    void stepFrame() { if (m_controller) m_controller->stepFrame(); }
    void stepFrameBack() { if (m_controller) m_controller->stepFrameBack(); }

    void setVolume(int volumePercent);
    void adjustVolume(int deltaPercent);
    void toggleMute();

    void setSpeed(double speed);
    double speed() const { return m_controller ? m_controller->speed() : 1.0; }

    // Subtitle delay
    double subtitleDelay() const { return m_controller ? m_controller->subtitleDelay() : 0.0; }
    void setSubtitleDelay(double seconds);
    void adjustSubtitleDelay(double deltaSeconds);

    // Audio delay
    double audioDelay() const { return m_controller ? m_controller->audioDelay() : 0.0; }
    void setAudioDelay(double seconds) { m_controller->setAudioDelay(seconds); }
    void adjustAudioDelay(double deltaSeconds) { m_controller->adjustAudioDelay(deltaSeconds); }

    // Loop the current file
    void setLoopFile(bool loop) { m_controller->setLoopFile(loop); }
    bool isLoopingFile() const { return m_controller && m_controller->isLoopingFile(); }

    // Subtitle look
    void setSubtitleScale(double scale) { m_controller->setSubtitleScale(scale); }
    void setSubtitlePosition(int position) { m_controller->setSubtitlePosition(position); }
    void setSubtitleBackground(bool on) { m_controller->setSubtitleBackground(on); }

    // Chapters
    void nextChapter();
    void previousChapter();
    int currentChapter() const { return m_controller ? m_controller->currentChapter() : 0; }
    int chapterCount() const { return m_controller ? m_controller->chapterCount() : 0; }
    QString currentChapterTitle() const { return m_controller ? m_controller->currentChapterTitle() : QString(); }

    // Stream Stats
    StreamStats streamStats() const { return m_controller ? m_controller->streamStats() : StreamStats{}; }

    // Track controls
    void setAudioTrack(int id);
    void setVideoTrack(int id);
    void setSubtitleTrack(int id);
    void addSubtitleTrack(const QString& filePath);

    // Screenshot and Audio enhancement
    void takeScreenshot(bool includeSubtitles = false);
    void setDialogueBoost(bool enabled);
    void setNightMode(bool enabled) { m_controller->setNightMode(enabled); }

    const std::vector<TrackInfo>& audioTracks() const { return m_controller->audioTracks(); }
    const std::vector<TrackInfo>& videoTracks() const { return m_controller->videoTracks(); }
    const std::vector<TrackInfo>& subtitleTracks() const { return m_controller->subtitleTracks(); }

    PlaybackState state() const { return m_controller->state(); }
    bool hasMedia() const { return m_controller ? m_controller->hasMedia() : false; }
    const MediaInfo& mediaInfo() const { return m_controller->mediaInfo(); }
    double position() const { return m_controller->position(); }
    double duration() const { return m_controller->duration(); }
    int volume() const { return m_controller->volume(); }
    bool isMuted() const { return m_controller->isMuted(); }

signals:
    void stateChanged(PlaybackState state);
    void mediaLoaded(const MediaInfo& info);
    void videoParamsChanged(int width, int height, int displayWidth, int displayHeight, double dar);
    void positionChanged(double seconds);
    void durationChanged(double seconds);
    void volumeChanged(int percent);
    void muteChanged(bool muted);
    void speedChanged(double speed);
    void mediaEnded();
    void errorOccurred(const QString& error);
    void tracksChanged(const std::vector<TrackInfo>& audio, const std::vector<TrackInfo>& video, const std::vector<TrackInfo>& sub);
    void screenshotTaken(const QString& filePath);
    void subtitleAdded(const QString& fileName);
    void subtitleDelayChanged(double seconds);
    void audioDelayChanged(double seconds);
    void chaptersChanged(const std::vector<ChapterInfo>& chapters);
    void chapterChanged(int chapterIndex, const QString& title);

private:
    std::unique_ptr<MpvController> m_controller;
};

} // namespace kvikplay
