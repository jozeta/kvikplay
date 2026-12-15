#include "UpdateLogic.h"
#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSysInfo>
#include <QVersionNumber>

namespace kvikplay {

namespace {
std::optional<QVersionNumber> parseVersion(QString text) {
    if (text.startsWith(QLatin1Char('v')) || text.startsWith(QLatin1Char('V'))) text.remove(0, 1);
    static const QRegularExpression strict(QStringLiteral("^\\d+\\.\\d+\\.\\d+$"));
    if (!strict.match(text).hasMatch()) return std::nullopt;
    return QVersionNumber::fromString(text);
}
} // namespace

bool isNewerVersion(const QString& tag, const QString& current) {
    const auto remote = parseVersion(tag);
    const auto local = parseVersion(current);
    return remote && local && *remote > *local;
}

std::optional<ReleaseInfo> parseLatestRelease(const QByteArray& json, const QString& platformSuffix) {
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return std::nullopt;
    const QJsonObject rel = doc.object();
    if (rel.value(QStringLiteral("draft")).toBool() || rel.value(QStringLiteral("prerelease")).toBool()) {
        return std::nullopt;
    }
    const auto version = parseVersion(rel.value(QStringLiteral("tag_name")).toString());
    if (!version) return std::nullopt;

    ReleaseInfo info;
    info.version = version->toString();
    info.notes = rel.value(QStringLiteral("body")).toString();
    const QString repoPage = QStringLiteral("https://github.com/%1/").arg(QLatin1String(kUpdateRepo));
    const QString page = rel.value(QStringLiteral("html_url")).toString();
    info.pageUrl = page.startsWith(repoPage) ? page : repoPage + QStringLiteral("releases/latest");

    if (platformSuffix.isEmpty()) return info;
    const QString wanted = QStringLiteral("Kvikplay-%1-%2.zip").arg(info.version, platformSuffix);
    const QString trustedPrefix =
        QStringLiteral("https://github.com/%1/releases/download/").arg(QLatin1String(kUpdateRepo));
    static const QRegularExpression hex64(QStringLiteral("^[0-9a-f]{64}$"));

    for (const QJsonValue& v : rel.value(QStringLiteral("assets")).toArray()) {
        const QJsonObject a = v.toObject();
        if (a.value(QStringLiteral("name")).toString() != wanted) continue;
        const QString url = a.value(QStringLiteral("browser_download_url")).toString();
        QString digest = a.value(QStringLiteral("digest")).toString().toLower();
        if (!digest.startsWith(QStringLiteral("sha256:"))) break;
        digest.remove(0, 7);
        if (!url.startsWith(trustedPrefix) || !hex64.match(digest).hasMatch()) break;
        info.assetName = wanted;
        info.assetUrl = url;
        info.sha256 = digest;
        break;
    }
    return info;
}

QString teamIdentifierFromCodesign(const QString& codesignOutput) {
    static const QRegularExpression id(QStringLiteral("^[A-Z0-9]{10}$"));
    const QString key = QStringLiteral("TeamIdentifier=");
    QString last;
    bool found = false;
    for (const QString& line : codesignOutput.split(QLatin1Char('\n'))) {
        if (!line.startsWith(key)) continue;
        last = line.mid(key.size()).trimmed();
        found = true;
    }
    return found && id.match(last).hasMatch() ? last : QString();
}

QString developerIdRequirement(const QString& teamId) {
    static const QRegularExpression id(QStringLiteral("^[A-Z0-9]{10}$"));
    if (!id.match(teamId).hasMatch()) return QString();
    // Apple's Developer ID Application requirement: an Apple-anchored chain whose
    // intermediate is the Developer ID CA and whose leaf is a Developer ID Application
    // certificate for this team.
    return QStringLiteral("anchor apple generic and certificate 1[field.1.2.840.113635.100.6.2.6] and "
                          "certificate leaf[field.1.2.840.113635.100.6.1.13] and "
                          "certificate leaf[subject.OU] = \"%1\"").arg(teamId);
}

bool isPlainBundleName(const QString& name) {
    const QString suffix = QStringLiteral(".app");
    if (!name.endsWith(suffix) || name.size() <= suffix.size() || name.startsWith(QLatin1Char('.'))) return false;
    for (const QChar c : name) {
        if (c.unicode() < 0x20 || c.unicode() > 0x7e || c == QLatin1Char('/')) return false;
    }
    return true;
}

QString pickUnpackedApp(const QStringList& entries) {
    return entries.size() == 1 && isPlainBundleName(entries.first()) ? entries.first() : QString();
}

QString sha256OfFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return QString();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&f) || f.error() != QFileDevice::NoError) return QString();
    return QString::fromLatin1(hash.result().toHex());
}

bool bundleVersionMatches(const QString& plutilOutput, const QString& expectedVersion) {
    const QString v = plutilOutput.trimmed();
    return parseVersion(v).has_value() && v == expectedVersion;
}

QList<qint64> otherInstancePids(const QString& psOutput, const QString& executablePath, qint64 ownPid) {
    QList<qint64> pids;
    for (const QString& raw : psOutput.split(QLatin1Char('\n'))) {
        const QString line = raw.trimmed();
        const qsizetype space = line.indexOf(QLatin1Char(' '));
        if (space <= 0) continue;
        bool ok = false;
        const qint64 pid = line.left(space).toLongLong(&ok);
        if (!ok || pid == ownPid) continue;
        if (line.mid(space + 1).trimmed() == executablePath) pids.append(pid);
    }
    return pids;
}

QString installHelperScript() {
    // Paths only ever arrive as arguments ($1..$5), never pasted into the script text.
    return QStringLiteral(
        "pid=\"$1\"; old=\"$2\"; new=\"$3\"; work=\"$4\"; launcher=\"$5\"\n"
        "while kill -0 \"$pid\" 2>/dev/null; do sleep 0.2; done\n"
        "backup=\"$old.update-backup\"\n"
        "[ -d \"$old\" ] && rm -rf \"$backup\"\n"
        "if [ -d \"$old\" ] && [ ! -e \"$backup\" ] && mv \"$old\" \"$backup\"; then\n"
        "  if /usr/bin/ditto \"$new\" \"$old\"; then\n"
        "    rm -rf \"$backup\"\n"
        "  else\n"
        "    rm -rf \"$old\"\n"
        "    mv \"$backup\" \"$old\"\n"
        "  fi\n"
        "fi\n"
        "rm -rf \"$work\"\n"
        "\"$launcher\" -n \"$old\"\n");
}

QString currentPlatformSuffix() {
#if defined(Q_OS_MACOS)
    return QSysInfo::currentCpuArchitecture() == QStringLiteral("arm64") ? QStringLiteral("macOS-arm64")
                                                                         : QString();
#else
    // Windows: no automatic install until Windows builds are Authenticode-signed and the
    // installer can verify the signer like on macOS; the download page opens instead.
    return QString();
#endif
}

} // namespace kvikplay
