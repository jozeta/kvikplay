#include "TestCheck.h"
#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <QThread>
#include <atomic>
#include <iostream>
#include "player/ReadAhead.h"

using namespace kvikplay;

static QString makeFile(const QTemporaryDir& dir, const char* name, qint64 bytes) {
    const QString path = dir.path() + QLatin1Char('/') + QLatin1String(name);
    QFile f(path);
    CHECK(f.open(QIODevice::WriteOnly));
    const QByteArray chunk(1024 * 1024, 'x');
    for (qint64 left = bytes; left > 0; left -= chunk.size()) f.write(chunk.constData(), std::min<qint64>(left, chunk.size()));
    f.close();
    return path;
}

static bool waitIdle(const ReadAhead& r, int ms = 5000) {
    for (int waited = 0; waited < ms; waited += 10) {
        if (!r.isRunning()) return true;
        QThread::msleep(10);
    }
    return !r.isRunning();
}

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    CHECK(dir.isValid());
    const qint64 mb = 1024 * 1024;

    std::cout << "[TestReadAhead] Small file is read whole..." << std::endl;
    ReadAhead r;
    r.start(makeFile(dir, "small.mkv", 3 * mb));
    CHECK(waitIdle(r));
    CHECK(r.lastBytesRead() == 3 * mb);

    std::cout << "[TestReadAhead] Large file: only the first 16 MB..." << std::endl;
    const QString big = makeFile(dir, "big.mkv", 20 * mb);
    r.start(big);
    CHECK(waitIdle(r));
    CHECK(r.lastBytesRead() == ReadAhead::kMaxBytes);
    CHECK(ReadAhead::kMaxBytes == 16 * mb);

    std::cout << "[TestReadAhead] Missing file: finishes, reads nothing..." << std::endl;
    r.start(dir.path() + QStringLiteral("/missing.mkv"));
    CHECK(waitIdle(r));
    CHECK(r.lastBytesRead() == 0);

    std::cout << "[TestReadAhead] Cancel stops early, never hangs..." << std::endl;
    r.start(big);
    r.cancel();
    CHECK(waitIdle(r));
    CHECK(r.lastBytesRead() <= ReadAhead::kMaxBytes);

    std::cout << "[TestReadAhead] The path is looked up on the worker, not the caller's thread..." << std::endl;
    {
        std::atomic<bool> onCaller{true};
        QThread* caller = QThread::currentThread();
        r.start([&]() { onCaller = QThread::currentThread() == caller; return big; });
        CHECK(waitIdle(r));
        CHECK(!onCaller.load());
        CHECK(r.lastBytesRead() == ReadAhead::kMaxBytes);
        r.start([]() { return QString(); });   // no next file
        CHECK(waitIdle(r));
        CHECK(r.lastBytesRead() == 0);
    }

    std::cout << "[TestReadAhead] Destroying while running is safe..." << std::endl;
    {
        ReadAhead temp;
        temp.start(big);
    }

    std::cout << "[TestReadAhead] All tests passed!" << std::endl;
    return 0;
}
