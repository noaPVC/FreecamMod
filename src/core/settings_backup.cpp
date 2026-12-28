#include "core/settings_backup.h"

namespace {
using Values = std::array<uint8_t, 3>;
constexpr uint8_t limits[] = {2, 3, 3};
constexpr const char* names[] = {"hud", "aa", "motion_blur"};

// Even after a valid backup the game may have replaced a menu object. Access only
// the current update's fields, and never retry a write through a cached pointer.
bool ReadOption(const uint8_t* field, uint8_t& value) {
    __try {
        value = *field;
        return true;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return false;
    }
}

bool ChangeOption(uint8_t* field, uint8_t expected, uint8_t value) {
    __try {
        if (*field != expected) return false;
        *field = value;
        return true;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return false;
    }
}

uint8_t Mask(const Values& values) {
    return (values[0] ? 1 : 0) | (values[1] ? 2 : 0) | (values[2] ? 4 : 0);
}

// Fixed format: magic/version, presence mask, original values and their complements.
using Record = std::array<uint8_t, 12>;
Record Encode(const Values& values) {
    Record record{'F','C','0','2', Mask(values), values[0], values[1], values[2]};
    for (size_t i = 4; i < 8; ++i) record[i + 4] = static_cast<uint8_t>(~record[i]);
    return record;
}
}

void SettingsBackup::Initialize(const std::filesystem::path& directory) {
    if (directory.empty()) return;
    path = directory / "option_data.v2.bak";
    temp = directory / "option_data.v2.bak.tmp";
    if (GetFileAttributesW((directory / "option_data.bak").c_str()) != INVALID_FILE_ATTRIBUTES) {
        LOG_WARN("settings.legacy action=preserved reason=ambiguous_mask check_game_settings=1");
    }

    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        available = error == ERROR_FILE_NOT_FOUND;
        if (!available) LOG_ERROR("settings.read error=%lu suppression=disabled", error);
        return;
    }

    Record record{};
    LARGE_INTEGER size{};
    DWORD read = 0;
    bool valid = GetFileSizeEx(file, &size) && size.QuadPart == record.size() &&
        ReadFile(file, record.data(), sizeof(record), &read, nullptr) && read == record.size();
    CloseHandle(file);
    const Values values{record[5], record[6], record[7]};
    for (size_t i = 0; i < values.size(); ++i) valid &= values[i] <= limits[i];
    if (!valid || Encode(values) != record) {
        LOG_ERROR("settings.read reason=invalid_record action=preserved suppression=disabled");
        return;
    }
    available = true;
    disk = saved = values;
    work = Mask(saved);
    LOG_INFO("settings.read pending_mask=%u", work);
}

