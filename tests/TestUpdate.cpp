#include "TestCheck.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <iostream>
#include <sys/stat.h>
#include "update/UpdateLogic.h"

using namespace kvikplay;

static QByteArray release(const char* tag, const char* assetName, const char* url,
                          const char* digest, bool prerelease = false) {
    return QStringLiteral(R"({"tag_name":"%1","prerelease":%2,"draft":false,
        "html_url":"https://github.com/jozeta/kvikplay/releases/tag/%1",
        "body":"Fixes <b>things</b>",
        "assets":[{"name":"%3","browser_download_url":"%4","size":123,"digest":"%5"}]})")
        .arg(QString::fromUtf8(tag), prerelease ? QStringLiteral("true") : QStringLiteral("false"),
             QString::fromUtf8(assetName), QString::fromUtf8(url), QString::fromUtf8(digest))
        .toUtf8();
}


static bool writeFile(const QString& path, const QByteArray& data) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}

static QByteArray readFile(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// Runs the install helper on fake apps inside root (never on /Applications). The launcher
// is a fake that records its arguments instead of opening anything. Returns the exit code.
[[maybe_unused]] static int runInstallHelper(const QString& root, const QString& oldApp, const QString& newApp,
                            const QString& work) {
    const QString launcher = root + QStringLiteral("/launcher.sh");
    writeFile(launcher, QByteArrayLiteral("#!/bin/sh\nprintf '%s\\n' \"$@\" > \"$(dirname \"$0\")/launched\"\n"));
    QFile::setPermissions(launcher, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    QProcess p;
    // A pid that can't exist, so the helper doesn't wait.
    p.start(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), installHelperScript(), QStringLiteral("kvikplay-update"),
                                        QStringLiteral("99999999"), oldApp, newApp, work, launcher});
    if (!p.waitForFinished(30000)) return -1;
    return p.exitCode();
}

[[maybe_unused]] static void makeFakeApp(const QString& app, const QByteArray& marker) {
    CHECK(QDir().mkpath(app + QStringLiteral("/Contents")));
    CHECK(writeFile(app + QStringLiteral("/Contents/marker"), marker));
}

