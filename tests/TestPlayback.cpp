#include <QCoreApplication>
#include <QTimer>
#include "TestCheck.h"
#include <iostream>
#include <cmath>
#include <clocale>
#include <QThread>
#include <QFileInfo>
#include <QDir>
#include <QTemporaryDir>
#include <QFile>
#include <functional>
#include "player/MediaPlayer.h"
#include "player/PlaybackState.h"
#include "formats/FormatRegistry.h"

static bool waitFor(QCoreApplication& app, const std::function<bool()>& cond, int ms = 5000) {
    for (int waited = 0; waited < ms; waited += 20) {
        app.processEvents();
        if (cond()) return true;
        QThread::msleep(20);
    }
    app.processEvents();
    return cond();
}

static QString mpvOption(kvikplay::MediaPlayer& p, const char* name) {
    char* v = mpv_get_property_string(p.controller()->handle(), (QByteArray("options/") + name).constData());
    QString out = v ? QString::fromUtf8(v) : QString();
    if (v) mpv_free(v);
    return out;
}

static QString findTestMedia(const QString& relPath) {
    if (QFileInfo::exists(relPath)) return relPath;
    if (QFileInfo::exists(QStringLiteral("../") + relPath)) return QStringLiteral("../") + relPath;
    return relPath;
}