SettingsBackup::Result SettingsBackup::Store(const Values& values) const {
    const auto start = Clock::now();
    const auto elapsed = [&] { return std::chrono::duration<double, std::milli>(Clock::now() - start).count(); };
    const auto failed = [&](const char* stage, DWORD error, bool replace = false, bool permanent = false) {
        const bool retry = !permanent && (error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION ||
                                          (replace && error == ERROR_ACCESS_DENIED));
        LOG_ERROR("settings.backup stage=%s error=%lu suppression=skipped transient=%d mask=%u ms=%.3f",
                  stage, error, retry, Mask(values), elapsed());
        return retry ? Result::Transient : Result::Permanent;
    };
    const auto protectedFile = [](const std::filesystem::path& name) {
        const DWORD attr = GetFileAttributesW(name.c_str());
        return attr != INVALID_FILE_ATTRIBUTES &&
            (attr & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
    };
    if (protectedFile(temp)) return failed("open", ERROR_ACCESS_DENIED, false, true);
    if (protectedFile(path)) return failed("replace", ERROR_ACCESS_DENIED, true, true);

    const auto record = Encode(values);
    HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return failed("open", GetLastError());

    Result result = Result::Committed;
    DWORD written = 0;
    if (!WriteFile(file, record.data(), sizeof(record), &written, nullptr)) result = failed("write", GetLastError());
    else if (written != record.size()) result = failed("write", ERROR_WRITE_FAULT);
    else if (!FlushFileBuffers(file)) result = failed("flush", GetLastError());
    if (!CloseHandle(file)) result = failed("close", GetLastError());
    if (result == Result::Committed &&
        !MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const DWORD error = GetLastError();
        result = failed("replace", error, true, protectedFile(path));
    }
    if (result != Result::Committed) {
        if (!DeleteFileW(temp.c_str())) LOG_WARN("settings.backup stage=discard_temp error=%lu", GetLastError());
        return result;
    }
    LOG_INFO("settings.backup outcome=committed mask=%u ms=%.3f", Mask(values), elapsed());
    return result;
}

void SettingsBackup::EndRetry(const char* outcome) {
    // Missing objects must not revive an expired suppression later. Pending
    // restorations, however, still own their original values on disk.
    const unsigned unavailable = work & requested & ~Mask(saved);
    LOG_INFO("settings.contention outcome=%s attempts=%u pending=%u unavailable=%u cleanup=%d elapsed_ms=%.3f",
        outcome, attempts, Mask(pending), unavailable, saved != disk,
        std::chrono::duration<double, std::milli>(Clock::now() - retryStart).count());
    work &= ~unavailable;
    waiting &= work;
    delay = attempts = retryMask = 0;
    pending = {};
}

void SettingsBackup::Schedule() {
    constexpr unsigned delays[] = {2, 4, 8, 16};
    if (attempts >= std::size(delays)) {
        // A new option can arrive while the final write is in flight. Only the
        // bits which shared the expired retry budget should be abandoned.
        Values fresh{};
        for (size_t i = 0; i < pending.size(); ++i) {
            if (!(retryMask & (1u << i))) {
                fresh[i] = pending[i];
                pending[i] = 0;
            }
        }
        EndRetry("exhausted");
        if (!Mask(fresh)) return;
        pending = fresh;
        LOG_INFO("settings.contention outcome=new_request pending=%u", Mask(fresh));
    }
    if (!attempts) retryStart = Clock::now();
    retryMask |= Mask(pending);
    delay = delays[attempts];
    LOG_WARN("settings.contention outcome=scheduled attempt=%u limit=%zu delay_updates=%u pending=%u cleanup=%d",
        attempts + 1, std::size(delays), delay, Mask(pending), saved != disk);
}

void SettingsBackup::Pump() {
    // The atomic state publishes only immutable values and the result, never game pointers.
    if (job.load() != Job::Queued) return;
    auto queued = Job::Queued;
    if (!job.compare_exchange_strong(queued, Job::Writing)) return;
    jobResult = Store(jobValues);
    job.store(Job::Complete);
}

void SettingsBackup::Request(bool hideHud, bool disableAA, bool disableBlur) {
    if (!available) return;
    const unsigned desired = (hideHud ? 1 : 0) | (disableAA ? 2 : 0) | (disableBlur ? 4 : 0);
    if (const unsigned removed = Mask(pending) & ~desired) {
        for (size_t i = 0; i < pending.size(); ++i)
            if (removed & (1u << i)) pending[i] = 0;
        retryMask &= ~removed;
        LOG_INFO("settings.contention outcome=cancelled reason=request mask=%u", removed);
        // A running replace is allowed to finish. Update reconciles its result against current intent.
        auto queued = Job::Queued;
        if (job.compare_exchange_strong(queued, Job::Idle)) {
            if (attempts) --attempts; // A cancelled queue entry never reached the filesystem.
            delay = 1;
        }
        if (!Mask(pending) && saved == disk && job.load() == Job::Idle) EndRetry("cancelled");
    }
    requested = desired;
    work = (requested | Mask(saved)) & ~Mask(pending);
    waiting &= work;
    checkCleanup = saved != disk;
}

void SettingsBackup::Update(GameData::OptionData* options, GameData::Window* window) {
    if (!HasWork()) return;
    uint8_t* live[] = { options ? &options->HUD : nullptr, window ? &window->AA : nullptr,
                        window ? &window->motionBlur : nullptr };
    const auto state = job.load();
    const bool completed = state == Job::Complete;
    const bool busy = state == Job::Writing || state == Job::Queued;
    if (completed) {
        if (jobResult == Result::Committed) disk = jobValues;
        job.store(Job::Idle);
    }
    const bool cleanupRequested = checkCleanup;
    checkCleanup = false;
    const auto before = saved;

    // Apply fresh requests and retire restored bits immediately, independently of any file operation.
    for (size_t i = 0; i < saved.size(); ++i) {
        const unsigned bit = 1u << i;
        if (!(work & bit)) continue;
        if (!live[i]) {
            if (!(waiting & bit)) LOG_WARN("settings.wait option=%s reason=unavailable", names[i]);
            waiting |= bit;
            continue;
        }
        if (waiting & bit) LOG_INFO("settings.retry option=%s available=1", names[i]);
        waiting &= ~bit;
        work &= ~bit;
        uint8_t value{};
        if (!ReadOption(live[i], value)) {
            LOG_WARN("settings.skip option=%s reason=invalid_field", names[i]);
        } else if (value > limits[i]) {
            LOG_WARN("settings.skip option=%s reason=unknown_value", names[i]);
        } else if (saved[i] && value && value != saved[i]) {
            LOG_WARN("settings.recover option=%s outcome=external_change_preserved", names[i]);
            saved[i] = 0;
        } else if (requested & bit) {
            if (value) pending[i] = value;
        } else if (saved[i]) {
            if (!value && !ChangeOption(live[i], 0, saved[i])) {
                LOG_WARN("settings.recover option=%s outcome=changed_or_unavailable action=retain", names[i]);
                continue;
            }
            LOG_INFO("settings.recover option=%s outcome=%s", names[i], value ? "already_equal" : "restored");
            saved[i] = 0;
        }
    }
    if (busy) return;
    // Waiting for a different object must not restart an exhausted/permanent cleanup.
    if (!completed && !delay && !cleanupRequested && before == saved && !Mask(pending)) return;

    // Recheck every pending option before submitting a snapshot AND after the durable replace.
    // The worker never writes a setting. A missing pointer cannot consume another option's bit.
    bool cancelled = false;
    const auto reconcile = [&] {
        Values next = saved;
        for (size_t i = 0; i < pending.size(); ++i) {
            if (!pending[i] || !live[i]) continue;
            uint8_t current{};
            if (!ReadOption(live[i], current)) {
                LOG_WARN("settings.contention outcome=cancelled option=%s reason=invalid_field", names[i]);
                pending[i] = 0;
                cancelled = true;
            } else if (!(requested & (1u << i)) || current != pending[i]) {
                LOG_WARN("settings.contention outcome=cancelled option=%s reason=live_changed", names[i]);
                pending[i] = 0;
                cancelled = true;
            } else if (disk[i] == pending[i]) {
                if (ChangeOption(live[i], pending[i], 0)) {
                    saved[i] = next[i] = pending[i];
                    LOG_INFO("settings.suppress option=%s", names[i]);
                } else {
                    cancelled = true;
                    LOG_WARN("settings.skip option=%s reason=changed_or_unavailable", names[i]);
                }
                pending[i] = 0;
            } else next[i] = pending[i];
        }
        return next;
    };
    const Values next = reconcile();
    const bool awaitingSuppression = (completed || delay) && (work & requested & ~Mask(saved));
    if (!Mask(pending) && saved == disk && !awaitingSuppression) {
        if (completed || delay) EndRetry(cancelled ? "cancelled" : "success");
        return;
    }

    if (completed) {
        if (jobResult == Result::Committed && saved != disk) {
            // The request or live value changed during a successful write. Retire that
            // snapshot even on the last retry, without applying it to the game.
            LOG_INFO("settings.contention outcome=reconcile reason=superseded mask=%u", Mask(saved));
            jobValues = saved;
            job.store(Job::Queued);
        } else if (jobResult == Result::Permanent) EndRetry("permanent");
        else Schedule();
        return;
    }
    if (delay) {
        if (--delay) return;
        ++attempts;
        retryMask |= Mask(pending);
        if (next == disk) {
            LOG_WARN("settings.contention outcome=deferred reason=unavailable attempt=%u pending=%u", attempts, Mask(pending));
            Schedule();
            return;
        }
        jobValues = next;
        job.store(Job::Queued);
        return;
    }

    // Preserve the original first-attempt behavior. Only retries go through the worker.
    const auto result = Store(next);
    if (result == Result::Committed) {
        disk = next;
        reconcile();
        if (saved != disk) Schedule();
    } else if (result == Result::Transient) Schedule();
    else pending = {};
}

void SettingsBackup::Shutdown() {
    // Explicit unload on the mod worker after the hooks stop. No pumping or waiting under loader lock.
    const auto state = job.load();
    if (state == Job::Writing) return;
    if (state == Job::Complete && jobResult == Result::Committed) disk = jobValues;
    job.store(Job::Idle);
    if (delay || state != Job::Idle) {
        EndRetry("shutdown");
        if (saved != disk && !(state == Job::Complete && jobResult == Result::Permanent) &&
            Store(saved) == Result::Committed) disk = saved;
    }
    work = waiting = 0;
    available = checkCleanup = false;
}