[[maybe_unused]] static void testInstallHelper() {
    std::cout << "[TestUpdate] Install helper: success replaces the app and relaunches it..." << std::endl;
    {
        QTemporaryDir root;
        CHECK(root.isValid());
        const QString parent = root.filePath(QStringLiteral("Applications"));
        const QString oldApp = parent + QStringLiteral("/kvikplay.app");
        const QString work = root.filePath(QStringLiteral("work"));
        const QString newApp = work + QStringLiteral("/unpacked/kvikplay.app");
        makeFakeApp(oldApp, "old");
        makeFakeApp(newApp, "new");
        runInstallHelper(root.path(), oldApp, newApp, work);
        CHECK(readFile(oldApp + QStringLiteral("/Contents/marker")) == "new");
        CHECK(!QFileInfo::exists(oldApp + QStringLiteral(".update-backup")));
        CHECK(!QFileInfo::exists(work));
        CHECK(readFile(root.filePath(QStringLiteral("launched"))) == ("-n\n" + oldApp + "\n").toUtf8());
    }

    std::cout << "[TestUpdate] Install helper: a stale backup from an earlier run is replaced..." << std::endl;
    {
        QTemporaryDir root;
        const QString parent = root.filePath(QStringLiteral("Applications"));
        const QString oldApp = parent + QStringLiteral("/kvikplay.app");
        const QString work = root.filePath(QStringLiteral("work"));
        const QString newApp = work + QStringLiteral("/unpacked/kvikplay.app");
        makeFakeApp(oldApp, "old");
        makeFakeApp(oldApp + QStringLiteral(".update-backup"), "stale");
        makeFakeApp(newApp, "new");
        runInstallHelper(root.path(), oldApp, newApp, work);
        CHECK(readFile(oldApp + QStringLiteral("/Contents/marker")) == "new");
        CHECK(!QFileInfo::exists(oldApp + QStringLiteral(".update-backup")));
    }

    std::cout << "[TestUpdate] Install helper: failed copy restores the old app..." << std::endl;
    {
        QTemporaryDir root;
        const QString parent = root.filePath(QStringLiteral("Applications"));
        const QString oldApp = parent + QStringLiteral("/kvikplay.app");
        const QString work = root.filePath(QStringLiteral("work"));
        CHECK(QDir().mkpath(work));
        makeFakeApp(oldApp, "old");
        runInstallHelper(root.path(), oldApp, work + QStringLiteral("/does-not-exist.app"), work);
        CHECK(readFile(oldApp + QStringLiteral("/Contents/marker")) == "old");
        CHECK(!QFileInfo::exists(oldApp + QStringLiteral(".update-backup")));
        CHECK(!QFileInfo::exists(work));
        CHECK(readFile(root.filePath(QStringLiteral("launched"))) == ("-n\n" + oldApp + "\n").toUtf8());
    }

    std::cout << "[TestUpdate] Install helper: failed move aside leaves the old app untouched..." << std::endl;
    {
        QTemporaryDir root;
        const QString parent = root.filePath(QStringLiteral("Applications"));
        const QString oldApp = parent + QStringLiteral("/kvikplay.app");
        const QString work = root.filePath(QStringLiteral("work"));
        const QString newApp = work + QStringLiteral("/unpacked/kvikplay.app");
        makeFakeApp(oldApp, "old");
        makeFakeApp(newApp, "new");
        CHECK(::chmod(QFile::encodeName(parent).constData(), 0555) == 0); // mv old -> backup fails
        runInstallHelper(root.path(), oldApp, newApp, work);
        ::chmod(QFile::encodeName(parent).constData(), 0755);
        CHECK(readFile(oldApp + QStringLiteral("/Contents/marker")) == "old");
        CHECK(!QFileInfo::exists(oldApp + QStringLiteral(".update-backup")));
        CHECK(!QFileInfo::exists(work));
        CHECK(readFile(root.filePath(QStringLiteral("launched"))) == ("-n\n" + oldApp + "\n").toUtf8());
    }
}

