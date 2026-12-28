#include "core/features/flight_trace.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace {
const char* EventName(const FlightTrace::Marker& mark) {
    const auto& labels = Flight::topics[unsigned(mark.topic)];
    return mark.event == FlightTrace::Event::Missing ? labels.firstEvent : labels.secondEvent;
}

std::string CsvNumber(std::optional<float> n) {
    return n ? std::format("{}", *n) : "";
}

std::string CsvBlock(std::optional<Flight::Block> b) {
    return b ? std::format("m{:02}_{:02}_{:02}_{:02}", b->area, b->x, b->z, b->variant) : "";
}

std::string CsvPosition(const std::optional<float3>& pos) {
    return pos ? std::format("{},{},{}", pos->x, pos->y, pos->z) : ",,";
}

// Check which observations cover each marker. A press can arrive well after the last camera tick.
void ReviewMarks(const std::vector<FlightTrace::Sample>& samples,
                 const std::vector<FlightTrace::Marker>& markers) {
    constexpr size_t limit = 12;
    for (size_t i = 0; i < std::min(markers.size(), limit); ++i) {
        const auto& mark = markers[i];
        const auto& s = samples[mark.sample];
        const auto first = std::lower_bound(samples.begin(), samples.end(), mark.seconds - .25,
            [](const auto& row, double seconds) { return row.seconds < seconds; });
        unsigned rows{}, observed{}, measured{}, overBudget{};
        double gap{};
        for (auto it = first; it != samples.end() && it->seconds <= mark.seconds + .25; ++it) {
            ++rows;
            const auto& r = it->render;
            if (!r.number || std::abs(r.elapsed - mark.seconds) > .25) continue;
            ++observed;
            gap = std::max(gap, r.gapMs);
            measured += r.probe == Flight::Probe::Ready;
            const auto& memory = r.surface.local;
            overBudget += memory && memory->used > memory->limit;
        }
        LOG_INFO("trace.window source=export mark=%zu event=%s age_ms=%.2f samples=%u paired=%u measured=%u "
            "max_gap_ms=%.2f over_budget=%u actors=%d projection=%d cycle_available=%d play_id=%u",
            i+1, EventName(mark), (mark.seconds - s.seconds) * 1000, rows, observed, measured, gap, overBudget,
            !!s.actors, s.aspect && s.nearPlane, s.flags.day.available, s.flags.timing.run);
    }
    if (markers.size() > limit) LOG_INFO("trace.window source=export suppressed=%zu", markers.size() - limit);
}

// Estimate the interpolation parameter only for a valid A/B interval in a single play.
// This runs on the export worker. No calls to the add-on or to the game.
std::vector<std::optional<float>> CueMix(Flight::Topic topic, const std::vector<FlightTrace::Sample>& samples,
                                        const std::vector<FlightTrace::Marker>& markers) {
    std::vector<std::optional<float>> mix(samples.size());
    std::optional<size_t> first;
    unsigned pairs = 0, rejected = 0, skipped = 0;
    for (const auto& mark : markers) {
        if (mark.topic != topic) continue;
        if (mark.event == FlightTrace::Event::Missing) {
            if (first) ++rejected;
            first = mark.sample;
            continue;
        }
        if (!first) { ++rejected; continue; }
        const auto begin = *first;
        first.reset();
        const auto& a = samples[begin].flags.timing;
        const auto& b = samples[mark.sample].flags.timing;
        if (!a.run || a.run != b.run || !(a.time < b.time) || mix[begin]) { ++rejected; continue; }
        ++pairs;
        for (auto i = begin; i <= mark.sample; ++i) {
            const auto& t = samples[i].flags.timing;
            if (t.run != a.run || !(t.time >= a.time && t.time <= b.time)) { ++skipped; continue; }
            mix[i] = (t.time - a.time) / (b.time - a.time);
        }
    }
    LOG_INFO("trace.cues source=export topic=%s pairs=%u rejected=%u incomplete=%d skipped=%u mode=dry_run",
        Flight::topics[unsigned(topic)].title, pairs, rejected, !!first, skipped);
    return mix;
}

