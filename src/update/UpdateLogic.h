#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

namespace kvikplay {

// Where releases are published. Only downloads from this repository are accepted.
inline constexpr const char* kUpdateRepo = "jozeta/kvikplay";

struct ReleaseInfo {
    QString version;   // "1.2.0" (tag without the leading v)
    QString notes;     // release body, raw: always show as plain text
    QString pageUrl;   // release page on github.com
    QString assetName; // empty when there is no trusted asset for this platform
    QString assetUrl;  // https://github.com/<repo>/releases/download/... or empty
    QString sha256;    // lowercase hex from GitHub's asset digest
};

// True when tag (e.g. "v1.2.0") is a newer x.y.z version than current. Unparsable
// tags are never newer.
bool isNewerVersion(const QString& tag, const QString& current);

// Parses the GitHub "latest release" JSON. Drafts, pre-releases and invalid JSON give
// nullopt. The asset for platformSuffix ("macOS-arm64", "Windows-x64") is only filled in
// when its URL is an https download from kUpdateRepo and GitHub supplied a SHA-256 digest;
// otherwise assetUrl stays empty and the caller can only offer the release page.
std::optional<ReleaseInfo> parseLatestRelease(const QByteArray& json, const QString& platformSuffix);

// "TeamIdentifier=XXXX" from `codesign -dv` output; empty when absent or "not set".
// Only whole lines that start with "TeamIdentifier=" count, and the last one wins:
// codesign prints it after the Executable= line, whose path could carry a forged line.
QString teamIdentifierFromCodesign(const QString& codesignOutput);

// The code requirement passed to `codesign --verify -R`: a Developer ID Application
// certificate issued by Apple for exactly teamId. Empty when teamId isn't a 10-character
// Team ID ([A-Z0-9]{10}), so nothing unchecked is ever pasted into the requirement.
QString developerIdRequirement(const QString& teamId);

// True for a bundle name that is plain printable ASCII (no control characters, no '/'),
// doesn't start with '.', and ends in ".app".
bool isPlainBundleName(const QString& name);

// The app to install from the top-level entries of the unpacked download: there must be
// exactly one entry, a plain-named .app. Empty otherwise.
QString pickUnpackedApp(const QStringList& entries);

// Lowercase hex SHA-256 of a file's contents; empty when it can't be read.
QString sha256OfFile(const QString& path);

// True when the CFBundleShortVersionString printed by `plutil -extract ... raw` is
// exactly the expected x.y.z release version.
bool bundleVersionMatches(const QString& plutilOutput, const QString& expectedVersion);

// Process IDs other than ownPid that run executablePath, from `ps -axo pid=,comm=` output
// (one "  <pid> <full executable path>" per line).
QList<qint64> otherInstancePids(const QString& psOutput, const QString& executablePath, qint64 ownPid);

// The macOS install helper, run with /bin/sh -c <script> kvikplay-update <pid> <old app>
// <new app> <work dir> <launcher>. It waits for pid to exit, moves the old app aside,
// copies the new one into place and relaunches with `<launcher> -n <old app>`. If moving
// the old app aside fails, the old app is left untouched; if the copy fails, the partial
// copy is removed and the old app is moved back. The work dir is always removed.
QString installHelperScript();

// The asset suffix for automatic installs ("macOS-arm64"); empty where updates can't be
// verified and installed automatically (Windows, Intel Macs): the release page opens instead.
QString currentPlatformSuffix();

} // namespace kvikplay
