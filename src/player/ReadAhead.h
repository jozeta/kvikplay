#pragma once

#include <QString>
#include <QThreadPool>
#include <atomic>
#include <functional>
#include <memory>

namespace kvikplay {

// Reads the start of a file on a worker thread and throws the data away, so the operating
// system has it in its cache when the file is opened a moment later. Only a hint: errors
// are ignored. Matters on network shares, hard disks and USB sticks; on an SSD it is cheap.
class ReadAhead {
public:
    static constexpr qint64 kMaxBytes = 16 * 1024 * 1024;
    static constexpr qint64 kChunkBytes = 1024 * 1024;

    ReadAhead();
    ~ReadAhead();
    ReadAhead(const ReadAhead&) = delete;
    ReadAhead& operator=(const ReadAhead&) = delete;

    // Starts reading `path`; cancels a read that is still running.
    void start(const QString& path);
    // Same, with the path found on the worker (finding it may touch the disk). An empty
    // path reads nothing. `resolvePath` must stay valid until this object is destroyed.
    void start(std::function<QString()> resolvePath);
    // Stops the running read at the next chunk. Never blocks.
    void cancel();

    bool isRunning() const;
    // Bytes the most recent read got through (0 if the file could not be opened).
    qint64 lastBytesRead() const;

private:
    // Shared with the worker, so a read can outlive this object without touching freed memory.
    struct Job {
        std::atomic<bool> cancelled{false};
        std::atomic<bool> running{true};
        std::atomic<qint64> bytesRead{0};
    };
    std::shared_ptr<Job> m_job;
    // Declared last so it is destroyed first: ~QThreadPool waits for a running read, so a
    // resolver that uses the owner's members never outlives them.
    QThreadPool m_pool;
};

} // namespace kvikplay