void AppendDiagnostics(std::string& csv, const FlightTrace::Sample& s, unsigned capture,
                       std::optional<float> light, std::optional<float> effect) {
    csv += std::format(",{},{},{},", capture, CsvNumber(s.aspect), CsvNumber(s.nearPlane));
    if (s.actors) csv += std::format("{},{},{}", s.actors->priorityCount, s.actors->nearBudget, s.actors->farBudget);
    else csv += ",,";
    csv += std::format(",{:d},", s.actorReadFailed);
    if (s.flags.day.available) csv += std::format("{:d},{}", s.flags.day.cycling, s.flags.day.step);
    else csv += ",";
    const auto& t = s.flags.timing;
    if (t.run) csv += std::format(",{},{},{},{},{},{},{:d}", t.run, t.time, t.end, CsvNumber(t.position),
        CsvNumber(t.rotation), CsvNumber(t.lens), t.constantSpeed);
    else csv += ",,,,,,,";
    csv += std::format(",{},{}", CsvNumber(light), CsvNumber(effect));
    const auto& r = s.render;
    if (!r.number) { csv.append(18, ','); return; }
    const auto& surface = r.surface;
    csv += std::format(",{},{:.9f},", r.number, r.elapsed);
    if (r.number > 1) csv += std::format("{:.4f}", r.gapMs);
    csv += std::format(",{},{},{}", surface.width, surface.height, surface.format);
    if (surface.local) csv += std::format(",{},{},{}", surface.local->used, surface.local->limit, surface.local->ageMs);
    else csv += ",,,";
    csv += std::format(",{},", Flight::FeedName(surface.link.feed));
    if (surface.link.feed != Flight::Feed::Standard && surface.link.feed != Flight::Feed::Disconnected)
        csv += std::to_string(surface.link.exports);
    csv += std::format(",{}", Flight::ProbeName(r.probe));
    const auto& m = r.stats;
    if (r.probe == Flight::Probe::Ready)
        csv += std::format(",{},{},{},{},{},{}", m.red, m.green, m.blue, m.luma, m.contrast, m.edges);
    else csv += ",,,,,,";
}