static void testVerificationHelpers() {
    std::cout << "[TestUpdate] Team ID: a forged line in the executable path doesn't win..." << std::endl;
    CHECK(teamIdentifierFromCodesign(QStringLiteral(
        "Executable=/x/a\nTeamIdentifier=EVILEVIL12\n.app/Contents/MacOS/k\nTeamIdentifier=6W6TD6P8G3\n"))
          == QStringLiteral("6W6TD6P8G3"));
    CHECK(teamIdentifierFromCodesign(QStringLiteral(
        "Executable=/x/a\nTeamIdentifier=EVILEVIL12\n.app/Contents/MacOS/k\nTeamIdentifier=not set\n")).isEmpty());
    CHECK(teamIdentifierFromCodesign(QStringLiteral("XTeamIdentifier=6W6TD6P8G3\n")).isEmpty());

    std::cout << "[TestUpdate] Code requirement pins the Developer ID team..." << std::endl;
    CHECK(developerIdRequirement(QStringLiteral("6W6TD6P8G3")) ==
          QStringLiteral("anchor apple generic and certificate 1[field.1.2.840.113635.100.6.2.6] and "
                         "certificate leaf[field.1.2.840.113635.100.6.1.13] and "
                         "certificate leaf[subject.OU] = \"6W6TD6P8G3\""));
    CHECK(developerIdRequirement(QString()).isEmpty());
    CHECK(developerIdRequirement(QStringLiteral("6W6TD6P8G")).isEmpty());
    CHECK(developerIdRequirement(QStringLiteral("6w6td6p8g3")).isEmpty());
    CHECK(developerIdRequirement(QStringLiteral("6W6TD6P8\" or")).isEmpty());

    std::cout << "[TestUpdate] Unpacked download: exactly one plain-named app..." << std::endl;
    CHECK(isPlainBundleName(QStringLiteral("kvikplay.app")));
    CHECK(isPlainBundleName(QStringLiteral("Kvikplay 2.app")));
    CHECK(!isPlainBundleName(QStringLiteral("kvik\nplay.app")));
    CHECK(!isPlainBundleName(QStringLiteral("kvik\tplay.app")));
    CHECK(!isPlainBundleName(QStringLiteral("kvik\x7fplay.app")));
    CHECK(!isPlainBundleName(QString::fromUtf8("kvikpl\xc3\xa4y.app")));
    CHECK(!isPlainBundleName(QStringLiteral("a/b.app")));
    CHECK(!isPlainBundleName(QStringLiteral(".app")));
    CHECK(!isPlainBundleName(QStringLiteral("kvikplay")));
    CHECK(pickUnpackedApp({QStringLiteral("kvikplay.app")}) == QStringLiteral("kvikplay.app"));
    CHECK(pickUnpackedApp({}).isEmpty());
    CHECK(pickUnpackedApp({QStringLiteral("kvikplay.app"), QStringLiteral("other.app")}).isEmpty());
    CHECK(pickUnpackedApp({QStringLiteral("kvikplay.app"), QStringLiteral("README")}).isEmpty());
    CHECK(pickUnpackedApp({QStringLiteral("kvik\nplay.app")}).isEmpty());
    CHECK(pickUnpackedApp({QStringLiteral("README")}).isEmpty());

    std::cout << "[TestUpdate] Hash of the file on disk..." << std::endl;
    {
        QTemporaryDir dir;
        const QString f = dir.filePath(QStringLiteral("a.zip"));
        CHECK(writeFile(f, "kvikplay"));
        CHECK(sha256OfFile(f) ==
              QString::fromLatin1(QCryptographicHash::hash("kvikplay", QCryptographicHash::Sha256).toHex()));
        CHECK(sha256OfFile(dir.filePath(QStringLiteral("missing.zip"))).isEmpty());
    }

    std::cout << "[TestUpdate] Downloaded bundle version must match the release..." << std::endl;
    CHECK(bundleVersionMatches(QStringLiteral("1.4.0\n"), QStringLiteral("1.4.0")));
    CHECK(!bundleVersionMatches(QStringLiteral("1.3.0\n"), QStringLiteral("1.4.0")));
    CHECK(!bundleVersionMatches(QString(), QStringLiteral("1.4.0")));
    CHECK(!bundleVersionMatches(QStringLiteral("1.4.0 beta"), QStringLiteral("1.4.0")));
    CHECK(!bundleVersionMatches(QStringLiteral("1.4"), QStringLiteral("1.4")));

    std::cout << "[TestUpdate] Other running copies of this app..." << std::endl;
    const QString exe = QStringLiteral("/Applications/kvikplay.app/Contents/MacOS/kvikplay");
    const QString ps = QStringLiteral(
        "    1 /sbin/launchd\n"
        "  500 /Applications/kvikplay.app/Contents/MacOS/kvikplay\n"
        "  501 /Applications/kvikplay.app/Contents/MacOS/kvikplay\n"
        "  502 /Users/x/build/kvikplay.app/Contents/MacOS/kvikplay\n"
        "  503 /Applications/kvikplay.app/Contents/MacOS/kvikplay-helper\n");
    CHECK(otherInstancePids(ps, exe, 500) == QList<qint64>{501});
    CHECK(otherInstancePids(ps, exe, 501) == QList<qint64>{500});
    CHECK(otherInstancePids(QStringLiteral("  500 ") + exe + QStringLiteral("\n"), exe, 500).isEmpty());
    const QString spaced = QStringLiteral("/Applications/My Apps/kvikplay.app/Contents/MacOS/kvikplay");
    CHECK(otherInstancePids(QStringLiteral("  77 ") + spaced + QStringLiteral("\n"), spaced, 1) == QList<qint64>{77});
}

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);

    std::cout << "[TestUpdate] Version comparison..." << std::endl;
    CHECK(isNewerVersion(QStringLiteral("v1.1.0"), QStringLiteral("1.0.0")));
    CHECK(isNewerVersion(QStringLiteral("1.10.0"), QStringLiteral("1.9.3")));   // numeric, not text
    CHECK(!isNewerVersion(QStringLiteral("v1.0.0"), QStringLiteral("1.0.0")));
    CHECK(!isNewerVersion(QStringLiteral("v0.9.9"), QStringLiteral("1.0.0")));
    CHECK(!isNewerVersion(QStringLiteral("nightly"), QStringLiteral("1.0.0"))); // unparsable: never newer

    const QString mac = QStringLiteral("macOS-arm64");
    const char* sha = "sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

    std::cout << "[TestUpdate] Release parsing picks this platform's asset..." << std::endl;
    auto r = parseLatestRelease(release("v1.2.0", "Kvikplay-1.2.0-macOS-arm64.zip",
        "https://github.com/jozeta/kvikplay/releases/download/v1.2.0/Kvikplay-1.2.0-macOS-arm64.zip", sha), mac);
    CHECK(r.has_value());
    CHECK(r->version == QStringLiteral("1.2.0"));
    CHECK(r->assetName == QStringLiteral("Kvikplay-1.2.0-macOS-arm64.zip"));
    CHECK(r->sha256 == QStringLiteral("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"));
    CHECK(r->notes == QStringLiteral("Fixes <b>things</b>")); // raw text; shown as plain text

    std::cout << "[TestUpdate] No asset for this platform: release page only..." << std::endl;
    auto w = parseLatestRelease(release("v1.2.0", "Kvikplay-1.2.0-macOS-arm64.zip",
        "https://github.com/jozeta/kvikplay/releases/download/v1.2.0/x.zip", sha), QStringLiteral("Windows-x64"));
    CHECK(w.has_value());
    CHECK(w->assetUrl.isEmpty());
    CHECK(w->pageUrl.startsWith(QStringLiteral("https://github.com/jozeta/kvikplay/")));

    std::cout << "[TestUpdate] Untrusted download URLs and missing checksums are refused..." << std::endl;
    auto evil = parseLatestRelease(release("v1.2.0", "Kvikplay-1.2.0-macOS-arm64.zip",
        "https://evil.example/Kvikplay.zip", sha), mac);
    CHECK(evil.has_value() && evil->assetUrl.isEmpty());
    auto plain = parseLatestRelease(release("v1.2.0", "Kvikplay-1.2.0-macOS-arm64.zip",
        "http://github.com/jozeta/kvikplay/releases/download/v1.2.0/Kvikplay-1.2.0-macOS-arm64.zip", sha), mac);
    CHECK(plain.has_value() && plain->assetUrl.isEmpty());
    auto nodigest = parseLatestRelease(release("v1.2.0", "Kvikplay-1.2.0-macOS-arm64.zip",
        "https://github.com/jozeta/kvikplay/releases/download/v1.2.0/Kvikplay-1.2.0-macOS-arm64.zip", ""), mac);
    CHECK(nodigest.has_value() && nodigest->assetUrl.isEmpty());

    std::cout << "[TestUpdate] Pre-releases and garbage are ignored..." << std::endl;
    CHECK(!parseLatestRelease(release("v2.0.0", "a.zip", "https://github.com/a", sha, true), mac).has_value());
    CHECK(!parseLatestRelease(QByteArray("not json"), mac).has_value());

    std::cout << "[TestUpdate] Team ID from codesign output..." << std::endl;
    CHECK(teamIdentifierFromCodesign(QStringLiteral(
        "Executable=/x\nAuthority=Developer ID Application: A B (6W6TD6P8G3)\nTeamIdentifier=6W6TD6P8G3\n"))
          == QStringLiteral("6W6TD6P8G3"));
    CHECK(teamIdentifierFromCodesign(QStringLiteral("TeamIdentifier=not set\n")).isEmpty());

    testVerificationHelpers();
#ifdef Q_OS_MACOS
    // The install helper is a /bin/sh script using /usr/bin/ditto; it only runs on macOS
    // (Windows opens the release page instead).
    testInstallHelper();
#endif

    std::cout << "[TestUpdate] All tests passed!" << std::endl;
    return 0;
}
