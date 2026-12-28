#include "core/timeline/sequence_library.h"
#include <atomic>
#include <cstring>

namespace {
using Clock = std::chrono::steady_clock;
using Path = std::filesystem::path;
constexpr DWORD unsafe = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE;
struct Handle {
    HANDLE value = INVALID_HANDLE_VALUE;
    Handle() = default;
    Handle(const Handle&) = delete;
    ~Handle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};

bool PinDirectory(const Path& dir, Handle& handle) {
    if (dir.empty() || !dir.is_absolute()) { SetLastError(ERROR_INVALID_NAME); return false; }
    if (!CreateDirectoryW(dir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
    handle.value = CreateFileW(dir.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    BY_HANDLE_FILE_INFORMATION info{};
    if (handle.value == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(handle.value, &info)) return false;
    if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        SetLastError(ERROR_ACCESS_DENIED);
        return false;
    }
    return true;
}

bool Publish(HANDLE staged, const Path& destination, bool replace) {
    const DWORD n = DWORD(destination.native().size() * sizeof(wchar_t));
    std::vector<unsigned char> storage(sizeof(FILE_RENAME_INFO) + n);
    auto* info = reinterpret_cast<FILE_RENAME_INFO*>(storage.data());
    info->Flags = replace ? FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS : 0;
    info->FileNameLength = n;
    std::memcpy(info->FileName, destination.c_str(), n);
    return SetFileInformationByHandle(staged, FileRenameInfoEx, info, DWORD(storage.size())) != 0;
}
}

bool SequenceLibrary::Finish(const char* action, bool success, std::string message, DWORD error) {
    ok = success;
    status = std::move(message);
    if (error) status += " (Windows " + std::to_string(error) + ")";
    // Only fixed messages and parser diagnostics. No paths, user names or key data.
    Logger::Log(ok ? "INFO" : "WARN",
        "sequence.file source=sequencer action=%s outcome=%s error=%lu dirty=%d files=%zu limit=%zu keys=%zu ms=%.3f detail=%s",
        action, ok ? "success" : "rejected", error, Dirty(), files.size(), Capacity, timeline.Document().Count(),
        std::chrono::duration<double, std::milli>(Clock::now()-started).count(), status.c_str());
    return ok;
}

bool SequenceLibrary::Scan() {
    std::vector<std::string> list;
    WIN32_FIND_DATAW entry{};
    HANDLE search = FindFirstFileW((directory / "*.fcseq").c_str(), &entry);
    if (search == INVALID_HANDLE_VALUE) {
        if (GetLastError() != ERROR_FILE_NOT_FOUND) return false;
    } else {
        size_t examined = 0;
        do {
            if (++examined > 1024) break;
            if (entry.dwFileAttributes & unsafe) continue;
            std::wstring_view raw(entry.cFileName);
            if (raw.size() <= 6 || raw.size() > Fcseq::MaxName + 6 ||
                _wcsicmp(entry.cFileName + raw.size() - 6, L".fcseq") != 0) continue;
            raw.remove_suffix(6);
            if (std::any_of(raw.begin(), raw.end(), [](wchar_t c) { return c > 127; })) continue;
            std::string name;
            for (auto c : raw) name += static_cast<char>(c);
            if (!Fcseq::SafeName(name)) continue;
            list.push_back(name);
            if (list.size() > Capacity) break;
        } while (FindNextFileW(search, &entry));
        const auto error = GetLastError();
        FindClose(search);
        if (list.size() > Capacity || examined > 1024) {
            SetLastError(ERROR_TOO_MANY_NAMES);
            return false;
        }
        if (error != ERROR_NO_MORE_FILES) { SetLastError(error); return false; }
    }
    std::sort(list.begin(), list.end());
    files.swap(list);
    return true;
}

bool SequenceLibrary::Refresh() {
    started = Clock::now();
    if (timeline.IsPlaying()) return Finish("refresh", false, "Pause playback first");
    Handle folder;
    if (!PinDirectory(directory, folder) || !Scan())
        return Finish("refresh", false, "Cannot list Sequences. Check folder and 256-file limit", GetLastError());
    return Finish("refresh", true, files.empty() ? "No saved timelines yet" : "List refreshed");
}

bool SequenceLibrary::New(bool discard) {
    started = Clock::now();
    if (timeline.IsPlaying()) return Finish("new", false, "Pause playback first");
    if (Dirty() && !discard) return Finish("new", false, "Save or confirm discarding changes");
    if (!timeline.Replace({})) return Finish("new", false, "Cannot clear timeline");
    current.clear();
    original.clear();
    identity = {};
    clean = timeline.Revision();
    return Finish("new", true, "New timeline");
}

bool SequenceLibrary::Read(const Path& path, std::string& data, Identity& id, HANDLE& handle, bool replacing) {
    handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    BY_HANDLE_FILE_INFORMATION info{};
    if (handle == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(handle, &info)) return false;
    if ((info.dwFileAttributes & unsafe) || info.nNumberOfLinks != 1 ||
        (replacing && (info.dwFileAttributes & FILE_ATTRIBUTE_READONLY))) {
        SetLastError(ERROR_ACCESS_DENIED);
        return false;
    }
    if (info.nFileSizeHigh || info.nFileSizeLow > Fcseq::MaxBytes) {
        SetLastError(ERROR_FILE_TOO_LARGE);
        return false;
    }
    id = {info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow};
    data.resize(info.nFileSizeLow);
    DWORD read{};
    if (!ReadFile(handle, data.data(), info.nFileSizeLow, &read, nullptr)) return false;
    if (read != data.size()) { SetLastError(ERROR_READ_FAULT); return false; }
    return true;
}

bool SequenceLibrary::Load(std::string name, bool discard) {
    started = Clock::now();
    if (timeline.IsPlaying()) return Finish("load", false, "Pause playback first");
    if (Dirty() && !discard) return Finish("load", false, "Save or confirm discarding changes");
    if (!Fcseq::SafeName(name)) return Finish("load", false, "Invalid timeline name");
    Handle folder, input;
    std::string bytes, error;
    Identity id;
    if (!PinDirectory(directory, folder) || !Read(directory / (name + ".fcseq"), bytes, id, input.value, false))
        return Finish("load", false, "Cannot read regular file up to 8 MiB", GetLastError());
    Sequence loaded;
    if (!Fcseq::Parse(bytes, loaded, error)) return Finish("load", false, error);
    if (!timeline.Replace(std::move(loaded))) return Finish("load", false, "Cannot switch during playback");
    current.swap(name);
    original.swap(bytes);
    identity = id;
    clean = timeline.Revision();
    return Finish("load", true, "Loaded at 0 seconds");
}

bool SequenceLibrary::Write(std::string name, bool replace) {
    started = Clock::now();
    const char* action = replace ? "save" : "save_as";
    if (timeline.IsPlaying()) return Finish(action, false, "Pause playback first");
    if (!Fcseq::SafeName(name)) return Finish(action, false, "Use 1-40 letters, digits, _ or - and avoid device names");
    std::string bytes;
    if (!Fcseq::Encode(timeline.Document(), bytes)) return Finish(action, false, "Invalid timeline or file too large");
    Handle folder, staged, previous;
    if (!PinDirectory(directory, folder)) return Finish(action, false, "Cannot use Sequences folder", GetLastError());
    if (!replace && (!Scan() || files.size() >= Capacity))
        return Finish(action, false, "Cannot create timeline. Check folder and 256-file limit");

    const Path destination = directory / (name + ".fcseq");
    static std::atomic<unsigned> serial{};
    for (int i = 0; i < 8; ++i) {
        const auto temp = directory / (".stage-" + std::to_string(++serial) + ".tmp");
        staged.value = CreateFileW(temp.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (staged.value != INVALID_HANDLE_VALUE || GetLastError() != ERROR_FILE_EXISTS) break;
    }
    if (staged.value == INVALID_HANDLE_VALUE) return Finish(action, false, "Cannot stage save", GetLastError());
    auto fail = [&](const char* reason, DWORD error) {
        FILE_DISPOSITION_INFO remove{TRUE};
        if (!SetFileInformationByHandle(staged.value, FileDispositionInfo, &remove, sizeof(remove)))
            LOG_WARN("sequence.cleanup source=sequencer outcome=failed error=%lu", GetLastError());
        return Finish(action, false, reason, error);
    };
    DWORD written{};
    if (!WriteFile(staged.value, bytes.data(), DWORD(bytes.size()), &written, nullptr))
        return fail("Write failed", GetLastError());
    if (written != bytes.size()) return fail("Incomplete write", ERROR_WRITE_FAULT);
    if (!FlushFileBuffers(staged.value)) return fail("Flush failed", GetLastError());
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(staged.value, &info)) return fail("Cannot verify staged file", GetLastError());

    // Save As is always create-only. Save requires both the same file identity and
    // the exact bytes that passed validation when loaded or were last published.
    if (replace) {
        std::string disk;
        Identity id;
        if (!Read(destination, disk, id, previous.value, true)) return fail("Cannot verify original. Use Save As", GetLastError());
        if (id != identity || disk != original) return fail("File changed externally. Use Save As or reload", 0);
        // Windows requires delete sharing for a POSIX replace. Hold the exclusive
        // name check through the byte comparison, then retain a write-denying
        // handle across the rename. Fail closed if the file cannot be reopened.
        auto* pinned = ReOpenFile(previous.value, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, 0);
        if (pinned == INVALID_HANDLE_VALUE) return fail("Cannot pin original. Use Save As", GetLastError());
        CloseHandle(previous.value);
        previous.value = pinned;
    }
    if (!Publish(staged.value, destination, replace))
        return fail(replace ? "Atomic save unavailable. Use Save As" : "Name taken or unavailable", GetLastError());
    identity = {info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow};
    original.swap(bytes);
    current.swap(name);
    clean = timeline.Revision();
    if (!replace) {
        files.push_back(current);
        std::sort(files.begin(), files.end());
    }
    return Finish(action, true, "Saved");
}