std::string WriteCsv(const std::filesystem::path& directory, const std::vector<FlightTrace::Sample>& samples,
                     const std::vector<FlightTrace::Marker>& markers, unsigned capture) {
    ReviewMarks(samples, markers);
    const auto lighting = CueMix(Flight::Topic::Lighting, samples, markers);
    const auto effects = CueMix(Flight::Topic::Effects, samples, markers);
    // Format on the worker before opening a file. Empty numeric fields mean unavailable.
    std::string csv = "sample,elapsed_s,camera_raw_x,camera_raw_y,camera_raw_z,fov_rad,far_plane,"
                      "player_local_x,player_local_y,player_local_z,movement_locked,game_frozen,"
                      "player_frozen,entities_frozen,timeline,recording,replay,interpolating,"
                      "distance_xz_m,distance_3d_m,forward_x,forward_y,forward_z,up_x,up_y,up_z,"
                      "player_block_read,camera_small_tile_estimate,map_status,read_failed,origin_segment,"
                      "marker_id,marker_event,marker_source,marker_elapsed_s,reference_marker,"
                      "camera_delta_m,view_delta_deg,fov_delta_deg,player_distance_delta_m,far_delta,freeze_changed,"
                      "trace_id,aspect,near_plane_m,actor_priority_count,actor_budget_near,actor_budget_far,actor_read_failed,"
                      "cycle_requested,cycle_step_raw,play_id,timeline_s,play_end_s,position_input_s,rotation_input_s,"
                      "fov_input_s,constant_speed,light_mix_probe,effect_mix_probe,present_id,present_elapsed_s,"
                      "present_gap_ms,buffer_w,buffer_h,dxgi_format,local_used_bytes,local_budget_bytes,budget_age_ms,"
                      "igcs_feed,effect_export_mask,center_probe,mean_r,mean_g,mean_b,luma,contrast,edge_mean,"
                      "block_origin_x,block_origin_y,block_origin_z,camera_in_player_block_x,camera_in_player_block_y,"
                      "camera_in_player_block_z,tile_delta_x,tile_delta_z,scenery_mask\r\n";
    for (size_t i = 0; i < samples.size(); ++i) {
        const auto& s = samples[i];
        const auto& f = s.flags;
        csv += std::format("{},{:.9f},{},{},{},{},{:d},{:d},{:d},{:d},{:d},{:d},{:d},{:d},",
            i, s.seconds, CsvPosition(s.camera), CsvNumber(s.fovRadians), CsvNumber(s.farPlane), CsvPosition(s.player),
            f.locked, f.gameFrozen, f.playerFrozen, f.entitiesFrozen, f.timeline, f.recording, f.replay, f.interpolating);
        csv += std::format("{},{},{},{},{},{},{},{:d},{},", CsvNumber(s.horizontal), CsvNumber(s.distance),
            CsvPosition(s.forward), CsvPosition(s.up), CsvBlock(s.playerBlock), CsvBlock(s.cameraTile),
            Flight::StatusName(s.mapStatus), s.readFailed, s.segment ? std::to_string(s.segment) : "");
        std::string ids, events, sources, times;
        for (unsigned j = 0; j < s.marks; ++j) {
            const auto id = s.firstMark + j;
            const auto& mark = markers[id - 1];
            if (j) { ids += '|'; events += '|'; sources += '|'; times += '|'; }
            ids += std::to_string(id);
            events += EventName(mark);
            sources += mark.key ? "key" : "menu";
            times += std::format("{:.9f}", mark.seconds);
        }
        csv += std::format("{},{},{},{},", ids, events, sources, times);
        if (s.reference) {
            const auto d = FlightTrace::Compare(s, samples[markers[s.reference - 1].sample]);
            csv += std::format("{},{},{},{},{},{},{:d}", s.reference, CsvNumber(d.position), CsvNumber(d.angleDegrees),
                CsvNumber(d.fovDegrees), CsvNumber(d.distance), CsvNumber(d.farPlane), d.freezeChanged);
        } else csv += ",,,,,,";
        AppendDiagnostics(csv, s, capture, lighting[i], effects[i]);
        csv += std::format(",{},{},", CsvPosition(s.origin), CsvPosition(s.CameraInPlayerBlock()));
        if (const auto delta = s.CameraTileOffset()) csv += std::format("{},{}", delta->x, delta->z);
        else csv += ',';
        csv += ',';
        if (s.sceneryMask) csv += std::to_string(*s.sceneryMask);
        csv += "\r\n";
    }

    for (int id = 1; id <= 9999; ++id) {
        auto name = std::format("flight-{:04}.csv", id);
        auto path = directory / name;
        HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            DWORD error = GetLastError();
            if (error == ERROR_FILE_EXISTS) continue;
            return std::format("Export failed (Windows error {}).", error);
        }
        DWORD written = 0;
        bool ok = WriteFile(file, csv.data(), static_cast<DWORD>(csv.size()), &written, nullptr)
               && written == csv.size();
        if (!CloseHandle(file) || !ok) return "Write failed. File may be incomplete: " + name;
        return "Saved " + name;
    }
    return "Export failed. All 9999 trace filenames are in use.";
}
}

bool FlightTrace::LoadScenery(const std::filesystem::path& path) {
    std::lock_guard lock(mutex);
    if (capturing || exporting || !samples.empty()) {
        LOG_WARN("scenery.load result=rejected reason=trace_exists");
        return false;
    }
    const auto began = Clock::now();
    const bool success = scenery.Load(path);
    std::error_code error;
    const bool missing = !success && !std::filesystem::exists(path, error) && !error;
    LOG_INFO("scenery.load source=config result=%s pieces=%u boxes=%u limit=128 group=%u mode=preview elapsed_us=%.1f",
        success ? "ok" : missing ? "absent" : "invalid", scenery.Size(), scenery.Boxes(), scenery.Group(),
        std::chrono::duration<double, std::micro>(Clock::now() - began).count());
    return success;
}

