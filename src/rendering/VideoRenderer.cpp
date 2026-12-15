#include "VideoRenderer.h"
#include <QPainter>
#include <QLinearGradient>
#include <QSvgRenderer>
#include <QDebug>
#include <QOpenGLFunctions>
#include "app/DiagnosticsLog.h"

namespace kvikplay {

VideoRenderer::VideoRenderer(QWidget* parent)
    : QOpenGLWidget(parent) {
    setUpdateBehavior(QOpenGLWidget::NoPartialUpdate);
}

VideoRenderer::~VideoRenderer() {
    if (isValid()) {
        makeCurrent();
        if (m_mpv_gl) {
            mpv_render_context_set_update_callback(m_mpv_gl, nullptr, nullptr);
            mpv_render_context_free(m_mpv_gl);
            m_mpv_gl = nullptr;
        }
        doneCurrent();
    }
}

void VideoRenderer::setMpvHandle(mpv_handle* mpv) {
    m_mpv = mpv;
}

void VideoRenderer::setMediaInfo(const MediaInfo& info) {
    m_mediaInfo = info;
    m_hasVideo = info.hasVideo();
    update();
}

void VideoRenderer::setHasVideo(bool hasVideo) {
    if (m_hasVideo != hasVideo) {
        m_hasVideo = hasVideo;
        update();
    }
}

void* VideoRenderer::getProcAddress(void* ctx, const char* name) {
    Q_UNUSED(ctx);
    QOpenGLContext* glctx = QOpenGLContext::currentContext();
    if (!glctx) return nullptr;
    return reinterpret_cast<void*>(glctx->getProcAddress(QByteArray(name)));
}

void VideoRenderer::onRenderUpdateStatic(void* ctx) {
    auto* self = static_cast<VideoRenderer*>(ctx);
    if (!self->m_renderUpdatePending.exchange(true)) {
        QMetaObject::invokeMethod(self, &VideoRenderer::requestRenderUpdate, Qt::QueuedConnection);
    }
}

void VideoRenderer::requestRenderUpdate() {
    m_renderUpdatePending.store(false);
    if (!m_mpv_gl) return;
    uint64_t flags = mpv_render_context_update(m_mpv_gl);
    if (flags & MPV_RENDER_UPDATE_FRAME) {
        update();
    }
}

void VideoRenderer::initializeGL() {
    DiagnosticsLog::write("app", QStringLiteral("initializeGL (already set up: %1, mpv: %2)")
        .arg(m_initialized ? QStringLiteral("yes") : QStringLiteral("no"),
             m_mpv ? QStringLiteral("yes") : QStringLiteral("no")));
    if (m_initialized || !m_mpv) return;

    mpv_opengl_init_params gl_init_params{
        .get_proc_address = getProcAddress,
        .get_proc_address_ctx = nullptr
    };

    int advanced_control = 0;
    mpv_render_param params[]{
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_OPENGL)},
        {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl_init_params},
        {MPV_RENDER_PARAM_ADVANCED_CONTROL, &advanced_control},
        {MPV_RENDER_PARAM_INVALID, nullptr}
    };

    QString gl;
    if (QOpenGLContext* ctx = QOpenGLContext::currentContext()) {
        QOpenGLFunctions* f = ctx->functions();
        auto str = [f](GLenum e) {
            const auto* s = reinterpret_cast<const char*>(f->glGetString(e));
            return s ? QString::fromLatin1(s) : QStringLiteral("?");
        };
        const QSurfaceFormat fmt = ctx->format();
        gl = QStringLiteral("OpenGL %1.%2%3 · %4 · %5")
                 .arg(fmt.majorVersion()).arg(fmt.minorVersion())
                 .arg(fmt.profile() == QSurfaceFormat::CoreProfile ? QStringLiteral(" core") : QString())
                 .arg(str(GL_RENDERER), str(GL_VERSION));
    } else {
        gl = QStringLiteral("no OpenGL context");
    }

    const int rc = mpv_render_context_create(&m_mpv_gl, m_mpv, params);
    if (rc < 0) {
        qWarning() << "Failed to initialize mpv OpenGL render context:" << mpv_error_string(rc);
        m_diagnostics = gl + QStringLiteral(" · mpv render: FAILED (%1)").arg(QString::fromUtf8(mpv_error_string(rc)));
        DiagnosticsLog::write("app", QStringLiteral("render setup: ") + m_diagnostics);
        m_setupDone = true;
        emit renderSetupFinished(false); // still play: audio works without it
        return;
    }

    mpv_render_context_set_update_callback(m_mpv_gl, onRenderUpdateStatic, this);
    m_initialized = true;
    m_setupDone = true;
    m_diagnostics = gl + QStringLiteral(" · mpv render: ok");
    DiagnosticsLog::write("app", QStringLiteral("render setup: ") + m_diagnostics);
    emit renderSetupFinished(true);
}

