#include "UpdateManager.h"
#include "version.h"
#include <QApplication>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <QUrl>
#include <memory>

namespace kvikplay {

namespace {

QNetworkRequest githubRequest(const QUrl& url) {
    QNetworkRequest req(url);
    // GitHub requires a User-Agent; a generic one, nothing about the user.
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Kvikplay/" KVIKPLAY_VERSION));
    req.setRawHeader("Accept", "application/vnd.github+json");
    req.setRawHeader("X-GitHub-Api-Version", "2022-11-28");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(30000); // 30 s without data
    return req;
}

// Runs on a worker thread: everything it needs is copied in, nothing touches widgets.
struct VerifyJob {
    QString zipPath;
    QString workDir;
    QString sha256;
    QString version;
    QString target;   // the running app bundle, to be replaced
    QString ownExe;   // this process's executable
    qint64 ownPid{0};
};

struct VerifyResult {
    bool ok{false};
    bool openPage{false}; // offer the release page instead
    QString what;
    QString why;
    QString newApp;
};

VerifyResult failure(const QString& what, const QString& why, bool openPage = false) {
    VerifyResult r;
    r.what = what;
    r.why = why;
    r.openPage = openPage;
    return r;
}

#ifdef Q_OS_MACOS
// Runs a tool and returns its exit code; output (stdout+stderr) in *out. Worker thread only.
int run(const QString& program, const QStringList& args, QString* out = nullptr) {
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(program, args);
    if (!p.waitForFinished(120000)) return -1;
    if (out) *out = QString::fromUtf8(p.readAll());
    return p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1;
}

QString teamIdOf(const QString& bundle) {
    QString out;
    run(QStringLiteral("/usr/bin/codesign"), {QStringLiteral("-dv"), QStringLiteral("--verbose=2"), bundle}, &out);
    return teamIdentifierFromCodesign(out);
}

QString runningBundlePath() {
    QDir dir(QCoreApplication::applicationDirPath()); // .../kvikplay.app/Contents/MacOS
    dir.cdUp();
    dir.cdUp();
    return dir.absolutePath().endsWith(QStringLiteral(".app")) ? dir.absolutePath() : QString();
}
#endif

// Every check, in trust order. Stops at the first failure; the caller removes workDir
// unless the result is ok.
VerifyResult runVerification(const VerifyJob& job, const std::atomic_bool& cancelled) {
    const QString notInstalled = QStringLiteral("The update was not installed.");
    const VerifyResult stopped = failure(notInstalled, QString());
#ifdef Q_OS_MACOS
    if (job.target.isEmpty() || !QFileInfo(QFileInfo(job.target).absolutePath()).isWritable()) {
        return failure(QStringLiteral("The update can't be installed automatically."),
                       QStringLiteral("Kvikplay can't write to the folder it is in. "
                                      "The download page opens so you can install it yourself."), true);
    }
    // The running app is trusted; its Team ID pins who may sign the update.
    const QString requirement = developerIdRequirement(teamIdOf(job.target));
    if (requirement.isEmpty()) {
        return failure(QStringLiteral("The update can't be installed automatically."),
                       QStringLiteral("This copy of Kvikplay isn't signed by a developer, so it can't verify "
                                      "the update. The download page opens instead."), true);
    }
    if (cancelled) return stopped;

    // The bytes on disk, not just the bytes that came over the network.
    if (sha256OfFile(job.zipPath) != job.sha256) {
        return failure(notInstalled,
                       QStringLiteral("The downloaded file doesn't match the checksum GitHub published for it, "
                                      "so it may be damaged or tampered with. Nothing was changed."));
    }
    if (cancelled) return stopped;

    const QString unpacked = job.workDir + QStringLiteral("/unpacked");
    if (run(QStringLiteral("/usr/bin/ditto"), {QStringLiteral("-x"), QStringLiteral("-k"), job.zipPath, unpacked}) != 0) {
        return failure(notInstalled, QStringLiteral("The download couldn't be unpacked."));
    }
    const QString appName = pickUnpackedApp(QDir(unpacked).entryList(
        QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System));
    const QString newApp = appName.isEmpty() ? QString() : unpacked + QLatin1Char('/') + appName;
    const QFileInfo appInfo(newApp);
    if (newApp.isEmpty() || !appInfo.isDir() || appInfo.isSymLink()) {
        return failure(notInstalled, QStringLiteral("The download doesn't contain the Kvikplay app. Nothing was changed."));
    }
    if (cancelled) return stopped;

    // Only an intact app signed with a Developer ID of the same team and accepted by Gatekeeper.
    const bool signatureOk =
        run(QStringLiteral("/usr/bin/codesign"), {QStringLiteral("--verify"), QStringLiteral("--deep"),
                                                  QStringLiteral("--strict"), QStringLiteral("-R"),
                                                  QLatin1Char('=') + requirement, newApp}) == 0 &&
        !cancelled &&
        run(QStringLiteral("/usr/sbin/spctl"), {QStringLiteral("--assess"), QStringLiteral("--type"),
                                                QStringLiteral("execute"), newApp}) == 0;
    if (cancelled) return stopped;
    if (!signatureOk) {
        return failure(notInstalled,
                       QStringLiteral("The downloaded app isn't signed by the Kvikplay developer or isn't approved "
                                      "by macOS. Nothing was changed."));
    }

    // Info.plist is sealed by the signature checked above, so its version can be trusted.
    QString bundleVersion;
    run(QStringLiteral("/usr/bin/plutil"), {QStringLiteral("-extract"), QStringLiteral("CFBundleShortVersionString"),
                                            QStringLiteral("raw"), QStringLiteral("-o"), QStringLiteral("-"),
                                            newApp + QStringLiteral("/Contents/Info.plist")}, &bundleVersion);
    if (!bundleVersionMatches(bundleVersion, job.version)) {
        return failure(notInstalled,
                       QStringLiteral("The downloaded app isn't Kvikplay %1. Nothing was changed.").arg(job.version));
    }

    // Other windows opened with `open -n` run from the same bundle; replacing it under
    // them is unsafe, so ask the user to close them first.
    QString ps;
    run(QStringLiteral("/bin/ps"), {QStringLiteral("-axo"), QStringLiteral("pid=,comm=")}, &ps);
    const QString canonicalExe = QFileInfo(job.ownExe).canonicalFilePath();
    if (!otherInstancePids(ps, job.ownExe, job.ownPid).isEmpty() ||
        (!canonicalExe.isEmpty() && !otherInstancePids(ps, canonicalExe, job.ownPid).isEmpty())) {
        return failure(notInstalled,
                       QStringLiteral("Another Kvikplay window is open. Close the other Kvikplay windows and "
                                      "try again. Nothing was changed."));
    }
    if (cancelled) return stopped;

    VerifyResult ok;
    ok.ok = true;
    ok.newApp = newApp;
    return ok;
#else
    Q_UNUSED(job);
    Q_UNUSED(cancelled);
    Q_UNUSED(stopped);
    return failure(QStringLiteral("The update can't be installed automatically."),
                   QStringLiteral("The download page opens so you can install it yourself."), true);
#endif
}

} // namespace

UpdateManager::UpdateManager(QWidget* dialogParent, QObject* parent)
    : QObject(parent)
    , m_net(new QNetworkAccessManager(this))
    , m_dialogParent(dialogParent) {}

UpdateManager::~UpdateManager() {
    // A verification still running cleans up its own folder once it sees this.
    if (m_verifyCancelled) *m_verifyCancelled = true;
    // A download still running: stop it without running its finished handler, then remove
    // its temp folder (the file is closed when the reply's handlers are destroyed).
    if (m_download) {
        m_download->disconnect();
        m_download->abort();
        delete m_download.data();
    }
    delete m_progress.data();
    if (!m_downloadDir.isEmpty()) QDir(m_downloadDir).removeRecursively();
}

void UpdateManager::checkForUpdates(bool userInitiated) {
    if (m_busy) return;
    m_busy = true;
    const QUrl api(QStringLiteral("https://api.github.com/repos/%1/releases/latest").arg(QLatin1String(kUpdateRepo)));
    QNetworkReply* reply = m_net->get(githubRequest(api));
    connect(reply, &QNetworkReply::finished, this, [this, reply, userInitiated]() {
        reply->deleteLater();
        m_busy = false;
        if (reply->error() != QNetworkReply::NoError) {
            if (userInitiated) {
                showError(QStringLiteral("Couldn't check for updates."),
                          QStringLiteral("%1\n\nCheck your internet connection and try again.").arg(reply->errorString()));
            }
            return;
        }
        const auto info = parseLatestRelease(reply->readAll(), currentPlatformSuffix());
        if (!info) {
            if (userInitiated) {
                showError(QStringLiteral("Couldn't check for updates."),
                          QStringLiteral("GitHub sent an answer Kvikplay doesn't understand. Try again later."));
            }
            return;
        }
        onReleaseInfo(*info, userInitiated);
    });
}

void UpdateManager::onReleaseInfo(const ReleaseInfo& info, bool userInitiated) {
    if (!isNewerVersion(info.version, QStringLiteral(KVIKPLAY_VERSION))) {
        if (userInitiated) {
            QMessageBox::information(m_dialogParent, QStringLiteral("No update available"),
                                     QStringLiteral("You're using the latest version of Kvikplay (%1).")
                                         .arg(QStringLiteral(KVIKPLAY_VERSION)));
        }
        return;
    }

    QMessageBox box(m_dialogParent);
    box.setWindowTitle(QStringLiteral("Update available"));
    box.setTextFormat(Qt::PlainText);
    box.setText(QStringLiteral("Kvikplay %1 is available. You have %2.")
                    .arg(info.version, QStringLiteral(KVIKPLAY_VERSION)));
    if (!info.notes.trimmed().isEmpty()) {
        box.setDetailedText(info.notes); // plain text: release notes are not rendered as HTML
    }

    QPushButton* primary = nullptr;
    if (!info.assetUrl.isEmpty()) {
        box.setInformativeText(QStringLiteral("Do you want to download and install it now? "
                                              "Kvikplay restarts when the update is installed."));
        primary = box.addButton(QStringLiteral("Install Update"), QMessageBox::AcceptRole);
    } else {
        box.setInformativeText(QStringLiteral("There is no automatic update for this computer yet. "
                                              "Open the download page to get it."));
        primary = box.addButton(QStringLiteral("Open Download Page"), QMessageBox::AcceptRole);
    }
    box.addButton(QStringLiteral("Not Now"), QMessageBox::RejectRole);
    box.setDefaultButton(primary);
    box.exec();
    if (box.clickedButton() != primary) return;

    if (info.assetUrl.isEmpty()) {
        openReleasePage(info);
    } else {
        downloadAndInstall(info);
    }
}

void UpdateManager::downloadAndInstall(const ReleaseInfo& info) {
    QTemporaryDir tmp(QDir::tempPath() + QStringLiteral("/kvikplay-update-XXXXXX"));
    if (!tmp.isValid()) {
        showError(QStringLiteral("Couldn't download the update."), QStringLiteral("No temporary folder is available."));
        return;
    }
    tmp.setAutoRemove(false); // removed below on failure, or by the installer helper after the swap
    const QString workDir = tmp.path();
    const QString zipPath = tmp.filePath(info.assetName);
    auto file = std::make_shared<QFile>(zipPath);
    if (!file->open(QIODevice::WriteOnly)) {
        const QString why = file->errorString();
        QDir(workDir).removeRecursively();
        showError(QStringLiteral("Couldn't download the update."), why);
        return;
    }
    auto hash = std::make_shared<QCryptographicHash>(QCryptographicHash::Sha256);
    auto writeError = std::make_shared<QString>(); // set when saving to disk fails

    auto* progress = new QProgressDialog(QStringLiteral("Downloading Kvikplay %1…").arg(info.version),
                                         QStringLiteral("Cancel"), 0, 100, m_dialogParent);
    progress->setWindowTitle(QStringLiteral("Updating Kvikplay"));
    progress->setMinimumDuration(0);
    progress->setAutoClose(false);
    progress->setValue(0);

    m_busy = true;
    m_downloadDir = workDir;
    m_progress = progress;
    QNetworkReply* reply = m_net->get(githubRequest(QUrl(info.assetUrl)));
    m_download = reply;
    auto save = [file, hash, writeError](const QByteArray& chunk) {
        if (!writeError->isEmpty() || chunk.isEmpty()) return;
        hash->addData(chunk);
        if (file->write(chunk) != chunk.size()) {
            *writeError = file->errorString().isEmpty() ? QStringLiteral("The disk may be full.") : file->errorString();
        }
    };
    connect(reply, &QNetworkReply::readyRead, this, [reply, save, writeError]() {
        save(reply->readAll());
        if (!writeError->isEmpty()) reply->abort();
    });
    connect(reply, &QNetworkReply::downloadProgress, progress, [progress](qint64 got, qint64 total) {
        if (total > 0) progress->setValue(static_cast<int>(got * 100 / total));
    });
    connect(progress, &QProgressDialog::canceled, reply, &QNetworkReply::abort);
    connect(reply, &QNetworkReply::finished, this, [this, reply, file, hash, writeError, save, progress, info, zipPath,
                                                    workDir]() {
        reply->deleteLater();
        progress->deleteLater();
        m_download = nullptr;
        m_downloadDir.clear();
        save(reply->readAll());
        if (writeError->isEmpty() && !file->flush()) *writeError = file->errorString();
        file->close();
        if (writeError->isEmpty() && file->error() != QFileDevice::NoError) *writeError = file->errorString();

        if (!writeError->isEmpty()) {
            m_busy = false;
            QDir(workDir).removeRecursively();
            showError(QStringLiteral("Couldn't save the update."),
                      QStringLiteral("%1\n\nNothing was changed.").arg(*writeError));
            return;
        }
        if (reply->error() == QNetworkReply::OperationCanceledError) {
            m_busy = false;
            QDir(workDir).removeRecursively();
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            m_busy = false;
            QDir(workDir).removeRecursively();
            showError(QStringLiteral("Couldn't download the update."),
                      QStringLiteral("%1\n\nTry again later.").arg(reply->errorString()));
            return;
        }
        if (QString::fromLatin1(hash->result().toHex()) != info.sha256) {
            m_busy = false;
            QDir(workDir).removeRecursively();
            showError(QStringLiteral("The update was not installed."),
                      QStringLiteral("The downloaded file doesn't match the checksum GitHub published for it, "
                                     "so it may be damaged or tampered with. Nothing was changed."));
            return;
        }
        verifyDownloaded(zipPath, info);
    });
}

void UpdateManager::verifyDownloaded(const QString& zipPath, const ReleaseInfo& info) {
    VerifyJob job;
    job.zipPath = zipPath;
    job.workDir = QFileInfo(zipPath).absolutePath();
    job.sha256 = info.sha256;
    job.version = info.version;
#ifdef Q_OS_MACOS
    job.target = runningBundlePath();
#endif
    job.ownExe = QCoreApplication::applicationFilePath();
    job.ownPid = QCoreApplication::applicationPid();

    // ditto, codesign, spctl and the hash can take many seconds: keep them off the GUI thread.
    auto* busy = new QProgressDialog(QStringLiteral("Verifying the update…"), QString(), 0, 0, m_dialogParent);
    busy->setWindowTitle(QStringLiteral("Updating Kvikplay"));
    busy->setCancelButton(nullptr);
    busy->setWindowModality(Qt::WindowModal);
    busy->setMinimumDuration(0);
    busy->setValue(0);

    m_busy = true;
    auto cancelled = std::make_shared<std::atomic_bool>(false);
    m_verifyCancelled = cancelled;
    auto result = std::make_shared<VerifyResult>();
    QThread* worker = QThread::create([job, cancelled, result]() {
        *result = runVerification(job, *cancelled);
        if (!result->ok || *cancelled) QDir(job.workDir).removeRecursively();
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    connect(worker, &QThread::finished, this, [this, result, info, job, busy]() {
        busy->close();
        busy->deleteLater();
        m_verifyCancelled.reset();
        m_busy = false;
        if (!result->ok) {
            if (!result->why.isEmpty()) showError(result->what, result->why);
            if (result->openPage) openReleasePage(info);
            return;
        }
        // After Kvikplay has quit, the helper swaps the app in with rollback and relaunches
        // it. Paths are passed as arguments, never pasted into the script.
        const bool started = QProcess::startDetached(QStringLiteral("/bin/sh"),
            {QStringLiteral("-c"), installHelperScript(), QStringLiteral("kvikplay-update"),
             QString::number(job.ownPid), job.target, result->newApp, job.workDir, QStringLiteral("/usr/bin/open")});
        if (!started) {
            QDir(job.workDir).removeRecursively();
            showError(QStringLiteral("The update was not installed."), QStringLiteral("The installer couldn't be started."));
            return;
        }
        emit aboutToInstall();
        QApplication::quit(); // the helper waits for this process to exit
    });
    worker->start();
}

void UpdateManager::showError(const QString& what, const QString& why) {
    QMessageBox box(m_dialogParent);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(QStringLiteral("Kvikplay update"));
    box.setTextFormat(Qt::PlainText);
    box.setText(what);
    box.setInformativeText(why);
    box.exec();
}

void UpdateManager::openReleasePage(const ReleaseInfo& info) {
    QDesktopServices::openUrl(QUrl(info.pageUrl));
}

} // namespace kvikplay
