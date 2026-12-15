#pragma once

#include <QObject>
#include <QPointer>
#include <atomic>
#include <memory>
#include "UpdateLogic.h"

class QNetworkAccessManager;
class QNetworkReply;
class QProgressDialog;
class QWidget;

namespace kvikplay {

// Checks GitHub for a newer release, asks the user, then downloads, verifies and installs
// it. The automatic check at startup is silent on failure; a check from the About box
// reports every outcome.
//
// Trust: the release JSON comes from api.github.com over TLS; the download must come
// from github.com/<kUpdateRepo>/releases/download/ and match GitHub's SHA-256 digest. On
// macOS the file on disk is hashed again before unpacking, the unpacked folder must hold
// exactly one plain-named .app, which must satisfy a Developer ID code requirement for the
// running app's Team ID (codesign --verify --deep --strict -R), pass Gatekeeper and carry
// the release's version. Verification runs on a worker thread behind a busy dialog.
class UpdateManager : public QObject {
    Q_OBJECT

public:
    explicit UpdateManager(QWidget* dialogParent, QObject* parent = nullptr);
    ~UpdateManager() override;

    void checkForUpdates(bool userInitiated);

signals:
    // Emitted right before the app quits to let the installer replace it.
    void aboutToInstall();

private:
    void onReleaseInfo(const ReleaseInfo& info, bool userInitiated);
    void downloadAndInstall(const ReleaseInfo& info);
    void verifyDownloaded(const QString& zipPath, const ReleaseInfo& info);
    void showError(const QString& what, const QString& why);
    void openReleasePage(const ReleaseInfo& info);

    QNetworkAccessManager* m_net{nullptr};
    QPointer<QWidget> m_dialogParent;
    bool m_busy{false};
    QPointer<QNetworkReply> m_download;      // in-flight download, if any
    QPointer<QProgressDialog> m_progress;    // its progress dialog
    QString m_downloadDir;                   // its temp folder, removed if the download doesn't finish
    std::shared_ptr<std::atomic_bool> m_verifyCancelled; // set when we go away mid-verification
};

} // namespace kvikplay