bool FlightTrace::Start(bool measureCenter) {
    std::lock_guard lock(mutex);
    if (capturing || exporting) {
        LOG_WARN("trace.reject action=start capturing=%d exporting=%d", capturing.load(), exporting);
        return false;
    }
    try {
        samples.reserve(Capacity);
        markers.reserve(MarkCapacity);
        build = detectBuild ? detectBuild() : Flight::DetectBuild();
    } catch (const std::bad_alloc&) {
        message = "Cannot allocate the trace buffer.";
        LOG_ERROR("trace.reject action=start reason=allocation capacity=%zu", Capacity);
        return false;
    }
    LOG_INFO("trace.start source=menu capacity=%zu bytes=%zu replaced=%zu clock=steady mark_capacity=%zu map_build=%s",
        Capacity, Capacity * sizeof(Sample) + MarkCapacity * sizeof(Marker), samples.size(), MarkCapacity,
        build == Flight::Build::Ww2720 ? "Ww2720" : "unsupported");
    samples.clear();
    markers.clear();
    summary = {};
    scenery.Reset();
    summary.sceneryPieces = scenery.Size();
    summary.sceneryGroup = scenery.Group();
    measure = measureCenter;
    second.fill(false);
    latestRender = latestMeasurement = {};
    nextMeasure = lastPresent = {};
    renderDrops = 0;
    if (!++captureId) ++captureId;
    LOG_INFO("trace.scene source=menu id=%u topic=%s center=%d period_ms=100 budget_period_ms=500 columns=87",
        captureId.load(), Flight::topics[unsigned(topic)].title, measure);
    previousDrops = reference = 0;
    pinned = false;
    message.clear();
    dropped = 0;
    missingCamera = missingPlayer = missingLens = 0;
    maxGap = 0;
    clockWarning = false;
    capturing = true;
    return true;
}

void FlightTrace::Stop(const char* reason) {
    std::lock_guard lock(mutex);
    if (capturing) Finish(reason);
}