int main(int argc, char* argv[]) {
    std::setlocale(LC_NUMERIC, "C");
    QCoreApplication app(argc, argv);
    using namespace kvikplay;

    std::cout << "[TestPlayback] Initializing MediaPlayer..." << std::endl;
    // Regression (1.0.0-1.2.2 on Windows): the app must ask mpv for exactly "libmpv". A list
    // such as "libmpv,null" makes mpv probe it, and outside macOS vo_libmpv refuses probing
    // (mpv video/out/vo_libmpv.c preinit), so mpv fell back to "null": sound, black window.
    {
        MediaPlayer appPlayer;
        CHECK(appPlayer.initialize());
        const QString vo = mpvOption(appPlayer, "vo");
        std::cout << "  app video output option: " << vo.toStdString() << std::endl;
        CHECK(vo == QStringLiteral("libmpv"));
    }

    // Resume on open: MainWindow::onMediaLoaded seeks to the saved position from the
    // mediaLoaded signal. mpv reports "duration" only after FILE_LOADED, so the seek used
    // to be clamped to 0 (first file) or to the previous file's duration.
    std::cout << "[TestPlayback] Testing seek from mediaLoaded (resume)..." << std::endl;
    {
        MediaPlayer resumePlayer;
        CHECK(resumePlayer.initialize(MediaPlayer::VideoOutput::Headless));
        double resumeAt = 2.0;
        double durationAtLoad = -1.0;
        auto c = QObject::connect(&resumePlayer, &MediaPlayer::mediaLoaded, [&](const MediaInfo& info) {
            durationAtLoad = info.duration;
            resumePlayer.seekAbsolute(resumeAt);
            resumePlayer.pause();
        });
        resumePlayer.openMedia(findTestMedia(QStringLiteral("test_media/test_16_9.mp4"))); // 3.0 s
        CHECK(waitFor(app, [&] { return durationAtLoad >= 0.0; }));
        std::cout << "  duration at mediaLoaded: " << durationAtLoad << std::endl;
        CHECK(std::abs(durationAtLoad - 3.0) < 0.1);
        CHECK(waitFor(app, [&] { return resumePlayer.state() == PlaybackState::Paused &&
                                        std::abs(resumePlayer.position() - resumeAt) < 0.3; }, 3000));
        std::cout << "  position after resume: " << resumePlayer.position() << std::endl;

        // A longer second file: the seek must not be clamped to the first file's 3 s.
        durationAtLoad = -1.0;
        resumeAt = 4.0;
        resumePlayer.openMedia(findTestMedia(QStringLiteral("test_media/test_multi_track.mkv"))); // 5.0 s
        CHECK(waitFor(app, [&] { return durationAtLoad >= 0.0; }));
        std::cout << "  duration at mediaLoaded: " << durationAtLoad << std::endl;
        CHECK(std::abs(durationAtLoad - 5.0) < 0.1);
        CHECK(waitFor(app, [&] { return resumePlayer.state() == PlaybackState::Paused &&
                                        std::abs(resumePlayer.position() - resumeAt) < 0.3; }, 3000));
        std::cout << "  position after resume: " << resumePlayer.position() << std::endl;
        QObject::disconnect(c);
    }

    // Media inspector: the decoder in use (hwdec-current) is only known once frames are
    // decoded; a value read earlier (e.g. right at mediaLoaded) must not stick.
    std::cout << "[TestPlayback] Testing hardware decoder in stream stats..." << std::endl;
    {
        MediaPlayer hwPlayer;
        CHECK(hwPlayer.initialize(MediaPlayer::VideoOutput::Headless));
        // Copy-back decoding works without a video output, so hwdec is in use if the machine has it.
        mpv_set_property_string(hwPlayer.controller()->handle(), "hwdec", "auto-copy");
        QString early;
        auto c = QObject::connect(&hwPlayer, &MediaPlayer::mediaLoaded, [&](const MediaInfo&) {
            early = hwPlayer.streamStats().hwdec;
        });
        hwPlayer.openMedia(findTestMedia(QStringLiteral("test_media/test_16_9.mp4")));
        CHECK(waitFor(app, [&] { return !early.isEmpty() && hwPlayer.position() > 0.5; }));
        QObject::disconnect(c);
        char* hw = mpv_get_property_string(hwPlayer.controller()->handle(), "hwdec-current");
        QString current = hw ? QString::fromUtf8(hw) : QString();
        if (hw) mpv_free(hw);
        if (current.isEmpty() || current == QStringLiteral("no")) current = QStringLiteral("Software");
        const QString shown = hwPlayer.streamStats().hwdec;
        std::cout << "  at mediaLoaded: " << early.toStdString() << ", now: " << shown.toStdString()
                  << ", mpv: " << current.toStdString() << std::endl;
        CHECK(shown == current);
        // The decoder can change while playing (here: forced to software; in real use a
        // hardware decoder that fails on the first frames). The inspector must follow.
        hwPlayer.streamStats();
        mpv_set_property_string(hwPlayer.controller()->handle(), "hwdec", "no");
        CHECK(waitFor(app, [&] { return hwPlayer.streamStats().hwdec == QStringLiteral("Software"); }, 2000));
    }

    // No window in this test: decode without a video output.
    MediaPlayer player;
    bool initOk = player.initialize(MediaPlayer::VideoOutput::Headless);
    CHECK(initOk);

    // 1. Test 16:9 MP4
    std::cout << "[TestPlayback] Testing 16:9 MP4..." << std::endl;
    bool loaded = false;
    bool paramsChanged = false;
    QObject::connect(&player, &MediaPlayer::mediaLoaded, [&]() { loaded = true; });
    QObject::connect(&player, &MediaPlayer::videoParamsChanged, [&]() { paramsChanged = true; });

    player.openMedia(findTestMedia(QStringLiteral("test_media/test_16_9.mp4")));

    // Spin event loop until loaded (up to 3 seconds)
    for (int i = 0; i < 150 && (!loaded || !paramsChanged); ++i) {
        QThread::msleep(20);
        app.processEvents();
    }
    CHECK(loaded);
    CHECK(player.mediaInfo().hasVideo());
    CHECK(player.mediaInfo().width == 640);
    CHECK(player.mediaInfo().height == 360);
    CHECK(std::abs(player.mediaInfo().aspectRatio - (16.0 / 9.0)) < 0.05);

    // 2. Test Seeking and Volume
    std::cout << "[TestPlayback] Testing Seeking & Volume controls..." << std::endl;
    player.setVolume(75);
    CHECK(player.volume() == 75);

    player.adjustVolume(-15);
    CHECK(player.volume() == 60);

    player.toggleMute();
    CHECK(player.isMuted() == true);
    player.toggleMute();
    CHECK(player.isMuted() == false);

    player.seekRelative(1.0);

    // 3. Test Anamorphic Video (720x480 SAR 32/27 => DAR 16/9)
    std::cout << "[TestPlayback] Testing Anamorphic Video..." << std::endl;
    loaded = false;
    player.openMedia(findTestMedia(QStringLiteral("test_media/test_anamorphic.mp4")));
    for (int i = 0; i < 150 && (!loaded || std::abs(player.mediaInfo().aspectRatio - (16.0 / 9.0)) >= 0.1); ++i) {
        QThread::msleep(20);
        app.processEvents();
    }
    CHECK(loaded);
    CHECK(player.mediaInfo().hasVideo());
    CHECK(player.mediaInfo().width == 720);
    CHECK(player.mediaInfo().height == 480);
    std::cout << "Detected Anamorphic DAR: " << player.mediaInfo().aspectRatio << std::endl;
    CHECK(std::abs(player.mediaInfo().aspectRatio - (16.0 / 9.0)) < 0.1);

    // 4. Test 9:16 Vertical Video
    std::cout << "[TestPlayback] Testing 9:16 Vertical Video..." << std::endl;
    loaded = false;
    paramsChanged = false;
    player.openMedia(findTestMedia(QStringLiteral("test_media/test_9_16.mov")));
    for (int i = 0; i < 150 && (!loaded || !paramsChanged); ++i) {
        QThread::msleep(20);
        app.processEvents();
    }
    CHECK(loaded);
    CHECK(player.mediaInfo().hasVideo());
    CHECK(player.mediaInfo().width == 360);
    CHECK(player.mediaInfo().height == 640);
    CHECK(std::abs(player.mediaInfo().aspectRatio - (9.0 / 16.0)) < 0.05);

    // 5. Test Audio-only File (MP3)
    std::cout << "[TestPlayback] Testing Audio-only MP3..." << std::endl;
    loaded = false;
    player.openMedia(findTestMedia(QStringLiteral("test_media/test_audio.mp3")));
    for (int i = 0; i < 150 && !loaded; ++i) {
        QThread::msleep(20);
        app.processEvents();
    }
    CHECK(loaded);
    CHECK(player.mediaInfo().isAudioOnly);
    CHECK(!player.mediaInfo().hasVideo());

    // 6. Test Multi-Track Audio Selection
    std::cout << "[TestPlayback] Testing Multi-Track Media..." << std::endl;
    loaded = false;
    player.openMedia(findTestMedia(QStringLiteral("test_media/test_multi_track.mkv")));
    for (int i = 0; i < 150 && (!loaded || player.audioTracks().size() < 2); ++i) {
        QThread::msleep(20);
        app.processEvents();
    }
    CHECK(loaded);
    CHECK(player.audioTracks().size() >= 2);
    std::cout << "Found audio tracks: " << player.audioTracks().size() << std::endl;
    for (const auto& trk : player.audioTracks()) {
        std::cout << "  Track " << trk.id << ": " << trk.displayName().toStdString() << " (selected=" << trk.selected << ")" << std::endl;
    }
    auto mpvProp = [&](const char* name) {
        char* v = mpv_get_property_string(player.controller()->handle(), name);
        QString out = v ? QString::fromUtf8(v) : QString();
        if (v) mpv_free(v);
        return out;
    };
    player.setAudioTrack(2);
    CHECK(waitFor(app, [&] { return mpvProp("aid") == QStringLiteral("2"); }, 2000));
    player.setSubtitleTrack(0);
    CHECK(waitFor(app, [&] { return mpvProp("sid") == QStringLiteral("no"); }, 2000));
    player.setVideoTrack(1);
    CHECK(waitFor(app, [&] { return mpvProp("vid") == QStringLiteral("1"); }, 2000));

    // Test Dialogue Boost
    std::cout << "[TestPlayback] Testing Dialogue Boost..." << std::endl;
    player.setDialogueBoost(true);
    CHECK(waitFor(app, [&] { return mpvProp("af").contains(QStringLiteral("dynaudnorm")); }, 2000));
    player.setDialogueBoost(false);
    CHECK(waitFor(app, [&] { return mpvProp("af").isEmpty(); }, 2000));

    // Test Subtitle addition & delay sync
    std::cout << "[TestPlayback] Testing Subtitle addition & delay..." << std::endl;
    player.addSubtitleTrack(findTestMedia(QStringLiteral("test_media/test_sub.srt")));
    player.setSubtitleDelay(0.15);
    CHECK(std::abs(player.subtitleDelay() - 0.15) < 0.01);
    player.adjustSubtitleDelay(-0.05);
    CHECK(std::abs(player.subtitleDelay() - 0.10) < 0.01);

    // Test Keyframe Seeking & Speed
    std::cout << "[TestPlayback] Testing Keyframe Seeking & Speed..." << std::endl;
    player.seekAbsolute(1.5, false); // keyframe seek
    player.seekAbsolute(2.0, true);  // exact seek
    player.setSpeed(2.0);
    CHECK(player.speed() == 2.0);
    player.setSpeed(1.0);
    CHECK(player.speed() == 1.0);

    // Test Frame Stepping
    std::cout << "[TestPlayback] Testing Frame Stepping..." << std::endl;
    player.stepFrame();
    player.stepFrameBack();

    // Test Stream Stats & Caching
    std::cout << "[TestPlayback] Testing Stream Stats..." << std::endl;
    auto stats = player.streamStats();
    CHECK(stats.width > 0 || stats.fps >= 0.0);
    auto stats2 = player.streamStats();
    CHECK(stats2.fileFormat == stats.fileFormat);
    // Diagnostics: which video output mpv really uses. No window here, so "null".
    std::cout << "  video output: " << stats.videoOutput.toStdString() << std::endl;
    CHECK(stats.videoOutput == QStringLiteral("null"));

    // 7. Test Corrupt File Error Handling
    std::cout << "[TestPlayback] Testing Corrupt File Handling..." << std::endl;
    bool errorOccurred = false;
    QObject::connect(&player, &MediaPlayer::errorOccurred, [&](const QString& err) {
        std::cout << "Received expected error: " << err.toStdString() << std::endl;
        // Only the corrupt file's own error: an earlier one (the subtitle add above) can
        // still be queued, and this one must not arrive later, in the next test.
        if (err.startsWith(QStringLiteral("Playback error"))) errorOccurred = true;
    });
    player.openMedia(findTestMedia(QStringLiteral("test_media/corrupt.mp4")));
    for (int i = 0; i < 100 && !errorOccurred; ++i) {
        QThread::msleep(20);
        app.processEvents();
    }
    CHECK(errorOccurred);
    // Nothing is loaded now: position, duration and chapter must not keep the last file's values.
    CHECK(waitFor(app, [&] { return player.position() == 0.0 && player.duration() == 0.0; }, 1000));
    std::cout << "  after failed load: position " << player.position() << ", duration " << player.duration()
              << ", chapter " << player.currentChapter() << std::endl;
    CHECK(player.mediaInfo().duration == 0.0);
    CHECK(player.currentChapter() == -1);

    // Item 13 + 16: libmpv is hardened and starts without its built-in Lua scripts.
    std::cout << "[TestPlayback] Testing hardened mpv options..." << std::endl;
    for (const char* opt : {"config", "load-scripts", "ytdl", "access-references", "osc",
                            "load-stats-overlay", "load-console", "load-select", "load-commands",
                            "load-context-menu", "load-positioning", "load-auto-profiles"}) {
        const QString v = mpvOption(player, opt);
        if (v != QStringLiteral("no")) std::cerr << "  option " << opt << " = " << v.toStdString() << std::endl;
        CHECK(v == QStringLiteral("no"));
    }

    // Item 13: only formats from FormatRegistry are opened (no playlists, EDL, ...).
    std::cout << "[TestPlayback] Testing unsupported file rejection..." << std::endl;
    {
        QTemporaryDir tmp;
        const QString playlist = tmp.path() + QStringLiteral("/list.m3u");
        QFile f(playlist);
        CHECK(f.open(QIODevice::WriteOnly));
        f.write("http://example.invalid/stream.mp4\n");
        f.close();
        QString lastError;
        auto c = QObject::connect(&player, &MediaPlayer::errorOccurred, [&](const QString& e) { lastError = e; });
        player.openMedia(playlist);
        app.processEvents();
        QObject::disconnect(c);
        CHECK(lastError.contains(QStringLiteral("not a supported")));
        CHECK(player.mediaInfo().filePath != playlist);
    }

    // Security: a playlist renamed to .mp4 passes the extension check, but mpv
    // detects it by content. Kvikplay must refuse to play whatever it points to.
    std::cout << "[TestPlayback] Testing disguised playlist rejection..." << std::endl;
    {
        QTemporaryDir tmp;
        const QString target = QFileInfo(findTestMedia(QStringLiteral("test_media/test_4_3.mkv"))).absoluteFilePath();
        const QString fake = tmp.path() + QStringLiteral("/fake.mp4");
        QFile f(fake);
        CHECK(f.open(QIODevice::WriteOnly));
        f.write("#EXTM3U\n");
        f.write(target.toUtf8() + "\n");
        f.close();
        // Drain events left over from earlier tests before listening.
        waitFor(app, [] { return false; }, 300);
        QString err;
        bool targetLoaded = false;
        auto c = QObject::connect(&player, &MediaPlayer::errorOccurred, [&](const QString& e) { err = e; });
        auto c2 = QObject::connect(&player, &MediaPlayer::videoParamsChanged,
                                   [&](int w, int h, int, int, double) { if (w == 640 && h == 480) targetLoaded = true; });
        player.openMedia(fake);
        CHECK(waitFor(app, [&] { return !err.isEmpty(); }, 4000));
        waitFor(app, [] { return false; }, 500); // give a wrongly followed entry time to load
        QObject::disconnect(c);
        QObject::disconnect(c2);
        std::cout << "  error: " << err.toStdString() << std::endl;
        CHECK(!targetLoaded);                         // the referenced 4:3 clip never plays
        CHECK(player.state() != PlaybackState::Playing);
    }

    // Item 3: replay after the end, then pause, must not be stuck in Ended.
    std::cout << "[TestPlayback] Testing replay after end..." << std::endl;
    player.openMedia(findTestMedia(QStringLiteral("test_media/test_16_9.mp4")));
    CHECK(waitFor(app, [&] { return player.state() == PlaybackState::Playing && player.duration() > 1.0; }));
    player.seekAbsolute(player.duration() - 0.3, true);
    CHECK(waitFor(app, [&] { return player.state() == PlaybackState::Ended; }));
    player.togglePlayPause();   // replay from the start
    CHECK(waitFor(app, [&] { return player.state() == PlaybackState::Playing && player.position() < 1.0; }));
    player.togglePlayPause();   // must pause, not restart
    CHECK(waitFor(app, [&] { return player.state() == PlaybackState::Paused; }));

    // Item 5: a screenshot is reported only once the file exists; failures are reported.
    std::cout << "[TestPlayback] Testing screenshot completion..." << std::endl;
    {
        QTemporaryDir shotDir;
        player.controller()->setScreenshotDirectory(shotDir.path());
        QString saved;
        auto c = QObject::connect(&player, &MediaPlayer::screenshotTaken, [&](const QString& p) { saved = p; });
        player.takeScreenshot(false);
        CHECK(waitFor(app, [&] { return !saved.isEmpty(); }));
        CHECK(QFileInfo::exists(saved));
        QObject::disconnect(c);

        player.controller()->setScreenshotDirectory(shotDir.path() + QStringLiteral("/missing/dir"));
        QString err;
        auto c2 = QObject::connect(&player, &MediaPlayer::errorOccurred, [&](const QString& e) { err = e; });
        player.takeScreenshot(false);
        CHECK(waitFor(app, [&] { return !err.isEmpty(); }));
        CHECK(err.contains(QStringLiteral("Screenshot")));
        QObject::disconnect(c2);
    }

    // 1.4.0: audio delay, night mode + dialogue boost chain, volume to 150, loop, subtitle look.
    std::cout << "[TestPlayback] Testing audio delay, filters, volume, loop and subtitle look..." << std::endl;
    {
        auto prop = [&](const char* name) {
            char* v = mpv_get_property_string(player.controller()->handle(), name);
            QString out = v ? QString::fromUtf8(v) : QString();
            if (v) mpv_free(v);
            return out;
        };
        double reported = 0.0;
        auto c = QObject::connect(&player, &MediaPlayer::audioDelayChanged, [&](double d) { reported = d; });
        player.setAudioDelay(0.3);
        CHECK(std::abs(player.audioDelay() - 0.3) < 1e-9);
        CHECK(waitFor(app, [&] { return prop("audio-delay").toDouble() > 0.29; }, 2000));
        player.adjustAudioDelay(-0.1);
        CHECK(std::abs(player.audioDelay() - 0.2) < 1e-9);
        CHECK(std::abs(reported - 0.2) < 1e-9);
        player.setAudioDelay(0.0);
        QObject::disconnect(c);

        player.setDialogueBoost(true);
        player.setNightMode(true);
        CHECK(waitFor(app, [&] { const QString af = prop("af");
                                 return af.contains(QStringLiteral("acompressor")) && af.contains(QStringLiteral("dynaudnorm")); }, 2000));
        player.setDialogueBoost(false);   // night mode must survive
        CHECK(waitFor(app, [&] { const QString af = prop("af");
                                 return af.contains(QStringLiteral("acompressor")) && !af.contains(QStringLiteral("dynaudnorm")); }, 2000));
        player.setNightMode(false);
        CHECK(waitFor(app, [&] { return prop("af").isEmpty(); }, 2000));

        player.setVolume(140);
        CHECK(waitFor(app, [&] { return player.volume() == 140 && prop("volume").toDouble() > 139.0; }, 2000));
        player.setVolume(400);
        CHECK(player.volume() == 150);
        player.setVolume(100);

        player.setLoopFile(true);
        CHECK(player.isLoopingFile());
        CHECK(waitFor(app, [&] { return prop("loop-file") == QStringLiteral("inf"); }, 2000));
        player.setLoopFile(false);
        CHECK(waitFor(app, [&] { return prop("loop-file") == QStringLiteral("no"); }, 2000));

        player.setSubtitleScale(1.2);
        player.setSubtitlePosition(85);
        player.setSubtitleBackground(true);
        CHECK(waitFor(app, [&] { return std::abs(prop("sub-scale").toDouble() - 1.2) < 1e-6 &&
                                        std::abs(prop("sub-pos").toDouble() - 85.0) < 1e-6 &&
                                        prop("sub-border-style") == QStringLiteral("background-box"); }, 2000));
        player.setSubtitleBackground(false);
        CHECK(waitFor(app, [&] { return prop("sub-border-style") == QStringLiteral("outline-and-shadow"); }, 2000));
    }

    // Turning loop on after the video has ended (When a Video Ends: Stop) plays it again.
    std::cout << "[TestPlayback] Testing loop switched on at the end..." << std::endl;
    player.openMedia(findTestMedia(QStringLiteral("test_media/test_16_9.mp4")));
    CHECK(waitFor(app, [&] { return player.state() == PlaybackState::Playing && player.duration() > 1.0; }));
    player.seekAbsolute(player.duration() - 0.3, true);
    CHECK(waitFor(app, [&] { return player.state() == PlaybackState::Ended; }));
    player.setLoopFile(true);
    CHECK(waitFor(app, [&] { return player.state() == PlaybackState::Playing && player.position() < 1.5; }, 3000));
    player.setLoopFile(false);

    std::cout << "[TestPlayback] All playback tests passed successfully!" << std::endl;
    return 0;
}
