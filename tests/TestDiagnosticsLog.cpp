#include "TestCheck.h"
#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <iostream>
#include "app/DiagnosticsLog.h"

using namespace kvikplay;

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    CHECK(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("kvikplay.log"));

    std::cout << "[TestDiagnosticsLog] Lines are written with a category..." << std::endl;
    DiagnosticsLog::open(path, 4096);
    DiagnosticsLog::write("app", QStringLiteral("render context ready"));
    DiagnosticsLog::write("mpv", QStringLiteral("vo/libmpv: No render context set."));
    qWarning("a Qt warning");
    DiagnosticsLog::flush();
    QFile f(path);
    CHECK(f.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(f.readAll());
    f.close();
    CHECK(text.contains(QStringLiteral("[app] render context ready")));
    CHECK(text.contains(QStringLiteral("[mpv] vo/libmpv: No render context set.")));
    CHECK(text.contains(QStringLiteral("a Qt warning")));

    std::cout << "[TestDiagnosticsLog] The file never grows past its cap..." << std::endl;
    for (int i = 0; i < 1000; ++i) DiagnosticsLog::write("mpv", QStringLiteral("line %1 of filler text").arg(i));
    DiagnosticsLog::flush();
    CHECK(QFile(path).size() <= 4096 + 200);

    std::cout << "[TestDiagnosticsLog] Opening again starts a fresh file..." << std::endl;
    DiagnosticsLog::open(path, 4096);
    DiagnosticsLog::flush();
    CHECK(QFile(path).size() < 200);

    // Two processes write the same file: every line must land at the current end of the
    // file, not at this process's own offset (which would overwrite the other's lines).
    std::cout << "[TestDiagnosticsLog] Writes go to the end even when another process appended..." << std::endl;
    {
        const QString shared = dir.filePath(QStringLiteral("shared.log"));
        DiagnosticsLog::open(shared, 4096);
        DiagnosticsLog::write("app", QStringLiteral("line from window one"));
        DiagnosticsLog::flush();
        {
            QFile other(shared);
            CHECK(other.open(QIODevice::WriteOnly | QIODevice::Append));
            other.write("line from window two\n");
        }
        DiagnosticsLog::write("app", QStringLiteral("second line from window one"));
        DiagnosticsLog::flush();
        QFile g(shared);
        CHECK(g.open(QIODevice::ReadOnly));
        const QString all = QString::fromUtf8(g.readAll());
        CHECK(all.contains(QStringLiteral("line from window two")));
        CHECK(all.contains(QStringLiteral("[app] line from window one")));
        CHECK(all.contains(QStringLiteral("[app] second line from window one")));
        DiagnosticsLog::open(path, 4096);
    }

    // A second instance (Windows "Open in New Window") shares the file with the first:
    // it appends instead of wiping the running instance's log.
    std::cout << "[TestDiagnosticsLog] Append mode keeps the existing lines..." << std::endl;
    DiagnosticsLog::write("app", QStringLiteral("first instance line"));
    DiagnosticsLog::flush();
    DiagnosticsLog::open(path, 4096, DiagnosticsLog::OpenMode::Append);
    DiagnosticsLog::write("app", QStringLiteral("second instance line"));
    DiagnosticsLog::flush();
    {
        QFile g(path);
        CHECK(g.open(QIODevice::ReadOnly));
        const QString all = QString::fromUtf8(g.readAll());
        CHECK(all.contains(QStringLiteral("[app] first instance line")));
        CHECK(all.contains(QStringLiteral("[app] second instance line")));
        CHECK(all.indexOf(QStringLiteral("first instance")) < all.indexOf(QStringLiteral("second instance")));
    }

    std::cout << "[TestDiagnosticsLog] All tests passed!" << std::endl;
    return 0;
}