void FlightTrace::Finish(const char* reason) {
    capturing = false;
    const double seconds = samples.empty() ? 0 : samples.back().seconds;
    LOG_INFO("trace.stop reason=%s samples=%zu capacity=%zu dropped=%zu missing_camera=%zu missing_player=%zu "
        "missing_lens=%zu elapsed_s=%.3f rate_hz=%.2f max_gap_ms=%.2f", reason, samples.size(), Capacity,
        dropped.load(), missingCamera, missingPlayer, missingLens, seconds,
        seconds > 0 ? (samples.size() - 1) / seconds : 0, maxGap * 1000);
    LOG_INFO("trace.visibility marks=%zu rejected=%zu peak_xz_m=%.2f peak_3d_m=%.2f no_distance=%zu no_basis=%zu "
        "read_failures=%zu estimated=%zu block_changes=%zu tile_changes=%zu segments=%zu transitions=%zu "
        "suppressed=%zu mean_us=%.2f max_us=%.2f", markers.size(), summary.rejected,
        summary.peakHorizontal.value_or(-1), summary.peakDistance.value_or(-1), summary.missingDistance,
        summary.missingBasis, summary.readFailures, summary.estimates, summary.blocks, summary.tiles, summary.segments,
        summary.transitions, summary.suppressed, samples.empty() ? 0. : summary.totalUs / samples.size(), summary.maxUs);
    LOG_INFO("trace.map source=stop id=%u haligtree=%zu field=%zu separate_tiles=%zu outside_grid=%zu "
        "max_abs_dx=%d max_abs_dz=%d residency=unknown", captureId.load(), summary.haligtree, summary.estimates,
        summary.separateTiles, summary.outsideGrid, summary.maxTileX, summary.maxTileZ);
    if (scenery.Size()) LOG_INFO("scenery.stop id=%u mode=preview group=%u hits=%u unavailable=%u union=%u "
        "changes=%u suppressed=%u dropped=%zu writes=0", captureId.load(), scenery.Group(), summary.sceneryHits,
        summary.sceneryMissing, summary.sceneryUnion, summary.sceneryChanges,
        summary.sceneryChanges > 12 ? summary.sceneryChanges - 12 : 0, dropped.load());
    LOG_INFO("trace.context id=%u actors=%zu actor_invalid=%zu count_changes=%zu valid_projection=%zu "
        "cycle_samples=%zu cycle_changes=%zu timeline_samples=%zu", captureId.load(), summary.actors,
        summary.actorFailures, summary.actorChanges, summary.projection, summary.daySamples, summary.cycleChanges, summary.timed);
    LOG_INFO("trace.present id=%u presents=%u paired=%u repeats=%u dropped=%u over_50ms=%u max_gap_ms=%.2f "
        "budget_samples=%u last_feed=%s feed_changes=%u", captureId.load(), summary.presents, summary.paired,
        summary.repeats, renderDrops.load(), summary.slow, summary.maxPresentGap, summary.budgetSamples,
        summary.paired ? Flight::FeedName(latestRender.surface.link.feed) : "unavailable", summary.feedChanges);
    LOG_INFO("trace.center id=%u enabled=%d requested=%u measured=%u failed=%u unsupported=%u pending=%u "
        "mean_cpu_us=%.2f max_cpu_us=%.2f", captureId.load(), measure, summary.requested, summary.measured,
        summary.failed, summary.unsupported, summary.requested - summary.measured - summary.failed - summary.unsupported,
        summary.measured ? summary.probeTotalUs / summary.measured : 0., summary.probeMaxUs);
}

Flight::Ticket FlightTrace::Present(unsigned capture, const Flight::Surface& surface, Clock::time_point now) {
    if (!capture || !capturing) return {};
    std::unique_lock lock(mutex, std::try_to_lock);
    if (!lock) { ++renderDrops; return {}; }
    if (!capturing || capture != captureId || samples.empty() || !surface.width || !surface.height) return {};
    auto& sample = samples.back();
    const double elapsed = std::chrono::duration<double>(now - start).count();
    if (elapsed < sample.seconds || now < lastPresent) { ++renderDrops; return {}; }
    const double gap = summary.presents ? std::chrono::duration<double, std::milli>(now - lastPresent).count() : 0;
    lastPresent = now;
    summary.maxPresentGap = std::max(summary.maxPresentGap, gap);
    summary.slow += gap > 50;
    ++summary.presents;
    auto& r = sample.render;
    if (r.number) { ++summary.repeats; return {}; } // Keep the first presentation for this update.
    if (latestRender.number && latestRender.surface.link.feed != surface.link.feed) ++summary.feedChanges;
    if (!summary.paired || (latestRender.surface.link.feed != surface.link.feed && summary.feedChanges <= 8))
        LOG_INFO("trace.surface id=%u source=present width=%u height=%u format=%u budget=%d feed=%s mask=%u",
            capture, surface.width, surface.height, surface.format, !!surface.local,
            Flight::FeedName(surface.link.feed), surface.link.exports);
    ++summary.paired;
    summary.budgetSamples += !!surface.local;
    r = {surface, summary.presents, elapsed, gap, measure ? Flight::Probe::Waiting : Flight::Probe::Off};
    if (measure && now >= nextMeasure) {
        r.probe = Flight::Probe::Pending;
        ++summary.requested;
        nextMeasure = now + std::chrono::milliseconds(100);
    }
    latestRender = r;
    if (r.probe != Flight::Probe::Pending) return {};
    return {capture, unsigned(samples.size() - 1), r.number};
}