void VideoRenderer::resizeGL(int w, int h) {
    Q_UNUSED(w);
    Q_UNUSED(h);
}

void VideoRenderer::paintGL() {
    if (m_hasVideo && m_mpv_gl) {
        GLint fboId = defaultFramebufferObject();
        qreal dpr = devicePixelRatio();
        // Rounded like QOpenGLWidget sizes its FBO (size() * dpr), so a fractional scale
        // (e.g. 1.25 or 1.5 on Windows) does not leave a 1 px edge unrendered.
        int w = qRound(width() * dpr);
        int h = qRound(height() * dpr);

        mpv_opengl_fbo fbo{
            .fbo = fboId,
            .w = w,
            .h = h,
            .internal_format = 0
        };

        int flip_y = 1; // Qt FBO coordinate orientation
        int block_for_target_time = 0; // Never block Qt GUI render thread
        mpv_render_param params[]{
            {MPV_RENDER_PARAM_OPENGL_FBO, &fbo},
            {MPV_RENDER_PARAM_FLIP_Y, &flip_y},
            {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block_for_target_time},
            {MPV_RENDER_PARAM_INVALID, nullptr}
        };

        mpv_render_context_render(m_mpv_gl, params);
    } else {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        drawPlaceholder(painter);
    }
}

void VideoRenderer::drawPlaceholder(QPainter& painter) {
    // Deep Nordic Slate minimalist background
    QLinearGradient bgGrad(0, 0, width(), height());
    bgGrad.setColorAt(0.0, QColor(0x18, 0x1a, 0x20));
    bgGrad.setColorAt(1.0, QColor(0x0e, 0x10, 0x13));
    painter.fillRect(rect(), bgGrad);

    if (m_mediaInfo.isAudioOnly) {
        // Draw elegant audio visualization disc (parsed once)
        static QSvgRenderer discRenderer(QStringLiteral(":/icons/audio_disc.svg"));
        int discSize = std::min(width(), height()) / 3;
        discSize = std::clamp(discSize, 64, 160);
        QRect discRect(width() / 2 - discSize / 2, height() / 2 - discSize / 2 - 20, discSize, discSize);

        painter.setOpacity(0.85);
        discRenderer.render(&painter, discRect);

        // Display track title
        painter.setPen(QColor(0xee, 0xee, 0xee));
        QFont font = painter.font();
        font.setPointSize(14);
        font.setWeight(QFont::Medium);
        painter.setFont(font);

        QString title = m_mediaInfo.title.isEmpty() ? QStringLiteral("Audio Track") : m_mediaInfo.title;
        QRect textRect(20, discRect.bottom() + 16, width() - 40, 30);
        painter.drawText(textRect, Qt::AlignCenter | Qt::TextSingleLine, title);
    } else {
        // Neutral idle state
        static QSvgRenderer appIcon(QStringLiteral(":/icons/app_icon.svg")); // parsed once
        int iconSize = std::min(width(), height()) / 4;
        iconSize = std::clamp(iconSize, 48, 120);
        QRect iconRect(width() / 2 - iconSize / 2, height() / 2 - iconSize / 2 - 12, iconSize, iconSize);

        painter.setOpacity(0.35);
        appIcon.render(&painter, iconRect);

        painter.setOpacity(0.4);
        painter.setPen(QColor(0xaa, 0xaa, 0xaa));
        QFont font = painter.font();
        font.setPointSize(12);
        painter.setFont(font);

        QRect textRect(20, iconRect.bottom() + 16, width() - 40, 24);
        painter.drawText(textRect, Qt::AlignCenter, QStringLiteral("Drop media here or right-click to open"));
    }
}

} // namespace kvikplay
