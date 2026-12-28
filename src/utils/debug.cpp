#include "utils/debug.h"

#include <array>
#include <atomic>
#include <cstring>
#include <deque>
#include <mutex>

namespace {
using Line = std::array<char, 384>;
struct Batch {
    std::array<Line, Logger::QueueLimit> lines;
    size_t count = 0;
};

Batch buffers[2];
Batch* pending = &buffers[0];
std::mutex queueMutex, writerMutex, historyMutex;
std::atomic<size_t> dropped{0}, truncated{0};
std::deque<std::string> history;
std::ofstream file;
size_t bytesWritten = 0, diskSkipped = 0, totalDropped = 0, totalTruncated = 0;
bool closed = false;

int Prefix(char* out, size_t size, const char* level) {
    SYSTEMTIME t{};
    GetSystemTime(&t);
    return std::snprintf(out, size, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ [%s] ",
        t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, level);
}

void Remember(const char* line) {
    std::lock_guard lock(historyMutex);
    if (history.size() == Logger::HistoryLimit) history.pop_front();
    history.emplace_back(line);
}

// Only the worker writes the file. Reserve room for a final loss report.
void Write(const char* line, bool final = false) {
    Remember(line);
    const size_t size = std::strlen(line) + 1;
    if (!file.is_open() || bytesWritten + size > Logger::FileLimit - (final ? 0 : 512)) {
        if (++diskSkipped == 1) Remember("[WARN] log.disk unavailable or full. Check session.stop for losses.");
        return;
    }
    file << line << '\n';
    bytesWritten += size;
}

void DrainLocked(bool shutdown) {
    // The writer holds writerMutex until the detached batch is empty. Producers
    // can fill the other buffer without waiting for file I/O or history updates.
    Batch* batch;
    {
        std::lock_guard lock(queueMutex);
        if (closed) return;
        closed = shutdown;
        batch = pending;
        pending = batch == &buffers[0] ? &buffers[1] : &buffers[0];
    }
    const size_t lost = dropped.exchange(0), shortened = truncated.exchange(0);
    if (!batch->count && !lost && !shortened && !shutdown) return;
    for (size_t i = 0; i < batch->count; ++i) Write(batch->lines[i].data());
    batch->count = 0;
    totalDropped += lost;
    totalTruncated += shortened;
    Line line{};
    if (lost || shortened) {
        int n = Prefix(line.data(), line.size(), "WARN");
        std::snprintf(line.data() + n, line.size() - n, "log.loss dropped=%zu truncated=%zu", lost, shortened);
        Write(line.data());
    }
    if (shutdown) {
        int n = Prefix(line.data(), line.size(), "INFO");
        std::snprintf(line.data() + n, line.size() - n,
            "session.stop dropped=%zu truncated=%zu disk_skipped=%zu", totalDropped, totalTruncated, diskSkipped);
        Write(line.data(), true);
    }
    if (file.is_open() && !file.flush()) {
        Remember("[ERROR] log.flush failed. Further events are available in the Log tab only.");
        file.close();
    }
}
}

void Logger::InitFile(const std::filesystem::path& folder, const char* build) {
    std::lock_guard writer(writerMutex);
    {
        std::lock_guard lock(queueMutex);
        closed = false;
    }
    {
        std::lock_guard lock(historyMutex);
        history.clear();
    }
    bytesWritten = diskSkipped = totalDropped = totalTruncated = 0;
    const auto path = folder / "log.txt";
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    if (!error && std::filesystem::exists(path, error) && !error) {
        std::filesystem::rename(path, folder / "log.previous.txt", error);
    }
    if (!error) file.open(path, std::ios::out | std::ios::binary | std::ios::app);
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    LOG_INFO("session.start id=%08lx%08lx build=%s queue=%zu history=%zu file_limit=%zu",
        now.dwHighDateTime, now.dwLowDateTime, build, QueueLimit, HistoryLimit, FileLimit);
    if (!file.is_open()) LOG_ERROR("log.open failed error=%d disk_logging=off", error.value());
    DrainLocked(false);
}

void Logger::Log(const char* level, const char* fmt, ...) {
    // Producers never wait for the UI or file writer, even during rotation or export.
    std::unique_lock lock(queueMutex, std::try_to_lock);
    if (!lock || closed || pending->count == QueueLimit) {
        ++dropped;
        return;
    }
    auto& line = pending->lines[pending->count++];
    const int n = Prefix(line.data(), line.size(), level);
    va_list args;
    va_start(args, fmt);
    const int length = std::vsnprintf(line.data() + n, line.size() - n, fmt, args);
    va_end(args);
    if (length < 0 || length >= static_cast<int>(line.size()) - n) ++truncated;
}

void Logger::Drain() {
    std::lock_guard writer(writerMutex);
    DrainLocked(false);
}

void Logger::Shutdown() {
    std::lock_guard writer(writerMutex);
    DrainLocked(true);
    if (file.is_open()) file.close();
}

std::vector<std::string> Logger::GetLogLines() {
    std::lock_guard lock(historyMutex);
    return { history.begin(), history.end() };
}