void FlightTrace::Complete(Flight::Ticket ticket, Flight::Probe status, Flight::Statistics stats, double cpuUs) {
    if (!ticket || !capturing) return;
    std::unique_lock lock(mutex, std::try_to_lock);
    if (!lock) { ++renderDrops; return; }
    // A readback may finish after a new capture has reused this row. Verify
    // both the recording and the original Present before attaching its colors.
    if (!capturing || ticket.capture != captureId || ticket.sample >= samples.size()) return;
    auto& r = samples[ticket.sample].render;
    if (r.number != ticket.present || r.probe != Flight::Probe::Pending) return;
    if (status == Flight::Probe::Ready) {
        ++summary.measured;
        r.stats = stats;
        summary.probeTotalUs += cpuUs;
        summary.probeMaxUs = std::max(summary.probeMaxUs, cpuUs);
    } else if (status == Flight::Probe::Unsupported) ++summary.unsupported;
    else { status = Flight::Probe::Failed; ++summary.failed; }
    r.probe = status;
    if (latestRender.number == r.number) latestRender = r;
    if (latestMeasurement.number < r.number) latestMeasurement = r;
}

void FlightTrace::Record(const GameData::Camera* camera, const GameData::ChrIns* player,
                         Flags flags, Clock::time_point now, uintptr_t worldPointer) {
    if (!capturing) return;
    const auto began = Clock::now();
    std::unique_lock lock(mutex, std::try_to_lock);
    if (!lock) {
        ++dropped;
        return;
    }
    if (!capturing) return;

    if (samples.empty()) start = now;
    const double elapsed = std::chrono::duration<double>(now - start).count();
    if (!samples.empty()) {
        const double gap = elapsed - samples.back().seconds;
        if (gap < 0) {
            ++dropped;
            if (!clockWarning) LOG_WARN("trace.clock reason=nonmonotonic action=drop");
            clockWarning = true;
            return;
        }
        maxGap = std::max(maxGap, gap);
    }
    Sample& s = samples.emplace_back(Sample{Flight::Observe(build, camera, player, worldPointer)});
    s.seconds = elapsed;
    s.flags = flags;
    s.reference = reference;
    TrackSample(s);
    const double us = std::chrono::duration<double, std::micro>(Clock::now() - began).count();
    summary.totalUs += us;
    summary.maxUs = std::max(summary.maxUs, us);
    if (samples.size() == Capacity) Finish("capacity");
}

