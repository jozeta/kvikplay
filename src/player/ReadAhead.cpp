#include "ReadAhead.h"
#include <QFile>
#include <vector>

namespace kvikplay {

ReadAhead::ReadAhead() {
    m_pool.setMaxThreadCount(1);
}

ReadAhead::~ReadAhead() {
    cancel(); // m_pool's destructor then waits for the worker to notice
}

void ReadAhead::start(const QString& path) {
    start([path] { return path; });
}

void ReadAhead::start(std::function<QString()> resolvePath) {
    cancel();
    auto job = std::make_shared<Job>();
    m_job = job;
    m_pool.start([job, resolvePath = std::move(resolvePath)] {
        const QString path = job->cancelled.load() ? QString() : resolvePath();
        QFile file(path);
        if (!path.isEmpty() && file.open(QIODevice::ReadOnly)) {
            std::vector<char> buffer(static_cast<size_t>(kChunkBytes));
            qint64 total = 0;
            while (total < kMaxBytes && !job->cancelled.load()) {
                const qint64 got = file.read(buffer.data(), std::min(kChunkBytes, kMaxBytes - total));
                if (got <= 0) break;
                total += got;
                job->bytesRead.store(total);
            }
        }
        job->running.store(false);
    });
}

void ReadAhead::cancel() {
    if (m_job) m_job->cancelled.store(true);
}

bool ReadAhead::isRunning() const {
    return m_job && m_job->running.load();
}

qint64 ReadAhead::lastBytesRead() const {
    return m_job ? m_job->bytesRead.load() : 0;
}

} // namespace kvikplay