void FlightTrace::TrackSample(Sample& s) {
    if (!s.camera) ++missingCamera;
    if (!s.player) ++missingPlayer;
    if (!s.fovRadians || !s.farPlane) ++missingLens;
    if (!s.forward) ++summary.missingBasis;
    if (s.readFailed) ++summary.readFailures;
    summary.haligtree += s.mapStatus == Flight::MapStatus::Haligtree;
    summary.outsideGrid += s.mapStatus == Flight::MapStatus::OutsideGrid;
    if (const auto delta = s.CameraTileOffset()) {
        ++summary.estimates;
        summary.separateTiles += delta->x != 0 || delta->z != 0;
        summary.maxTileX = std::max(summary.maxTileX, std::abs(delta->x));
        summary.maxTileZ = std::max(summary.maxTileZ, std::abs(delta->z));
    }
    if (s.distance) {
        summary.peakDistance = std::max(summary.peakDistance.value_or(0), *s.distance);
        summary.peakHorizontal = std::max(summary.peakHorizontal.value_or(0), *s.horizontal);
    } else ++summary.missingDistance;
    const auto* prev = samples.size() > 1 ? &samples[samples.size() - 2] : nullptr;
    summary.actors += s.actors.has_value();
    summary.actorFailures += s.actorReadFailed;
    summary.projection += s.nearPlane && s.aspect;
    summary.actorChanges += prev && prev->actors && s.actors && prev->actors->priorityCount != s.actors->priorityCount;
    summary.daySamples += s.flags.day.available;
    summary.cycleChanges += prev && prev->flags.day.available && s.flags.day.available &&
        (prev->flags.day.cycling != s.flags.day.cycling || prev->flags.day.step != s.flags.day.step);
    summary.timed += s.flags.timing.run != 0;
    const auto changes = dropped.load();
    const bool blockChange = prev && prev->playerBlock && s.playerBlock && prev->playerBlock != s.playerBlock;
    const bool tileChange = prev && prev->cameraTile && s.cameraTile && prev->cameraTile != s.cameraTile;
    summary.blocks += blockChange;
    summary.tiles += tileChange;
    bool discontinuity = false;
    if (s.origin) {
        // A segment is deliberately conservative. Never carry a raw position comparison through
        // missing observations, a player block transition or a changed local-to-Havok translation.
        if (!prev || !prev->segment || blockChange || previousDrops != changes ||
            (*s.origin - segmentOrigin).lengthSquared() > 1.f) {
            discontinuity = prev != nullptr;
            ++summary.segments;
            segmentOrigin = *s.origin;
        }
        s.segment = static_cast<unsigned>(summary.segments);
    }
    if (scenery.Size()) {
        s.sceneryMask = scenery.Update(s, s.segment, s.seconds);
        summary.sceneryMissing += !s.sceneryMask;
        summary.sceneryUnion |= s.sceneryMask.value_or(0);
        summary.sceneryHits += s.sceneryMask.value_or(0) != 0;
        if ((!prev || prev->sceneryMask != s.sceneryMask) && ++summary.sceneryChanges <= 12)
            LOG_INFO("scenery.change source=trace sample=%zu segment=%u available=%d mask=%u group=%u mode=preview",
                samples.size() - 1, s.segment, !!s.sceneryMask, s.sceneryMask.value_or(0), scenery.Group());
    }
    previousDrops = changes;
    if (!prev || discontinuity || tileChange || blockChange || prev->mapStatus != s.mapStatus ||
        prev->readFailed != s.readFailed || bool(prev->distance) != bool(s.distance) ||
        bool(prev->forward) != bool(s.forward)) {
        if (++summary.transitions <= 12) {
            LOG_INFO("trace.observation sample=%zu status=%s read_failed=%d basis=%d distance=%d block_change=%d "
                "tile_change=%d segment=%u discontinuity=%d", samples.size() - 1, Flight::StatusName(s.mapStatus),
                s.readFailed, !!s.forward, !!s.distance, blockChange, tileChange, s.segment, discontinuity);
        } else ++summary.suppressed;
    }
}

void FlightTrace::SelectTopic(Flight::Topic selected) {
    std::lock_guard lock(mutex);
    if (selected >= Flight::Topic::Count || selected == topic) return;
    topic = selected;
    LOG_INFO("trace.topic source=menu topic=%s active=%d", Flight::topics[unsigned(topic)].title, capturing.load());
}

bool FlightTrace::Mark(Event event, Clock::time_point now) {
    const bool key = event == Event::Toggle;
    const char* source = key ? "key" : "menu";
    if (!capturing) {
        LOG_WARN("trace.mark source=%s outcome=ignored reason=inactive", source);
        return false;
    }
    std::lock_guard lock(mutex);
    if (!capturing || samples.empty() || markers.size() == MarkCapacity) {
        const char* reason = !capturing ? "inactive" : samples.empty() ? "no_sample" : "capacity";
        ++summary.rejected;
        LOG_WARN("trace.mark source=%s outcome=ignored reason=%s capacity=%zu", source, reason, MarkCapacity);
        return false;
    }
    auto& next = second[unsigned(topic)];
    if (key) event = next ? Event::Returned : Event::Missing;
    next = event == Event::Missing;
    auto& s = samples.back();
    const double seconds = std::max({s.seconds, std::chrono::duration<double>(now - start).count(),
                                     markers.empty() ? 0. : markers.back().seconds});
    markers.push_back({samples.size() - 1, seconds, event, key, topic});
    const auto id = static_cast<unsigned>(markers.size());
    if (!s.marks) s.firstMark = id;
    ++s.marks;
    if (!pinned) reference = id;
    LOG_INFO("trace.mark source=%s outcome=accepted id=%u event=%s sample=%zu sample_age_ms=%.2f reference=%u",
        source, id, EventName(markers.back()), samples.size() - 1, 1000 * (seconds - s.seconds), reference);
    return true;
}

void FlightTrace::PinReference(bool pin) {
    std::lock_guard lock(mutex);
    if (!capturing || markers.empty() || pin == pinned) return;
    pinned = pin;
    if (!pin) reference = static_cast<unsigned>(markers.size());
    LOG_INFO("trace.reference source=menu pinned=%d id=%u", pinned, reference);
}

FlightTrace::Comparison FlightTrace::Compare(const Sample& current, const Sample& ref) {
    Comparison result{};
    if (current.segment && current.segment == ref.segment && current.camera && ref.camera)
        result.position = (*current.camera - *ref.camera).length();
    constexpr float degrees = 57.29577951308232f;
    if (current.forward && current.up && ref.forward && ref.up) {
        // The chord between rotation matrices includes roll, even when both forward vectors agree.
        const auto right = float3::cross(*current.up, *current.forward);
        const auto refRight = float3::cross(*ref.up, *ref.forward);
        const auto sum = (right - refRight).lengthSquared() + (*current.forward - *ref.forward).lengthSquared()
                       + (*current.up - *ref.up).lengthSquared();
        result.angleDegrees = 2 * degrees * std::asin(std::min(1.f, std::sqrt(sum / 8)));
    }
    if (current.fovRadians && ref.fovRadians) result.fovDegrees = (*current.fovRadians - *ref.fovRadians) * degrees;
    if (current.distance && ref.distance) result.distance = *current.distance - *ref.distance;
    if (current.farPlane && ref.farPlane) result.farPlane = *current.farPlane - *ref.farPlane;
    const auto& a = current.flags;
    const auto& b = ref.flags;
    result.freezeChanged = a.gameFrozen != b.gameFrozen || a.playerFrozen != b.playerFrozen ||
                           a.entitiesFrozen != b.entitiesFrozen;
    return result;
}

FlightTrace::Snapshot FlightTrace::GetSnapshot() const {
    std::lock_guard lock(mutex);
    Snapshot view{ capturing.load(), exporting, samples.size(), dropped.load(),
             samples.empty() ? Sample{} : samples.back(), message };
    view.summary = summary;
    view.topic = topic;
    view.second = second[unsigned(topic)];
    view.measure = measure;
    view.latestRender = latestRender;
    view.latestMeasurement = latestMeasurement;
    view.build = build;
    view.marks = markers.size();
    if (reference) {
        view.lastMark = markers.back();
        view.reference = reference;
        view.pinned = pinned;
        view.markedView = samples[markers[reference - 1].sample];
        view.change = Compare(view.last, view.markedView);
    }
    return view;
}

bool FlightTrace::RequestExport() {
    std::lock_guard lock(mutex);
    if (capturing || exporting || samples.empty()) {
        LOG_WARN("trace.reject action=export capturing=%d exporting=%d samples=%zu",
            capturing.load(), exporting, samples.size());
        return false;
    }
    LOG_INFO("trace.export source=menu status=queued samples=%zu", samples.size());
    message.clear();
    exporting = true;
    exportRequested = true;
    return true;
}

void FlightTrace::ExportPending(const std::filesystem::path& directory) {
    if (!exportRequested.exchange(false)) return;
    const auto began = Clock::now();
    // Only stopped traces can be queued. Start() keeps the buffer immutable until completion.
    std::string result;
    try {
        result = WriteCsv(directory, samples, markers, captureId.load());
    } catch (const std::exception&) {
        result = "Export failed. Check free memory and the config directory.";
    }
    Logger::Log(result.starts_with("Saved ") ? "INFO" : "ERROR",
        "trace.export samples=%zu duration_ms=%.2f result=%s", samples.size(),
        std::chrono::duration<double, std::milli>(Clock::now() - began).count(), result.c_str());
    std::lock_guard lock(mutex);
    message = std::move(result);
    exporting = false;
}
