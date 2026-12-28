#include <chrono>
#include <filesystem>
#include <fstream>
#include <format>
#include <limits>
#include <stdexcept>
#include <thread>

#include "core/config/config.h"
#include "core/free_camera.h"
#include "core/game_data_manager.h"
#include "core/timeline/timeline.h"
#include "gui/overlay.h"
#include "gui/notification_popup.h"
#include "gui/visibility_controls.h"
#include "imgui_internal.h"

// No overlay, input hook installation, game initialization, pattern scanning or live process data.
bool Overlay::IsInitialized() { return false; }

namespace {
namespace fs = std::filesystem;
using namespace std::chrono_literals;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

std::string Read(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    CHECK(input.is_open());
    return {std::istreambuf_iterator<char>(input), {}};
}

void CheckLog(const fs::path& dir, std::initializer_list<const char*> expected) {
    Logger::Drain();
    const auto text = Read(dir / "log.txt");
    for (auto event : expected) {
        if (text.find(event) == std::string::npos) throw std::runtime_error(event);
    }
    CHECK(text.find(dir.string()) == std::string::npos);
}

struct CameraRig {
    FreeCamera camera;
    GameData::Camera pose{}, player{};
    GameData::GameRend rend{};
    CameraRig() {
        player.fov = 1.0f;
        pose.renderDistance = 400;
        rend.csDebugCam = &pose;
        rend.csPersCam1 = &player;
        camera.Toggle(&rend);
    }
    void Tick(bool timeline = false) { camera.Update(&rend, 1.0f / 60, timeline); }
    void Move() {
        camera.AddVelocity({1, 1, 1});
        camera.SetIsSprinting(true);
        camera.SetMouseDelta({25, -10});
        camera.SetGamepadDelta({0.7f, 0.3f});
        camera.AddRollVelocity(1);
        camera.AddZoomVelocity(1);
    }
};

void MovementLock(const fs::path& dir) {
    CameraRig rig;
    auto& camera = rig.camera;
    for (auto* var : IConVar::allConVars)
        if (std::string_view(var->GetName()) == "smooth_camera_rotation") var->SetValueFromString("true");
    camera.UpdateMovementLockKey(true, true);
    camera.UpdateMovementLockKey(true, false);
    CHECK(!camera.IsMovementLocked());
    camera.UpdateMovementLockKey(false, false);
    rig.Move();
    rig.Tick();
    auto held = rig.pose;
    CHECK(held.fov != 1 && held.matrix.c3.x != 0 && held.matrix.c0.y != 0);
    const float speed = camera.GetSpeed();
    auto mode = rig.rend.freeCameraMode;
    camera.UpdateMovementLockKey(true, false);
    camera.UpdateMovementLockKey(true, false);
    CHECK(camera.IsMovementLocked());
    auto& trace = camera.GetFlightTrace();
    CHECK(trace.Start());
    for (int i = 0; i < 10; ++i) {
        rig.Move();
        camera.AddSpeed(3);
        rig.Tick();
        CHECK(rig.pose.matrix == held.matrix && rig.pose.fov == held.fov && camera.GetSpeed() == speed);
    }
    CHECK(rig.rend.freeCameraMode == mode && trace.GetSnapshot().last.flags.gameFrozen);
    camera.StepFrames();
    rig.Tick();
    CHECK(!trace.GetSnapshot().last.flags.gameFrozen);
    rig.Tick();
    CHECK(trace.GetSnapshot().last.flags.gameFrozen);
    camera.SetMovementLocked(false, "menu");
    rig.Move();
    rig.Tick();
    rig.Tick();
    CHECK(held.matrix == rig.pose.matrix && rig.pose.fov == held.fov);
    rig.Move();
    rig.Tick();
    CHECK(rig.pose.matrix != held.matrix && rig.pose.fov != held.fov);
    camera.SetMovementLocked(true);
    rig.Tick();
    camera.Toggle(&rig.rend);
    CHECK(!camera.IsMovementLocked() && !trace.IsCapturing() && trace.GetSnapshot().count > 0);
    camera.SetMovementLocked(true);
    CHECK(!camera.IsMovementLocked());
    camera.Toggle(&rig.rend);
    CHECK(!camera.IsMovementLocked());
    CheckLog(dir, {"lock.request source=key", "lock.request source=menu", "lock.apply enabled=1 cleared_inertia=1",
                   "trace.stop reason=freecam_off", "freecam.stop lock_reset=1"});
}

void MixedRotation() {
    // Independent Y-X-Z reference for yaw .7, pitch .45 and roll .65 radians.
    const auto q = EulerAngles(0.7f, 0.45f, 0.65f).toQuaternion();
    CHECK(std::abs(q.x - 0.30533915f) < 1e-5f && std::abs(q.y - 0.24983602f) < 1e-5f);
    CHECK(std::abs(q.z - 0.21989163f) < 1e-5f && std::abs(q.w - 0.89218700f) < 1e-5f);
    for (auto e : {EulerAngles(0.7f, 0.45f, 0.65f), EulerAngles(-1.3f, -0.8f, 2.2f),
                   EulerAngles(2.4f, 1.3f, -1.6f)}) {
        const auto actual = e.toQuaternion().toEuler();
        CHECK(std::abs(actual.yaw - e.yaw) < 1e-5f && std::abs(actual.pitch - e.pitch) < 1e-5f
              && std::abs(actual.roll - e.roll) < 1e-5f);
    }
}

void LockedPlayback(const fs::path& dir) {
    CameraRig rig;
    auto& camera = rig.camera;
    auto& recorder = camera.GetPathRecorder();
    auto& slots = camera.GetCameraStateManager();
    auto& trace = camera.GetFlightTrace();
    Timeline timeline(camera);
    camera.SetMovementLocked(true);
    CHECK(trace.Start());
    rig.Tick();
    slots.SaveState(&rig.pose, 2, camera.GetRotation());
    timeline.GetPosTrack().AddKeyframe({float3(1234.5f, 1, 2), 1.0f});
    timeline.GetFovTrack().AddKeyframe({1.25f, 1.0f});
    timeline.GetRotTrack().AddKeyframe({EulerAngles(0.7f, 0.45f, 0.65f).toQuaternion(), 1.0f});
    timeline.Play("key");
    recorder.StartRecord("menu");
    timeline.Update(&rig.rend, 1.25f);
    rig.Move();
    rig.Tick(true);
    recorder.EndRecord("menu");
    CHECK(!timeline.IsPlaying() && recorder.GetFramesRecorded() == 1);
    CHECK(std::abs(camera.GetRotation().yaw - 0.7f) < 1e-5f);
    CHECK(std::abs(camera.GetRotation().roll - 0.65f) < 1e-5f);
    CHECK(std::abs(camera.GetRotation().pitch - 0.45f) < 1e-5f);
    CHECK(rig.pose.matrix.c3.x == 1234.5f && rig.pose.fov == 1.25f);
    CHECK(trace.GetSnapshot().last.flags.timeline && trace.GetSnapshot().last.flags.recording);
    const auto end = rig.pose;
    Input::ReleasedNumkeys keys{2};
    slots.StartLerpBetweenSlots(&rig.pose, keys);
    rig.Tick();
    CHECK(rig.pose.matrix.c3.x == 0 && trace.GetSnapshot().last.flags.interpolating);
    recorder.StartPlay("key");
    rig.Tick();
    CHECK(trace.GetSnapshot().last.flags.replay && trace.GetSnapshot().last.camera->x == 1234.5f);
    CHECK(!recorder.IsPlaying() && rig.pose.fov == end.fov);
    const auto endpoint = rig.pose.matrix;
    CHECK(std::abs(endpoint.c0.y - end.matrix.c0.y) < 1e-5f && endpoint.c0.y > 0.4f);
    CHECK(std::abs(camera.GetRotation().yaw - 0.7f) < 1e-5f);
    CHECK(std::abs(camera.GetRotation().roll - 0.65f) < 1e-5f);
    CHECK(std::abs(camera.GetRotation().pitch - 0.45f) < 1e-5f);
    camera.SetMovementLocked(false);
    rig.Tick();
    CHECK(endpoint == rig.pose.matrix);
    rig.Tick();
    CHECK(endpoint == rig.pose.matrix);
    camera.SetMouseDelta({1, 0});
    rig.Tick();
    CHECK(rig.pose.matrix != endpoint);
    CHECK((rig.pose.right() - end.right()).length() < 0.002f);
    CHECK((rig.pose.up() - end.up()).length() < 0.002f);
    CHECK((rig.pose.forward() - end.forward()).length() < 0.002f);
    CheckLog(dir, {"timeline.start source=key", "timeline.stop reason=overshoot requested_end_s=1.0000 observed_s=1.0000",
                   "recorder.stop reason=menu frames=1", "replay.stop reason=complete requested=1 observed=1"});
    CHECK(Read(dir / "log.txt").find("1234.5") == std::string::npos);
}

void SetOption(std::string_view name, const char* value) {
    for (auto* var : IConVar::allConVars) {
        if (var->GetName() == name) {
            var->SetValueFromString(value);
            return;
        }
    }
    throw std::runtime_error(std::string(name));
}

void RollReset(const fs::path& dir) {
    CameraRig rig;
    auto& camera = rig.camera;
    SetOption("pitch_limit", "0");
    rig.pose.matrix.position() = float3(1234.5f, -23, 45);
    rig.pose.fov = 1.234f;
    camera.SetSpeed(27);
    for (bool locked : {false, true}) {
        camera.SetMovementLocked(locked);
        rig.Tick();
        for (auto e : {EulerAngles(0.7f, -0.5f, 0.9f), EulerAngles(-2.7f, 1.3f, -2.9f),
                       EulerAngles(-1.3f, 1.57079633f, 1.1f), EulerAngles(2.4f, -2.3f, 5.2f)}) {
            camera.SetRotation(e);
            rig.Tick();
            const auto prior = rig.pose;
            CHECK(camera.ResetRoll(&rig.rend, false));
            const auto level = rig.pose.matrix;
            CHECK(prior.matrix.c2 == level.c2 && prior.matrix.c3 == level.c3);
            CHECK(rig.pose.fov == prior.fov && camera.GetSpeed() == 27);
            CHECK(camera.GetRotation().roll == 0 && camera.GetRotation().yaw == e.yaw &&
                  camera.GetRotation().pitch == e.pitch);
            CHECK(rig.pose.right().y == 0 && std::abs(rig.pose.right().x - std::cos(e.yaw)) < 1e-6f);
            CHECK(camera.ResetRoll(&rig.rend, false));
            rig.Tick();
            CHECK(rig.pose.matrix == level && camera.IsMovementLocked() == locked);
            CHECK(camera.GetFreezeStatus().HasRequest());
        }
    }
    // At a beyond-vertical endpoint, unlocking must not reintroduce a half-turn.
    const auto held = rig.pose.matrix;
    camera.SetMovementLocked(false);
    rig.Tick();
    rig.Tick();
    CHECK(rig.pose.matrix == held && camera.GetRotation().roll == 0);
    camera.SetMouseDelta({1, 0});
    rig.Tick();
    CHECK((rig.pose.right() - held.c0.xyz()).length() < 0.002f && camera.GetRotation().roll == 0);
    rig.pose.matrix.c2 = float4(0, 0, 0, 0);
    CHECK(!camera.ResetRoll(&rig.rend, false));
    rig.rend.csDebugCam = nullptr;
    CHECK(!camera.ResetRoll(&rig.rend, false));
    rig.rend.csDebugCam = &rig.pose;
    camera.Toggle(&rig.rend);
    CHECK(!camera.ResetRoll(&rig.rend, false));
    CheckLog(dir, {"roll.reset source=key outcome=accepted reason=leveled lock=1",
        "reason=invalid_basis", "reason=no_camera", "reason=freecam_off"});
    CHECK(Read(dir / "log.txt").find("1234.5") == std::string::npos);
}

void RollReplay(const fs::path& dir) {
    CameraRig rig;
    auto& camera = rig.camera;
    auto& recorder = camera.GetPathRecorder();
    auto& slots = camera.GetCameraStateManager();
    camera.SetRotation({1.2f, -0.6f, 0.8f});
    recorder.StartRecord();
    rig.Tick();
    recorder.EndRecord();
    const auto recorded = rig.pose;
    slots.SaveState(&rig.pose, 4, camera.GetRotation());
    CHECK(!camera.ResetRoll(&rig.rend, true));
    CHECK(rig.pose.matrix == recorded.matrix);
    camera.SetRotation({-0.8f, 0.2f, 0.5f});
    rig.Tick();
    recorder.StartPlay();
    CHECK(!camera.ResetRoll(&rig.rend, false));
    rig.Tick();
    CHECK(!recorder.IsPlaying() && (rig.pose.forward() - recorded.forward()).length() < 1e-5f);
    const auto forward = rig.pose.forward();
    CHECK(camera.ResetRoll(&rig.rend, false));
    rig.Tick();
    CHECK(rig.pose.forward() == forward && rig.pose.right().y == 0);
    CHECK(std::abs(camera.GetRotation().yaw - 1.2f) < 1e-5f);
    CHECK(std::abs(camera.GetRotation().pitch + 0.6f) < 1e-5f);
    camera.SetMovementLocked(true);
    rig.Tick();
    recorder.StartPlay();
    rig.Tick();
    CHECK((rig.pose.right() - recorded.right()).length() < 1e-5f);
    CHECK(camera.ResetRoll(&rig.rend, false));
    Input::ReleasedNumkeys key{4};
    slots.StartLerpBetweenSlots(&rig.pose, key);
    CHECK(!camera.ResetRoll(&rig.rend, false));
    rig.Tick();
    CHECK((rig.pose.right() - recorded.right()).length() < 1e-5f);
    recorder.StartRecord();
    CHECK(camera.ResetRoll(&rig.rend, false));
    rig.Tick();
    recorder.EndRecord();
    const auto endpoint = rig.pose;
    camera.SetMovementLocked(false);
    rig.Tick();
    rig.Tick();
    CHECK(rig.pose.matrix == endpoint.matrix && rig.pose.right().y == 0);
    camera.SetRotation({0.2f, 0.6f, 1.2f});
    rig.Tick();
    recorder.StartPlay();
    rig.Tick();
    CHECK((rig.pose.right() - endpoint.right()).length() < 1e-5f);
    CheckLog(dir, {"outcome=ignored reason=timeline", "outcome=ignored reason=replay",
                   "outcome=ignored reason=slots", "reason=leveled lock=1 recording=1"});
}

void RollInertia(const fs::path& dir) {
    CameraRig rig;
    auto& camera = rig.camera;
    SetOption("smooth_camera_rotation", "true");
    rig.Move();
    rig.Tick();
    const auto before = rig.pose;
    CHECK(before.right().y != 0);
    camera.SetMouseDelta(0);
    camera.SetGamepadDelta(0);
    CHECK(camera.ResetRoll(&rig.rend, false));
    for (int i = 0; i < 10; ++i) {
        camera.AddRollVelocity(1);
        rig.Tick();
        CHECK(rig.pose.right().y == 0 && camera.GetRotation().roll == 0);
    }
    CHECK(rig.pose.fov != before.fov && rig.pose.matrix.c3 != before.matrix.c3 && rig.pose.forward() != before.forward());
    camera.AddRollVelocity(0);
    rig.Tick();
    CHECK(camera.GetRotation().roll == 0);
    camera.AddRollVelocity(-1);
    rig.Tick();
    CHECK(camera.GetRotation().roll < 0);
    camera.AddRollVelocity(0);
    CHECK(camera.ResetRoll(&rig.rend, false));
    rig.Tick();
    CHECK(camera.GetRotation().roll == 0);
    CheckLog(dir, {"reason=leveled lock=0 recording=0 tilt_held=1", "tilt_held=0 us="});
}

void Capture(const fs::path& dir) {
    FlightTrace trace;
    const auto start = FlightTrace::Clock::time_point{};
    trace.Record(nullptr, nullptr, {}, start);
    CHECK(!trace.IsCapturing() && trace.GetSnapshot().count == 0 && !trace.RequestExport());
    CHECK(trace.Start() && !trace.Start());
    GameData::Camera camera{};
    camera.matrix.c3.x = std::numeric_limits<float>::quiet_NaN();
    camera.fov = std::numeric_limits<float>::infinity();
    GameData::ChrIns player{};
    trace.Record(&camera, &player, {}, start);
    auto first = trace.GetSnapshot().last;
    CHECK(!first.player && !first.camera && !first.fovRadians && !first.farPlane);
    trace.Record(nullptr, nullptr, {}, start - 1ms);
    CHECK(trace.GetSnapshot().dropped == 1);
    GameData::ChrModules modules{};
    player.chrModules = &modules;
    for (size_t i = 1; i < FlightTrace::Capacity + 50; ++i)
        trace.Record(nullptr, &player, {}, start + std::chrono::milliseconds(i));
    const auto view = trace.GetSnapshot();
    CHECK(!view.capturing && view.count == FlightTrace::Capacity);
    CHECK(view.last.seconds == (FlightTrace::Capacity - 1) / 1000.0);
    CheckLog(dir, {"trace.stop reason=capacity", "dropped=1 missing_camera=18000 missing_player=18000", "max_gap_ms=1.00"});
}

void Export(const fs::path& dir) {
    FlightTrace trace;
    const auto start = FlightTrace::Clock::time_point{};
    GameData::Camera camera{};
    camera.matrix.position() = float3(1, -2, 3);
    camera.fov = 1.25f;
    camera.renderDistance = 800;
    GameData::ChrPhysics physics{};
    physics.localPos = {4, 5, 6};
    GameData::ChrModules modules{};
    modules.chrPhysics = &physics;
    GameData::ChrIns player{};
    player.chrModules = &modules;
    CHECK(trace.Start());
    trace.Record(&camera, &player, {true,false,true,false,true,false,true,false}, start);
    trace.Record(nullptr, nullptr, {}, start + 125ms);
    CHECK(!trace.RequestExport());
    trace.Stop();
    CHECK(trace.RequestExport() && !trace.Start() && !trace.RequestExport());
    trace.ExportPending(dir / "missing");
    CHECK(trace.GetSnapshot().message.starts_with("Export failed"));
    CHECK(trace.RequestExport());
    trace.ExportPending(dir);
    const auto saved = Read(dir / "flight-0001.csv");
    CHECK(saved.starts_with("sample,elapsed_s,camera_raw_x,camera_raw_y,camera_raw_z,fov_rad,far_plane,player_local_x"));
    CHECK(saved.find("\r\n0,0.000000000,1,-2,3,1.25,800,4,5,6,1,0,1,0,1,0,1,0,") != std::string::npos);
    CHECK(saved.find("\r\n1,0.125000000,,,,,,,,,0,0,0,0,0,0,0,0,") != std::string::npos);
    CHECK(saved.ends_with("\r\n") && std::count(saved.begin(), saved.end(), '\n') == 3);
    CHECK(trace.Start());
    trace.Record(nullptr, nullptr, {});
    trace.Stop();
    CHECK(trace.RequestExport());
    trace.ExportPending(dir);
    CHECK(Read(dir / "flight-0001.csv") == saved && Read(dir / "flight-0002.csv") != saved);
    CheckLog(dir, {"trace.export source=menu", "result=Export failed", "result=Saved flight-0002.csv"});
}

void BindDefaults(Input& input) {
    using enum ActionType;
    input.BindCommands({ToggleFreeze, {'P'}}, {CycleFreezeTarget, {VK_CONTROL, 'P'}},
                       {ResetSettings, {'R'}, {VK_CONTROL}}, {ResetRoll, {VK_CONTROL, 'R'}}, nullptr, nullptr);
}

void Tap(Input& input, int trigger, bool ctrl = false, bool releaseCtrlFirst = false) {
    if (ctrl) input.UpdateKey(VK_CONTROL, true);
    input.UpdateKey(trigger, true);
    if (ctrl && releaseCtrlFirst) input.UpdateKey(VK_CONTROL, false);
    input.UpdateKey(trigger, false);
    if (ctrl && !releaseCtrlFirst) input.UpdateKey(VK_CONTROL, false);
}

struct VisibilityRig {
    struct Player {
        GameData::ChrIns base{};
        std::byte padding[0x6C0 - sizeof(GameData::ChrIns)]{};
        float3 local{};
        float yaw{};
        uint32_t id = 0x3C2A2400; // m60_42_36_00
    } player;
    static_assert(offsetof(Player, local) == 0x6C0 && offsetof(Player, id) == 0x6D0);
    GameData::ChrModules modules{};
    GameData::ChrPhysics physics{};
    GameData::Camera camera{};
    FlightTrace trace{[] { return Flight::Build::Ww2720; }};
    FlightTrace::Clock::time_point start{};
    VisibilityRig() {
        player.base.chrModules = &modules;
        modules.chrPhysics = &physics;
        camera.fov = 1;
        camera.renderDistance = 400;
    }
    FlightTrace::Sample At(int ms, FlightTrace::Flags flags = {}) {
        trace.Record(&camera, &player.base, flags, start + std::chrono::milliseconds(ms));
        return trace.GetSnapshot().last;
    }
};

void VisibilityReads(const fs::path& dir) {
    using namespace Flight;
    CHECK(SupportedVersion(0x20007, 0x20000, 0x20007, 0x20000, 0x409));
    CHECK(!SupportedVersion(0x20007, 0x20000, 0x20007, 0x20000, 0x411));
    CHECK(!SupportedVersion(0x20007, 0x20001, 0x20007, 0x20001, 0x409));
    CHECK(!SupportedVersion(0x20007, 0x20000, 0x20007, 0x20001, 0x409));
    CHECK(DetectBuild() == Build::Unsupported); // This executable is the test host.
    static int probes = 0;
    FlightTrace unknown{[] { ++probes; return Build::Unsupported; }};
    VisibilityRig rig;
    rig.physics.localPos = {40, 20, -40};
    rig.camera.matrix.position() = float3(43, 32, -36);
    const auto* bad = reinterpret_cast<const GameData::ChrIns*>(uintptr_t{1});
    for (int i = 0; i < 1000; ++i) unknown.Record(nullptr, bad, {});
    CHECK(probes == 0 && !unknown.GetSnapshot().count && !unknown.GetSnapshot().summary.readFailures);
    CHECK(unknown.Start());
    unknown.Record(&rig.camera, &rig.player.base, {});
    const auto first = unknown.GetSnapshot().last;
    CHECK(first.horizontal == 5 && first.distance == 13 && !first.playerBlock && !first.cameraTile);
    CHECK(first.mapStatus == MapStatus::Unsupported && !first.readFailed);
    unknown.Stop();
    CHECK(probes == 1 && unknown.GetSnapshot().summary.peakDistance == 13);
    auto& t = rig.trace;
    CHECK(t.Start());
    t.Record(nullptr, bad, {}, rig.start);
    CHECK(t.GetSnapshot().last.readFailed && !t.GetSnapshot().last.playerBlock);
    t.Record(nullptr, nullptr, {}, rig.start, 1);
    CHECK(t.GetSnapshot().last.mapStatus == MapStatus::ReadFailed);
    GameData::Players entries{};
    entries.player0 = &rig.player.base;
    GameData::WorldChrMan world{};
    world.players = &entries;
    auto* address = &world;
    t.Record(&rig.camera, nullptr, {}, rig.start, reinterpret_cast<uintptr_t>(&address));
    CHECK(t.GetSnapshot().last.distance == 13 && t.GetSnapshot().last.playerBlock);
    rig.camera.matrix.c1 = rig.camera.matrix.c2;
    rig.camera.fov = 10;
    rig.camera.renderDistance = -5;
    auto mixed = rig.At(1);
    CHECK(!mixed.forward && !mixed.up && mixed.distance == 13 && !mixed.fovRadians && !mixed.farPlane);
    rig.camera.matrix.c2.x = std::numeric_limits<float>::quiet_NaN();
    rig.physics.localPos.x = std::numeric_limits<float>::infinity();
    mixed = rig.At(2);
    CHECK(!mixed.forward && !mixed.player && !mixed.distance && !mixed.cameraTile && mixed.playerBlock);
    rig.modules.chrPhysics = reinterpret_cast<GameData::ChrPhysics*>(uintptr_t{1});
    CHECK(rig.At(3).readFailed);
    t.Stop();
    CHECK(t.GetSnapshot().summary.readFailures == 3);
    CheckLog(dir, {"map_build=unsupported", "map_build=Ww2720", "read_failures=3", "peak_xz_m=5.00 peak_3d_m=13.00"});
}

void SceneryPreview(const fs::path& dir) {
    VisibilityRig rig;
    auto& t = rig.trace;
    const auto path = dir / "scenery.txt";
    CHECK(!t.LoadScenery(path));
    const std::string header = "FCVIS1 15 0 0 0 175 ";
    for (auto bad : {"33", "1 m1 129", "1 m1 1 1 1 1 -1 2 3", "1 m1 1 1 2 3 4 5 6 junk",
                     "2 m1 1 1 2 3 4 5 6 m1 1 1 2 3 4 5 6", "1 m1 1 nan 0 0 1 1 1"}) {
        std::ofstream(path) << header << bad;
        CHECK(!t.LoadScenery(path));
    }
    std::ofstream(path) << header << "2\nm1 2\n-1 -1 10 1 1 11\n-1 -1 90 1 1 100\nm2 1\n-1 -1 -11 1 1 -10\n";
    CHECK(t.LoadScenery(path));
    CHECK(t.Start() && !t.LoadScenery(path));
    const float lens[] = {1.777f, .05f};
    std::memcpy(rig.camera.pad3, lens, sizeof(lens));
    CHECK(!rig.At(0).sceneryMask);
    rig.player.id = 0x0F000000;
    CHECK(rig.At(10).sceneryMask == 1);
    rig.camera.matrix.c0.x = rig.camera.matrix.c2.z = -1.f;
    CHECK(rig.At(20).sceneryMask == 3);
    CHECK(rig.At(320).sceneryMask == 2);
    rig.camera.renderDistance = 5;
    rig.player.local.x = 2;
    CHECK(rig.At(330).sceneryMask == 0);
    rig.camera.renderDistance = 100;
    CHECK(rig.At(340).sceneryMask == 2);
    rig.camera.fov = 0;
    CHECK(!rig.At(350).sceneryMask);
    rig.camera.fov = 1;
    rig.camera.matrix.position() = float3(100, 0, 0);
    CHECK(rig.At(360).sceneryMask == 0);
    for (int i = 0; i < 20; ++i) {
        rig.camera.matrix.position() = float3(i % 2 ? 100.f : 0.f, 0, 0);
        CHECK(rig.At(1000 + i * 500).sceneryMask == (i % 2 ? 0u : 2u));
    }
    t.Stop();
    const auto stats = t.GetSnapshot().summary;
    CHECK(stats.sceneryUnion == 3 && stats.sceneryMissing == 2 && stats.sceneryChanges == 28);
    CHECK(t.RequestExport());
    t.ExportPending(dir);
    CHECK(Read(dir / "flight-0001.csv").find(",,,3\r\n") != std::string::npos);
    CHECK(t.Start() && rig.At(0).sceneryMask == 0);
    t.Stop();
    CheckLog(dir, {"scenery.load source=config result=invalid", "result=ok pieces=2 boxes=3", "scenery.change",
                   "scenery.stop", "union=3 changes=28 suppressed=16 dropped=0 writes=0"});
}

void VisibilityGrid(const fs::path& dir) {
    using Flight::MapStatus;
    VisibilityRig rig;
    CHECK(rig.trace.Start());
    int step = 0;
    auto at = [&](float x, float z) {
        rig.camera.matrix.position() = float3(x, 100, z);
        return rig.At(++step);
    };
    auto tile = [&](float x, float z, int expectedX, int expectedZ) {
        const auto s = at(x, z);
        CHECK(s.cameraTile && s.cameraTile->x == expectedX && s.cameraTile->z == expectedZ);
        CHECK(s.cameraTile->variant == 0 && s.cameraTile->area == 60);
        const auto d = s.CameraTileOffset();
        CHECK(d && d->x == expectedX - 42 && d->z == expectedZ - 36);
    };
    tile(127.99f, -128, 42, 36);
    tile(128, -128.01f, 43, 35);
    tile(-128.01f, 128, 41, 37);
    tile(-384, 384, 41, 38);
    tile(-384.01f, -384.01f, 40, 34);
    rig.physics.localPos = {900, 0, -500};
    rig.player.local = {127, 0, -127};
    tile(901, -502, 43, 35);
    CHECK(at(90000, -500).mapStatus == MapStatus::OutsideGrid);
    rig.player.local.x = 128;
    CHECK(at(900, -500).mapStatus == MapStatus::InvalidLocal);
    rig.player.local.x = -128.01f;
    CHECK(!at(900, -500).playerBlock);
    rig.player.local.x = -128;
    rig.player.id = 0x3D2F2C00;
    CHECK(at(900, -500).cameraTile->area == 61);
    const auto dlc = at(899, -500);
    CHECK(dlc.CameraTileOffset() && dlc.CameraTileOffset()->x == -1 && dlc.CameraTileOffset()->z == 0);

    // Known synthetic translation, then a different raw origin with the same map-space view.
    rig.player.id = 0x0F000000;
    rig.physics.localPos = {5, 6, -1};
    rig.player.local = {45, 54, 519};
    const auto first = at(-17, -102);
    CHECK(first.mapStatus == MapStatus::Haligtree && first.segment && !first.cameraTile && !first.CameraTileOffset());
    CHECK(first.CameraInPlayerBlock() == float3(23, 148, 418));
    CHECK(at(-15, -102).segment == first.segment);
    rig.physics.localPos.x -= 8;
    const auto shifted = at(-25, -102);
    CHECK(shifted.CameraInPlayerBlock() == first.CameraInPlayerBlock() && shifted.segment != first.segment);
    rig.player.local.z = 10001;
    CHECK(!at(-25, -102).origin);
    rig.player.local.z = 519;
    rig.modules.chrPhysics = nullptr;
    const auto missing = at(-25, -102);
    CHECK(missing.mapStatus == MapStatus::NoPose && !missing.CameraInPlayerBlock() && !missing.segment);
    rig.modules.chrPhysics = &rig.physics;
    for (auto id : {0x0F000001u, 0x0F010000u, 0x12000000u, 0x3C2A2401u, 0x3D2F2C10u}) {
        rig.player.id = id;
        const auto s = at(900, -500);
        CHECK(s.playerBlock && s.mapStatus == MapStatus::OtherMap && !s.cameraTile && !s.segment);
    }
    for (auto id : {0u, 0xFFFFFFFFu, 0x3CFF2400u, 0x3C010100u, 0xFF010100u}) {
        rig.player.id = id;
        const auto s = at(900, -500);
        CHECK(!s.playerBlock && !s.cameraTile && s.mapStatus == MapStatus::InvalidBlock);
    }
    rig.player.id = 0x3C2A2400;
    rig.player.yaw = std::numeric_limits<float>::quiet_NaN();
    CHECK(at(900, -500).mapStatus == MapStatus::InvalidLocal);
    rig.trace.Stop();
    const auto stats = rig.trace.GetSnapshot().summary;
    CHECK(stats.tiles >= 5 && stats.blocks >= 2 && stats.suppressed > 0);
    CHECK(stats.haligtree == 3 && stats.separateTiles == 6 && stats.outsideGrid == 1);
    CHECK(stats.maxTileX == 2 && stats.maxTileZ == 2);
    CHECK(rig.trace.RequestExport());
    rig.trace.ExportPending(dir);
    const auto csv = Read(dir / "flight-0001.csv");
    CHECK(csv.find("m15_00_00_00,,haligtree_estimate") != std::string::npos);
    CHECK(csv.find(",40,48,520,23,148,418,,,\r\n") != std::string::npos);
    CHECK(csv.find(",0,0,0,-384,100,384,-1,2,\r\n") != std::string::npos);
    CheckLog(dir, {"trace.map source=stop", "haligtree=3 field=8 separate_tiles=6 outside_grid=1",
                   "max_abs_dx=2 max_abs_dz=2 residency=unknown", "columns=87"});
    CheckLog(dir, {"trace.observation", "status=estimated", "status=outside_grid", "trace.visibility"});
}

void VisibilityMarks(const fs::path& dir) {
    using Event = FlightTrace::Event;
    VisibilityRig rig;
    auto& trace = rig.trace;
    CHECK(!trace.Mark() && trace.Start() && !trace.Mark());
    rig.At(0, {true, true});
    CHECK(trace.Mark(Event::Toggle, rig.start + 2ms));
    trace.PinReference(true);
    rig.At(5, {true, true});
    auto d = trace.GetSnapshot().change;
    CHECK(d.position == 0 && d.angleDegrees == 0 && d.fovDegrees == 0 && d.distance == 0 &&
          d.farPlane == 0 && !d.freezeChanged);
    rig.camera.matrix.c0 = float4(0, 1, 0, 0);
    rig.camera.matrix.c1 = float4(-1, 0, 0, 0);
    rig.camera.matrix.position() = float3(3, 0, 4);
    rig.camera.fov = 1.5f;
    rig.camera.renderDistance = 800;
    rig.At(10, {true, false});
    CHECK(trace.Mark(Event::Returned, rig.start + 11ms));
    CHECK(trace.Mark(Event::Toggle, rig.start + 12ms));
    const auto view = trace.GetSnapshot();
    d = view.change;
    CHECK(view.reference == 1 && view.pinned && view.marks == 3 && view.lastMark.sample == 2);
    CHECK(view.markedView.flags.gameFrozen && view.markedView.farPlane == 400 && view.last.reference == 1);
    CHECK(d.position == 5 && d.distance == 5 && d.farPlane == 400 && d.freezeChanged);
    CHECK(d.angleDegrees && std::abs(*d.angleDegrees - 90) < 0.001f);
    CHECK(d.fovDegrees && std::abs(*d.fovDegrees - 28.64789f) < 0.001f);
    rig.physics.localPos.x += 256;
    rig.camera.matrix.c3.x += 256;
    const auto shifted = rig.At(15);
    CHECK(shifted.cameraTile == view.last.cameraTile && shifted.segment != view.last.segment);
    CHECK(!trace.GetSnapshot().change.position && trace.GetSnapshot().change.distance == 5);
    rig.physics.localPos.x -= 256;
    rig.camera.matrix.c3.x -= 256;
    rig.At(20);
    CHECK(!trace.GetSnapshot().change.position);
    trace.PinReference(false);
    CHECK(trace.GetSnapshot().reference == 3 && !trace.GetSnapshot().change.position);
    CHECK(trace.Mark(Event::Returned, rig.start + 21ms));
    rig.player.id = 0x3C2B2400;
    rig.At(25);
    CHECK(!trace.GetSnapshot().change.position);
    trace.Stop("freecam_off");
    CHECK(!trace.Mark() && trace.GetSnapshot().marks == 4 && trace.RequestExport());
    trace.ExportPending(dir);
    const auto csv = Read(dir / "flight-0001.csv");
    CHECK(csv.find("player_block_read,camera_small_tile_estimate,map_status") != std::string::npos);
    CHECK(csv.find("m60_42_36_00,m60_42_36_00,estimated") != std::string::npos);
    CHECK(csv.find(",1,missing,key,0.002000000,") != std::string::npos);
    CHECK(csv.find(",2|3,returned|missing,menu|key,0.011000000|0.012000000,1,5,") != std::string::npos);
    std::istringstream lines(csv);
    std::string line;
    // The original 86 columns stay in place, followed by the preview mask.
    while (std::getline(lines, line)) CHECK(std::count(line.begin(), line.end(), ',') == 86);
    CHECK(trace.Start() && !trace.GetSnapshot().reference && !trace.GetSnapshot().summary.peakDistance);
    trace.Stop();
    CheckLog(dir, {"reason=no_sample", "trace.mark source=key outcome=accepted", "trace.reference source=menu pinned=1",
        "sample_age_ms=2.00", "discontinuity=1", "trace.stop reason=freecam_off"});
    CHECK(Read(dir / "log.txt").find("m60_") == std::string::npos);
}

void VisibilityCommand(const fs::path& dir) {
    using enum ActionType;
    Input input;
    CameraRig rig;
    auto& trace = rig.camera.GetFlightTrace();
    input.AttachFlightTrace(trace);
    const Action mark{MarkVisibility, {VK_F6}};
    input.BindCommands({ToggleFreeze, {'P'}}, {CycleFreezeTarget, {VK_CONTROL, 'P'}},
                       {ResetSettings, {'R'}, {VK_CONTROL}}, {ResetRoll, {VK_CONTROL, 'R'}}, nullptr, nullptr, &mark);
    Tap(input, VK_F6);
    CHECK(!trace.IsCapturing() && !trace.GetSnapshot().marks);
    CHECK(trace.Start());
    rig.Tick();
    const auto before = rig.pose.matrix;
    input.SetEditing(true);
    Tap(input, VK_F6);
    input.SetEditing(false);
    input.SetWindowFocused(false);
    Tap(input, VK_F6);
    input.SetWindowFocused(true);
    CHECK(trace.GetSnapshot().marks == 0);
    input.UpdateKey(VK_F6, true);
    input.Reset();
    input.UpdateKey(VK_F6, true, true);
    input.UpdateKey(VK_F6, false);
    CHECK(trace.GetSnapshot().marks == 1 && trace.GetSnapshot().lastMark.event == FlightTrace::Event::Missing);
    Tap(input, VK_F6);
    CHECK(trace.GetSnapshot().marks == 2 && trace.GetSnapshot().lastMark.event == FlightTrace::Event::Returned);
    CHECK(input.PollCameraCommands().empty() && rig.pose.matrix == before);
    rig.camera.Toggle(&rig.rend);
    Tap(input, VK_F6);
    CHECK(!trace.IsCapturing() && trace.GetSnapshot().marks == 2 && trace.RequestExport());
    trace.ExportPending(dir);
    CHECK(Read(dir / "flight-0001.csv").find("1|2,missing|returned,key|key") != std::string::npos);
    CheckLog(dir, {"trace.mark source=key outcome=ignored reason=editing", "reason=freecam_off"});
}

void VisibilityCapacity(const fs::path& dir) {
    VisibilityRig rig;
    auto& trace = rig.trace;
    CHECK(trace.Start());
    for (size_t i = 0; i < FlightTrace::Capacity; ++i) {
        const auto t = rig.start + std::chrono::milliseconds(i);
        trace.Record(&rig.camera, &rig.player.base, {}, t);
        if (i < FlightTrace::MarkCapacity) CHECK(trace.Mark(FlightTrace::Event::Toggle, t));
        if (i == FlightTrace::MarkCapacity) CHECK(!trace.Mark());
        if (i % 64 == 0) Logger::Drain();
    }
    const auto view = trace.GetSnapshot();
    CHECK(!view.capturing && view.count == FlightTrace::Capacity && view.marks == FlightTrace::MarkCapacity);
    CHECK(view.summary.rejected == 1 && view.summary.estimates == view.count && view.summary.totalUs > 0);
    CHECK(trace.RequestExport());
    trace.ExportPending(dir);
    auto csv = Read(dir / "flight-0001.csv");
    CHECK(std::count(csv.begin(), csv.end(), '\n') == FlightTrace::Capacity + 1);
    CHECK(csv.find(",256,returned,key,") != std::string::npos);
    CheckLog(dir, {"outcome=ignored reason=capacity", "trace.visibility marks=256 rejected=1", "mean_us=", "max_us=",
                   "trace.window source=export suppressed=244"});
}

void VisibilityPanel(const fs::path& dir) {
    VisibilityRig rig;
    std::ofstream(dir / "scenery.txt") << "FCVIS1 15 0 0 0 175 1 m1 1 -1 -1 10 1 1 11";
    CHECK(rig.trace.LoadScenery(dir / "scenery.txt"));
    const float lens[] = {1.777f, .05f};
    std::memcpy(rig.camera.pad3, lens, sizeof(lens));
    auto& trace = rig.trace;
    CHECK(trace.Start());
    rig.At(0);
    CHECK(trace.Mark(FlightTrace::Event::Missing, rig.start));
    trace.PinReference(true);
    rig.At(10);
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1280, 1440};
    io.DeltaTime = 0.6f;
    unsigned char* pixels{};
    int w{}, h{};
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
    auto draw = [&](float width, float dpi, const char* issue) {
        ImGui::GetStyle().FontScaleDpi = dpi;
        ImGui::NewFrame();
        ImGui::SetNextWindowSize({width, 1250});
        ImGui::Begin("Features");
        ImGui::PushTextWrapPos(0);
        bool measure = false;
        ImHelpers::CenterControl(measure);
        ImHelpers::VisibilityControls(trace, trace.GetSnapshot(), "CTRL + F11", issue);
        ImGui::PopTextWrapPos();
        const auto* window = ImGui::GetCurrentWindow();
        CHECK(window->DC.CursorMaxPos.x <= window->Pos.x + window->Size.x + 1);
        ImGui::End();
        ImGui::Render();
        CHECK(ImGui::GetDrawData()->TotalVtxCount > 0);
    };
    draw(420, 1, nullptr);
    draw(420, 1, nullptr);
    rig.player.id = 0x0F000000;
    rig.At(12);
    draw(280, 1.5f, nullptr);
    rig.player.id = 0xffffffff;
    rig.At(15);
    draw(280, 1.5f, "toggle_movement_lock");
    for (auto topic : {Flight::Topic::Detail, Flight::Topic::Occlusion, Flight::Topic::Lighting, Flight::Topic::Effects}) {
        trace.SelectTopic(topic);
        draw(340, 2.f, nullptr);
    }
    trace.Stop();
    draw(280, 1.5f, "toggle_movement_lock");
    ImGui::DestroyContext();
    CHECK(trace.GetSnapshot().marks == 1 && trace.GetSnapshot().count == 4);
    CheckLog(dir, {"panel=Features/FlightTrace/VisibilityMarks", "panel=Features/FlightTrace/Reference",
        "panel=Features/FlightTrace/Scenery", "panel=Features/FlightTrace/Center", "panel=Features/FlightTrace/Scene", "panel=Features/FlightTrace/Map",
        "dpi=1.00 narrow=0", "dpi=1.50 narrow=1"});
}

void CommandOrder(const fs::path& dir) {
    using enum ActionType;
    Input input;
    BindDefaults(input);
    Tap(input, 'P');
    CameraRig rig;
    auto& camera = rig.camera;
    auto expect = [&](ActionType type) {
        input.Reset(); // DX12 Present may run before the next camera tick.
        auto commands = input.PollCameraCommands();
        CHECK(commands.size() == 1 && commands[0] == type);
        CHECK(input.PollCameraCommands().empty());
    };
    CHECK(input.PollCameraCommands().empty());
    for (bool ctrlFirst : {true, false}) {
        for (bool ctrl : {false, true}) {
            for (int key : {'P', 'R'}) {
                const auto type = key == 'P' ? (ctrl ? CycleFreezeTarget : ToggleFreeze) : (ctrl ? ResetRoll : ResetSettings);
                Tap(input, key, ctrl, ctrlFirst);
                expect(type);
                if (ctrl) input.UpdateKey(VK_CONTROL, true);
                input.UpdateKey(key, true);
                input.Reset();
                if (ctrlFirst) input.UpdateKey(VK_CONTROL, false);
                input.UpdateKey(key, true, true);
                expect(type);
                input.UpdateKey(VK_CONTROL, !ctrl);
                input.UpdateKey(key, true);
                input.UpdateKey(VK_CONTROL, false);
                input.UpdateKey(key, false);
                CHECK(input.PollCameraCommands().empty());
            }
        }
    }
    auto sequence = [&] { Tap(input, 'P'); Tap(input, 'P', true); Tap(input, 'R', true); };
    sequence();
    input.SetWindowFocused(false);
    sequence();
    input.SetWindowFocused(true);
    input.UpdateKey('P', true, true);
    input.UpdateKey('P', false);
    CHECK(input.PollCameraCommands().empty());
    sequence();
    input.SetEditing(true);
    sequence();
    input.SetEditing(false);
    CHECK(input.PollCameraCommands().empty());
    sequence();
    camera.Toggle(&rig.rend);
    sequence();
    camera.Toggle(&rig.rend);
    CHECK(input.PollCameraCommands().empty());
    sequence();
    SetOption("disable_keyboard", "true");
    BindDefaults(input);
    sequence();
    SetOption("disable_keyboard", "false");
    BindDefaults(input);
    CHECK(input.PollCameraCommands().empty());
    camera.SetRotation({1.2f, -0.5f, 0.9f});
    camera.SetSpeed(31);
    rig.Tick();
    sequence();
    input.Reset();
    camera.ApplyCommands(input.PollCameraCommands(), &rig.rend, false, false);
    CHECK(!camera.GetFreezeStatus().HasRequest() && camera.GetFreezeStatus().player);
    CHECK(camera.GetRotation().roll == 0 && camera.GetSpeed() == 31);
    Tap(input, 'R');
    camera.ApplyCommands(input.PollCameraCommands(), &rig.rend, false, false);
    CHECK(camera.GetSpeed() == 10 && rig.pose.matrix == rig.player.matrix);
    Tap(input, 'R', true);
    camera.ApplyCommands(input.PollCameraCommands(), &rig.rend, false, true);
    for (size_t i = 0; i < Input::Commands::capacity() + 4; ++i) Tap(input, 'P');
    CHECK(input.PollCameraCommands().size() == Input::Commands::capacity());
    CHECK(input.PollCameraCommands().empty());
    // Keep the command path independent of the render thread's transient flags.
    std::jthread render([&](std::stop_token stop) {
        while (!stop.stop_requested()) input.Reset();
    });
    for (int i = 0; i < 2000; ++i) {
        sequence();
        const auto batch = input.PollCameraCommands();
        CHECK(batch.size() == 3 && batch[0] == ToggleFreeze && batch[1] == CycleFreezeTarget && batch[2] == ResetRoll);
    }
    render.request_stop();
    render.join();
    CheckLog(dir, {"reason=freecam_off", "reason=focus_lost", "reason=editing", "reason=keyboard_disabled",
        "reason=full_reset", "input.commands source=key capacity=16 dropped=4"});
    auto text = Read(dir / "log.txt");
    const std::string accepted = "roll.reset source=key outcome=accepted";
    CHECK(text.find(accepted) != std::string::npos && text.find(accepted) == text.rfind(accepted));
}

struct FakeWorld {
    GameData::ChrData playerData{}, otherData{};
    GameData::ChrModules modules[2]{};
    GameData::ChrIns player{}, other{};
    GameData::Players players{};
    GameData::ChrIns* entities[2]{&player, &other};
    GameData::WorldChrMan world{};
    GameData::WorldChrMan* ptr = &world;
    FakeWorld() {
        player.chrModules = &modules[0];
        other.chrModules = &modules[1];
        modules[0].chrData = &playerData;
        modules[1].chrData = &otherData;
        players.player0 = &player;
        world.players = &players;
        world.begin = entities;
        world.end = entities + 2;
        GameDataManager::WorldChrMan.address = reinterpret_cast<uintptr_t>(&ptr);
    }
    ~FakeWorld() { GameDataManager::WorldChrMan.address = 0; }
    void Check(bool p, bool e) {
        CHECK(player.flags2.noUpdate == p && player.flags1.noHit == p && playerData.flags.noDamage == p && playerData.flags.noDead == p);
        CHECK(other.flags2.noUpdate == e && other.flags1.noHit == e && otherData.flags.noDamage == e && otherData.flags.noDead == e);
    }
};

void FreezeTargets(const fs::path& dir) {
    FakeWorld world;
    Input input;
    BindDefaults(input);
    CameraRig rig;
    auto& camera = rig.camera;
    auto& trace = camera.GetFlightTrace();
    CHECK(trace.Start());
    camera.SetMovementLocked(true);
    input.SetInputSource(InputSource::Timeline);
    input.SetInputSource(InputSource::Timeline);
    CHECK(!camera.TakeFreezeNotice().pending);
    auto press = [&](bool cycle, const char* label, bool active, bool p, bool e) {
        Tap(input, 'P', cycle, true);
        input.Reset();
        camera.ApplyCommands(input.PollCameraCommands(), &rig.rend, false, false);
        rig.Tick();
        auto state = camera.GetFreezeStatus();
        CHECK(state.Target() == std::string_view(label) && state.HasRequest() == active);
        CHECK(camera.IsMovementLocked());
        world.Check(p, e);
        auto flags = trace.GetSnapshot().last.flags;
        CHECK(flags.gameFrozen == (state.game && active) && flags.playerFrozen == p && flags.entitiesFrozen == e);
        const auto notice = camera.TakeFreezeNotice();
        CHECK(notice.pending && notice.cycle == cycle && !camera.TakeFreezeNotice().pending);
        return NotificationPopUp::FreezeMessage(notice, "F6");
    };
    CHECK(press(true, "player", true, true, false) == "Pause requested for player  |  F6 to resume");
    press(true, "enemies & NPCs", true, false, true);
    press(true, "game", true, false, false);
    CHECK(press(false, "game", false, false, false) == "Resume requested  |  F6 to pause game");
    press(true, "player", false, false, false);
    CHECK(press(true, "enemies & NPCs", false, false, false) == "F6 will pause enemies & NPCs");
    camera.OnConfigReload("focus");
    CHECK(!camera.TakeFreezeNotice().pending && !camera.GetFreezeStatus().HasRequest());
    press(false, "enemies & NPCs", true, false, true);
    camera.StepFrames();
    CHECK(!camera.TakeFreezeNotice().pending);
    press(true, "game", true, false, false);
    rig.Tick();
    world.Check(false, false);
    press(true, "player", true, true, false);
    camera.OnConfigReload("menu");
    world.Check(true, false);
    camera.Toggle(&rig.rend);
    world.Check(false, false);
    camera.Toggle(&rig.rend);
    CHECK(camera.GetFreezeStatus().game && camera.GetFreezeStatus().HasRequest());
    input.SetInputSource(InputSource::Default);
    CheckLog(dir, {"input.owner source=menu owner=timeline", "input.owner source=menu owner=camera",
        "freeze.request source=key outcome=requested reason=cycle", "reason=toggle requested=0",
        "lock=1 input=timeline", "tracked_game=0 tracked_player=0 tracked_entities=1", "source=disable"});
    auto log = Read(dir / "log.txt");
    CHECK(log.find("owner=timeline") == log.rfind("owner=timeline"));
}

void FreezeConfig(const fs::path& dir) {
    FakeWorld world;
    CameraRig rig;
    auto& camera = rig.camera;
    for (int mask = 0; mask < 8; ++mask) {
        SetOption("freeze_game", mask & 1 ? "true" : "false");
        SetOption("freeze_player", mask & 2 ? "true" : "false");
        SetOption("freeze_entities", mask & 4 ? "true" : "false");
        camera.OnConfigReload("menu");
        auto selected = camera.GetFreezeStatus();
        CHECK(selected.HasRequest() == (mask != 0));
        CHECK(!camera.TakeFreezeNotice().pending);
        world.Check(!(mask & 1) && (mask & 2), !(mask & 1) && (mask & 4));
        camera.ToggleFreeze();
        const auto notice = camera.TakeFreezeNotice();
        if (!mask) CHECK(NotificationPopUp::FreezeMessage(notice, "P") == "P has no freeze target");
        if (mask == 6) CHECK(NotificationPopUp::FreezeMessage(notice, "P").find("player + enemies & NPCs") != std::string::npos);
        for (auto source : {"focus", "menu", "reload_key"}) {
            camera.OnConfigReload(source);
            CHECK(!camera.GetFreezeStatus().HasRequest() && !camera.TakeFreezeNotice().pending);
            world.Check(false, false);
        }
        if (!mask || mask == 6) {
            camera.CycleFreezeTarget();
            CHECK(camera.GetFreezeStatus().game && !camera.GetFreezeStatus().HasRequest());
            camera.TakeFreezeNotice();
        }
    }
    for (int i = 0; i < 500; ++i) camera.OnConfigReload("menu");
    camera.OnConfigReload("focus");
    CHECK(!camera.GetFreezeStatus().HasRequest());
    CheckLog(dir, {"outcome=no_target reason=toggle", "reason=config_changed", "reason=config_preserved requested=0",
        "source=focus", "source=reload_key", "suppressed=500"});
}

void FreezePopup(const fs::path& dir) {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1280, 720};
    io.DeltaTime = 0.1f;
    unsigned char* pixels = nullptr;
    int w, h;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
    auto draw = [](bool enabled = true, bool showFreeze = true) {
        ImGui::NewFrame();
        NotificationPopUp::Render(enabled, showFreeze);
        ImGui::Render();
        return ImGui::FindWindowByName("Freeze");
    };
    NotificationPopUp::Notify("Freeze", "P will pause enemies & NPCs");
    draw();
    auto* window = draw();
    CHECK(window && window->Active && window->Pos.x == 20 && window->Pos.y == 20);
    CHECK((window->Flags & ImGuiWindowFlags_NoInputs) == ImGuiWindowFlags_NoInputs);
    CHECK(window->Size.x > 100 && window->Size.x < io.DisplaySize.x);
    CHECK(ImGui::GetDrawData()->TotalVtxCount > 0);
    for (int i = 0; i < 13; ++i) CHECK(draw()->Active);
    CHECK(draw()->Active);
    for (int i = 0; i < 5; ++i) draw();
    CHECK(!window->Active);
    NotificationPopUp::Notify("Freeze", "P will pause game");
    CHECK(!draw(false, true)->Active && !draw()->Active);
    NotificationPopUp::Notify("Freeze", "P will pause game");
    CHECK(!draw(true, false)->Active && !draw()->Active);
    ImGui::GetStyle().FontScaleDpi = 1.5f;
    NotificationPopUp::Notify("Freeze", "Pause requested for player  |  F6 to resume");
    draw();
    CHECK(draw()->Active);
    ImGui::DestroyContext();
    CheckLog(dir, {"ui.layout panel=Notification/Freeze", "dpi=1.50"});
    CHECK(Read(dir / "log.txt").find("narrow=1") == std::string::npos);
}

void Keybindings(const fs::path& shipped) {
    Input input;
    ActionManager actions(input);
    Config cfg;
    CHECK(cfg.Initialize(nullptr, actions));
    const auto path = cfg.GetConfigDirPath() / "config.ini";
    CHECK(fs::equivalent(path.parent_path().parent_path().parent_path(), "fixtures"));
    auto load = [&](const std::string& data) {
        std::ofstream(path, std::ios::binary) << data;
        cfg.Reload();
    };
    auto bound = [&](ActionType type, int vk) {
        const auto& keys = actions.GetAction(type)->GetRequiredKeys();
        return keys.size() == 1 && keys[0] == vk;
    };
    using enum ActionType;
    const auto original = Read(shipped);
    CHECK(original.find("toggle_movement_lock = L") != std::string::npos);
    CHECK(original.find("reset_roll = CTRL + R") != std::string::npos);
    CHECK(original.find("cycle_freeze_target = CTRL + P") != std::string::npos);
    CHECK(original.find("notify_freeze = true") != std::string::npos);
    CHECK(original.find("mark_visibility = F6") != std::string::npos);
    FlightTrace trace;
    input.AttachFlightTrace(trace);
    input.SetCameraEnabled(true);
    auto defaults = [&] {
        CHECK(!cfg.ResetRollConflict() && !cfg.CycleFreezeConflict());
        Tap(input, 'R', true);
        Tap(input, 'P', true);
        Tap(input, 'R');
        Tap(input, 'P');
        input.Reset();
        const auto batch = input.PollCameraCommands();
        CHECK(batch.size() == 4 && batch[0] == ResetRoll && batch[1] == CycleFreezeTarget &&
              batch[2] == ResetSettings && batch[3] == ToggleFreeze);
    };
    load(original);
    defaults();
    CHECK(!cfg.MarkConflict() && bound(MarkVisibility, VK_F6) && trace.Start());
    trace.Record(nullptr, nullptr, {});
    Tap(input, VK_F6);
    CHECK(trace.GetSnapshot().marks == 1);
    CHECK(!cfg.MovementLockConflict() && bound(ToggleMovementLock, 'L') && bound(TiltLeft, 'Q') && bound(TiltRight, 'E'));
    load("[keybinds]\ntoggle = F6\n");
    defaults();
    CHECK(cfg.MarkConflict() && cfg.GetKeybindString(MarkVisibility) == "F6");
    Tap(input, VK_F6);
    CHECK(trace.GetSnapshot().marks == 1);
    CHECK(cfg.GetKeybindString(ResetRoll) == "CTRL + R" && cfg.GetKeybindString(CycleFreezeTarget) == "CTRL + P");
    CHECK(Read(path).find("reset_roll") != std::string::npos && Read(path).find("cycle_freeze_target") != std::string::npos);
    CHECK(bound(Toggle, VK_F6) && bound(ToggleMovementLock, 'L'));
    CHECK(Read(path).find("toggle_movement_lock") != std::string::npos);
    load("[keybinds]\nmove_left = L\n");
    CHECK(cfg.MovementLockConflict() && bound(MoveLeft, 'L') && !bound(ToggleMovementLock, 'L'));
    load("[keybinds]\ntoggle_movement_lock = Q\n");
    CHECK(cfg.MovementLockConflict() && bound(TiltLeft, 'Q') && !bound(ToggleMovementLock, 'Q'));
    load("[keybinds]\ntoggle_movement_lock = L + UNKNOWN\n");
    CHECK(cfg.MovementLockConflict() && !bound(ToggleMovementLock, 'L'));
    load("[keybinds]\ntoggle_movement_lock = Q\ntilt_left = NUM1\ntilt_right = NUM3\n");
    CHECK(!cfg.MovementLockConflict() && bound(ToggleMovementLock, 'Q'));
    CHECK(bound(TiltLeft, VK_NUMPAD1) && bound(TiltRight, VK_NUMPAD3));
    defaults();
    Tap(input, 'P', true);
    Tap(input, 'R', true);
    load("[keybinds]\nreset_roll = CTRL + F6\ntoggle_freeze = F10\ncycle_freeze_target = CTRL + F10\n");
    CHECK(cfg.MarkConflict() && !cfg.ResetRollConflict());
    CHECK(input.PollCameraCommands().empty());
    Tap(input, VK_F6, true);
    Tap(input, VK_F10, true);
    Tap(input, VK_F10);
    const auto custom = input.PollCameraCommands();
    CHECK(custom.size() == 3 && custom[0] == ResetRoll && custom[1] == CycleFreezeTarget && custom[2] == ToggleFreeze);
    load("[keybinds]\nreset_settings = R\ncycle_freeze_target = CTRL + Q\n");
    CHECK(cfg.ResetRollConflict() && cfg.CycleFreezeConflict());
    Tap(input, 'R', true);
    Tap(input, 'Q', true);
    CHECK(input.PollCameraCommands().empty());
    Tap(input, 'R');
    auto full = input.PollCameraCommands();
    CHECK(full.size() == 1 && full[0] == ResetSettings);
    load("[keybinds]\nreset_roll = CTRL + L\ncycle_freeze_target = P\n");
    CHECK(!cfg.MovementLockConflict() && cfg.ResetRollConflict() && cfg.CycleFreezeConflict());
    Tap(input, 'P');
    auto toggle = input.PollCameraCommands();
    CHECK(toggle.size() == 1 && toggle[0] == ToggleFreeze);
    load("[keybinds]\nreset_roll = SHIFT + F6\ncycle_freeze_target = CTRL + R\n");
    CHECK(cfg.ResetRollConflict() && std::string_view(cfg.ResetRollConflict()) == "move_down");
    load("[keybinds]\ncycle_freeze_target = CTRL + R\n");
    CHECK(cfg.ResetRollConflict() && cfg.CycleFreezeConflict());
    Tap(input, 'R', true);
    CHECK(input.PollCameraCommands().empty());
    for (std::string value : {"CTRL + BAD", "CTRL", "CTRL + 1", "R + R", "CTRL + !CTRL + P", "F6 +", "999bad"}) {
        load("[keybinds]\nreset_roll = " + value + "\ncycle_freeze_target = " + value + "\n");
        CHECK(cfg.ResetRollConflict() && cfg.CycleFreezeConflict());
    }
    load("[keybinds]\ntoggle_freeze = P + !CTRL\n");
    defaults();
    load("[keybinds]\nmark_visibility = CTRL + F11\n");
    CHECK(!cfg.MarkConflict());
    Tap(input, VK_F6);
    Tap(input, VK_F11);
    CHECK(trace.GetSnapshot().marks == 1);
    Tap(input, VK_F11, true);
    CHECK(trace.GetSnapshot().marks == 2);
    for (std::string value : {"L", "F2", "P", "R", "CTRL + R", "CTRL + 4", "F6 + NO_KEY"}) {
        load("[keybinds]\nmark_visibility = " + value + "\n");
        CHECK(cfg.MarkConflict() && !cfg.ResetRollConflict() && !cfg.CycleFreezeConflict() && !cfg.MovementLockConflict());
    }
    Tap(input, 'P');
    load("[input]\ndisable_keyboard = true\n");
    Tap(input, VK_F6);
    CHECK(trace.GetSnapshot().marks == 2);
    trace.Stop();
    Tap(input, 'P', true);
    Tap(input, 'R', true);
    load(original);
    CHECK(input.PollCameraCommands().empty());
    CheckLog(cfg.GetConfigDirPath(), {"lock.binding enabled=1 origin=default", "conflict=move_left", "conflict=tilt_left",
        "roll.binding source=config outcome=enabled origin=default", "freeze.binding source=config outcome=enabled origin=default",
        "reason=rebind", "reason=keyboard_disabled", "reason=conflict action=reset_settings",
        "trace.binding source=config outcome=enabled origin=default", "trace.mark source=key outcome=ignored reason=conflict",
        "freeze.cycle source=key outcome=ignored reason=conflict action=tilt_left"});
}

void LogStress(const fs::path& dir) {
    LOG_INFO("previous.marker");
    Logger::Shutdown();
    Logger::InitFile(dir, "stress-build");
    CHECK(Read(dir / "log.previous.txt").find("previous.marker") != std::string::npos);
    for (int i = 0; i < 5000; ++i) LOG_INFO("burst i=%d", i);
    CheckLog(dir, {"Z [INFO] session.start id=", "build=stress-build", "log.loss dropped=4744"});
    const std::string large(500, 'x');
    std::thread concurrent([] { for (int i = 0; i < 5000; ++i) LOG_WARN("concurrent i=%d", i); });
    for (int batch = 0; batch < 32; ++batch) {
        for (size_t i = 0; i < Logger::QueueLimit; ++i) LOG_INFO("long %s", large.c_str());
        Logger::Drain();
        CHECK(Logger::GetLogLines().size() <= Logger::HistoryLimit);
    }
    concurrent.join();
    Logger::Shutdown();
    CHECK(fs::file_size(dir / "log.txt") <= Logger::FileLimit);
    const auto log = Read(dir / "log.txt");
    CHECK(log.find("session.stop") != std::string::npos && log.find("disk_skipped=0") == std::string::npos);
    Logger::InitFile(dir, "last-build");
    LOG_INFO("shutdown.drain");
    Logger::Shutdown();
    CHECK(Read(dir / "log.previous.txt") == log);
    CHECK(Read(dir / "log.txt").find("shutdown.drain") != std::string::npos);
}

struct LiveOptions {
    GameData::OptionData options{};
    GameData::Window window{};
    GameData::GameDataMan data{};
    GameData::GameDataMan* dataPtr = &data;
    GameData::Window* windowPtr = &window;
    LiveOptions() {
        options.HUD = 2;
        window.AA = 3;
        window.motionBlur = 1;
        data.optionData = &options;
        // The production accessors see only pointers to these test-owned structures.
        GameDataManager::GameDataMan.address = reinterpret_cast<uintptr_t>(&dataPtr);
        GameDataManager::Window.address = reinterpret_cast<uintptr_t>(&windowPtr);
    }
};

void OptionsCycle(const fs::path& dir) {
    LiveOptions live;
    CameraRig rig;
    rig.camera.Toggle(&rig.rend);
    rig.camera.Initialize(dir);
    rig.camera.Toggle(&rig.rend);
    CHECK(live.options.HUD == 0 && live.window.AA == 3 && live.window.motionBlur == 1);
    const auto path = dir / "option_data.v2.bak";
    CHECK(Read(path)[4] == 1);
    fs::last_write_time(path, fs::file_time_type::clock::now() - 3h);
    const auto stamp = fs::last_write_time(path);
    for (int i = 0; i < 2000; ++i) rig.Tick();
    rig.camera.OnConfigReload();
    CHECK(fs::last_write_time(path) == stamp);
    live.data.optionData = nullptr;
    rig.camera.Toggle(&rig.rend);
    CHECK(Read(path)[4] == 1);
    rig.camera.Toggle(&rig.rend);
    live.data.optionData = &live.options;
    rig.Tick();
    CHECK(live.options.HUD == 0 && Read(path)[5] == 2);
    rig.camera.DisableCamera();
    CHECK(live.options.HUD == 2 && Read(path)[4] == 0);
    const auto restored = fs::last_write_time(path);
    for (int i = 0; i < 2000; ++i) rig.Tick();
    CHECK(fs::last_write_time(path) == restored);
    CheckLog(dir, {"settings.wait option=hud", "settings.retry option=hud", "settings.recover option=hud outcome=restored"});
}

void Recovery(const fs::path& dir) {
    LiveOptions live;
    {
        GameStateManager first;
        first.InitializeOptions(dir);
        first.ConfigureOptions(true, false, false);
        CHECK(live.options.HUD == 0);
    }
    live.window.AA = 1;
    live.window.motionBlur = 3;
    GameStateManager second;
    second.InitializeOptions(dir);
    live.dataPtr = nullptr;
    for (int i = 0; i < 100; ++i) second.UpdateOptions();
    CHECK(live.options.HUD == 0);
    live.dataPtr = &live.data;
    second.UpdateOptions();
    CHECK(live.options.HUD == 2 && live.window.AA == 1 && live.window.motionBlur == 3);
    second.ConfigureOptions(true, true, true);
    CHECK(!live.options.HUD && !live.window.AA && !live.window.motionBlur);
    live.options.HUD = 2;  // already correct
    live.windowPtr = nullptr;
    second.ConfigureOptions(false, false, false);
    const auto path = dir / "option_data.v2.bak";
    CHECK(Read(path)[4] == 6);
    live.windowPtr = &live.window;
    live.window.AA = 2;  // externally changed
    second.UpdateOptions();
    CHECK(live.window.AA == 2 && live.window.motionBlur == 3 && Read(path)[4] == 0);
    CheckLog(dir, {"outcome=already_equal", "outcome=external_change_preserved", "settings.retry option=motion_blur"});
}

void InvalidOptions(const fs::path& dir) {
    LiveOptions live;
    const auto legacy = dir / "option_data.bak";
    const auto path = dir / "option_data.v2.bak";
    std::ofstream(legacy) << "1230";
    GameStateManager first;
    first.InitializeOptions(dir);
    live.options.HUD = 0;
    first.UpdateOptions();
    CHECK(live.options.HUD == 0 && Read(legacy) == "1230" && !fs::exists(path));
    live.options.HUD = 2;
    first.ConfigureOptions(true, false, false);
    const auto good = Read(path);
    auto broken = good;
    broken[5] = 3;
    broken[9] = static_cast<char>(~3);
    for (const auto& data : {good.substr(0, 4), broken, good + "x", std::string(12, '0')}) {
        std::ofstream(path, std::ios::binary) << data;
        GameStateManager invalid;
        invalid.InitializeOptions(dir);
        invalid.UpdateOptions();
        invalid.ConfigureOptions(true, true, true);
        CHECK(live.options.HUD == 0 && live.window.AA == 3 && live.window.motionBlur == 1 && Read(path) == data);
    }
    CheckLog(dir, {"settings.legacy action=preserved", "reason=invalid_record"});
}

void BackupFailure(const fs::path& dir) {
    LiveOptions live;
    GameStateManager manager;
    manager.InitializeOptions(dir);
    const auto path = dir / "option_data.v2.bak";
    const auto temp = dir / "option_data.v2.bak.tmp";
    fs::create_directory(temp);
    manager.ConfigureOptions(true, true, true);
    CHECK(live.options.HUD == 2 && live.window.AA == 3 && live.window.motionBlur == 1);
    fs::remove(temp);
    manager.ConfigureOptions(true, false, false);
    CHECK(live.options.HUD == 0 && Read(path)[4] == 1);
    fs::create_directory(temp);
    manager.ConfigureOptions(false, false, false);
    CHECK(live.options.HUD == 2 && Read(path)[4] == 1);
    fs::remove(temp);
    manager.UpdateOptions();
    CHECK(Read(path)[4] == 1);
    manager.ConfigureOptions(false, false, false);
    CHECK(Read(path)[4] == 0);
    CheckLog(dir, {"settings.backup stage=open", "settings.backup outcome=committed mask=0"});
}

struct BackupRig {
    LiveOptions live;
    SettingsBackup backup;
    fs::path path;
    HANDLE held = INVALID_HANDLE_VALUE;
    explicit BackupRig(const fs::path& dir) : path(dir / "option_data.v2.bak") {
        backup.Initialize(dir);
        Request(1);
        Request(0);
        CHECK(Read(path)[4] == 0 && live.options.HUD == 2 && !backup.HasWork());
    }
    ~BackupRig() { Unlock(); }
    void Lock() {
        held = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        CHECK(held != INVALID_HANDLE_VALUE);
    }
    void Unlock() {
        if (held != INVALID_HANDLE_VALUE) CloseHandle(held);
        held = INVALID_HANDLE_VALUE;
    }
    void Tick(bool hud = true, bool window = true) {
        backup.Update(hud ? &live.options : nullptr, window ? &live.window : nullptr);
    }
    void Request(unsigned mask, bool hud = true, bool window = true) {
        backup.Request(mask & 1, mask & 2, mask & 4);
        Tick(hud, window);
    }
    void Settle(bool hud = true, bool window = true) {
        for (int tick = 0; backup.HasWork() && tick < 120; ++tick) {
            Tick(hud, window);
            backup.Pump();
        }
        CHECK(!backup.HasWork());
    }
};

void BackupContention(const fs::path& dir) {
    BackupRig rig(dir);
    auto& live = rig.live;
    rig.Lock();
    rig.Request(7, true, false);
    CHECK(live.options.HUD == 2 && rig.backup.HasWork());
    rig.Unlock();
    rig.Tick(false);
    rig.backup.Pump();
    CHECK(Read(rig.path)[4] == 0); // First update is backoff.
    rig.Tick(false);
    CHECK(Read(rig.path)[4] == 0); // Camera only queued the second update's commit.
    rig.backup.Pump();
    CHECK(Read(rig.path)[4] == 6 && live.window.AA == 3 && live.window.motionBlur == 1);
    rig.Tick(false);
    CHECK(!live.window.AA && !live.window.motionBlur && rig.backup.HasWork());
    rig.Settle();
    CHECK(!live.options.HUD && Read(rig.path)[4] == 7);
    rig.Request(0);
    CHECK(live.options.HUD == 2 && live.window.AA == 3 && live.window.motionBlur == 1);
    rig.Lock();
    rig.Request(7, false, true);
    rig.Unlock();
    rig.Settle(true, false);
    CHECK(live.options.HUD == 0 && live.window.AA == 3 && live.window.motionBlur == 1);
    CHECK(Read(rig.path)[4] == 1);
    rig.Request(0);
    CHECK(live.options.HUD == 2 && Read(rig.path)[4] == 0);

    // A window that never appeared during contention cannot trigger a late suppression.
    rig.Lock();
    rig.Request(7, true, false);
    rig.Unlock();
    rig.Settle(true, false);
    rig.Tick();
    CHECK(live.options.HUD == 0 && live.window.AA == 3 && live.window.motionBlur == 1);
    rig.Request(0);

    const auto temp = dir / "option_data.v2.bak.tmp";
    HANDLE blocked = CreateFileW(temp.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(blocked != INVALID_HANDLE_VALUE);
    rig.Request(1);
    CHECK(CloseHandle(blocked));
    CHECK(live.options.HUD == 2 && rig.backup.HasWork());
    rig.Settle();
    CHECK(!live.options.HUD && Read(rig.path)[4] == 1);
    rig.Request(0);
    CheckLog(dir, {"settings.backup stage=replace error=", "transient=1", "delay_updates=2",
        "delay_updates=4", "outcome=success", "outcome=deferred reason=unavailable", "outcome=exhausted",
        "unavailable=6", "settings.backup stage=open error=32"});
}

void BackupCancel(const fs::path& dir) {
    BackupRig rig(dir);
    auto& live = rig.live;
    for (int finish = 0; finish < 3; ++finish) {
        rig.Lock();
        rig.Request(1);
        rig.Unlock();
        if (finish) { rig.Tick(); rig.Tick(); }
        if (finish == 2) rig.backup.Pump(); // Commit finished, camera has not observed it.
        rig.Request(0);
        rig.Settle();
        CHECK(live.options.HUD == 2 && Read(rig.path)[4] == 0);
    }
    rig.Lock();
    rig.Request(1);
    rig.Unlock();
    rig.Request(2);
    rig.Settle();
    CHECK(live.options.HUD == 2 && !live.window.AA && Read(rig.path)[4] == 2);
    rig.Request(0);
    rig.Lock();
    rig.Request(7);
    rig.Unlock();
    live.options.HUD = 1;
    rig.Tick();
    rig.Tick();
    rig.backup.Pump();
    live.window.AA = 2;
    rig.Settle();
    CHECK(live.options.HUD == 1 && live.window.AA == 2 && !live.window.motionBlur);
    CHECK(Read(rig.path)[4] == 4);
    rig.Request(0);
    CHECK(live.options.HUD == 1 && live.window.AA == 2 && live.window.motionBlur == 1);

    // Even the fourth, final commit may be superseded before the camera sees it.
    rig.Lock();
    rig.Request(1);
    for (int interval : {2, 4, 8}) {
        for (int j = 0; j < interval; ++j) { rig.Tick(); rig.backup.Pump(); }
        rig.Tick();
    }
    rig.Unlock();
    for (int j = 0; j < 16; ++j) rig.Tick();
    rig.backup.Pump();
    CHECK(Read(rig.path)[4] == 1 && live.options.HUD == 1);
    live.options.HUD = 2;
    rig.Settle();
    CHECK(Read(rig.path)[4] == 0 && live.options.HUD == 2);

    rig.Lock();
    rig.Request(1);
    rig.Unlock();
    auto* inaccessible = VirtualAlloc(nullptr, sizeof(GameData::OptionData), MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS);
    CHECK(inaccessible);
    rig.backup.Update(static_cast<GameData::OptionData*>(inaccessible), nullptr);
    CHECK(VirtualFree(inaccessible, 0, MEM_RELEASE));
    CHECK(!rig.backup.HasWork() && live.options.HUD == 2 && Read(rig.path)[4] == 0);

    // A replacement request arrives after the last failed write, before it is consumed.
    rig.Lock();
    rig.Request(1);
    for (int interval : {2, 4, 8, 16}) {
        for (int j = 0; j < interval; ++j) { rig.Tick(); rig.backup.Pump(); }
        if (interval != 16) rig.Tick();
    }
    rig.Unlock();
    rig.Request(2);
    rig.Settle();
    CHECK(live.options.HUD == 2 && live.window.AA == 0 && Read(rig.path)[4] == 2);
    rig.Request(0);
    CHECK(live.window.AA == 2 && Read(rig.path)[4] == 0);
    CheckLog(dir, {"outcome=cancelled reason=request", "option=hud reason=live_changed", "option=aa reason=live_changed",
        "outcome=reconcile reason=superseded", "option=hud reason=invalid_field", "outcome=new_request pending=2"});
}

void BackupBudget(const fs::path& dir) {
    BackupRig rig(dir);
    rig.Lock();
    rig.Request(7);
    for (int interval : {2, 4, 8, 16}) {
        for (int tick = 0; tick < interval; ++tick) {
            CHECK(rig.backup.HasWork());
            rig.Tick();
            rig.backup.Pump();
        }
        rig.Tick(); // Consume failed completion and schedule the next delay.
    }
    CHECK(!rig.backup.HasWork());
    rig.Unlock();
    const auto stamp = fs::last_write_time(rig.path);
    for (int i = 0; i < 2000; ++i) { rig.Tick(); rig.backup.Pump(); }
    CHECK(fs::last_write_time(rig.path) == stamp && Read(rig.path)[4] == 0);
    CHECK(rig.live.options.HUD == 2 && rig.live.window.AA == 3 && rig.live.window.motionBlur == 1);
    CheckLog(dir, {"outcome=exhausted attempts=4", "delay_updates=16", "elapsed_ms="});
    const auto log = Read(dir / "log.txt");
    size_t failures = 0;
    for (size_t i = 0; (i = log.find("stage=replace", i)) != std::string::npos; ++i) ++failures;
    CHECK(failures == 5);
    rig.Request(7);
    CHECK(Read(rig.path)[4] == 7 && !rig.live.options.HUD && !rig.live.window.AA && !rig.live.window.motionBlur);
    rig.Request(0);
    CHECK(SetFileAttributesW(rig.path.c_str(), FILE_ATTRIBUTE_READONLY));
    rig.Request(1);
    CHECK(!rig.backup.HasWork() && rig.live.options.HUD == 2 && Read(rig.path)[4] == 0);
    CHECK(SetFileAttributesW(rig.path.c_str(), FILE_ATTRIBUTE_NORMAL));
    SettingsBackup missing;
    missing.Initialize(dir / "absent");
    missing.Request(true, false, false);
    missing.Update(&rig.live.options, nullptr);
    CHECK(!missing.HasWork() && rig.live.options.HUD == 2 && !fs::exists(dir / "absent"));
    CheckLog(dir, {"transient=0"});
}

void BackupCleanup(const fs::path& dir) {
    BackupRig rig(dir);
    rig.Request(7);
    rig.Lock();
    rig.Request(0);
    CHECK(rig.live.options.HUD == 2 && rig.live.window.AA == 3 && rig.live.window.motionBlur == 1);
    CHECK(rig.backup.HasWork() && Read(rig.path)[4] == 7);
    rig.live.options.HUD = 1;
    rig.live.window.motionBlur = 0;
    rig.Unlock();
    rig.Settle(false, false);
    CHECK(Read(rig.path)[4] == 0 && rig.live.options.HUD == 1 && !rig.live.window.motionBlur);
    SettingsBackup clean;
    clean.Initialize(dir);
    CHECK(!clean.HasWork());
    rig.Request(1);
    rig.Lock();
    rig.Request(0);
    rig.Unlock();
    rig.backup.Shutdown();
    CHECK(rig.live.options.HUD == 1 && Read(rig.path)[4] == 0);

    // Exercise the worker forwarding API and disable after a commit but before the next update.
    GameStateManager manager;
    manager.InitializeOptions(dir);
    rig.Lock();
    manager.ConfigureOptions(true, false, false);
    rig.Unlock();
    for (int i = 0; i < 2; ++i) {
        manager.UpdateOptions();
        manager.PumpOptionRetry();
    }
    CHECK(rig.live.options.HUD == 1 && Read(rig.path)[4] == 1);
    manager.ConfigureOptions(false, false, false);
    manager.FinishOptionRetry();
    CHECK(rig.live.options.HUD == 1 && Read(rig.path)[4] == 0);
    SettingsBackup restart;
    restart.Initialize(dir);
    CHECK(!restart.HasWork());
    CheckLog(dir, {"cleanup=1", "outcome=success", "outcome=shutdown"});
}

void BackupRestarts(const fs::path& dir) {
    LiveOptions live;
    size_t count = 0;
    auto settle = [&](SettingsBackup& backup) {
        for (int i = 0; backup.HasWork() && i < 120; ++i) {
            backup.Update(&live.options, &live.window);
            backup.Pump();
        }
        CHECK(!backup.HasWork());
    };
    for (int hud = 0; hud <= 2; ++hud) for (int aa = 0; aa <= 3; ++aa)
    for (int blur = 0; blur <= 3; ++blur) for (unsigned mask = 0; mask <= 7; ++mask) {
        live.options.HUD = hud;
        live.window.AA = aa;
        live.window.motionBlur = blur;
        SettingsBackup session;
        session.Initialize(dir);
        CHECK(!session.HasWork());
        session.Request(mask & 1, mask & 2, mask & 4);
        session.Update(&live.options, nullptr);
        session.Update(nullptr, &live.window);
        settle(session);
        CHECK(live.options.HUD == ((mask & 1) ? 0 : hud) && live.window.AA == ((mask & 2) ? 0 : aa)
              && live.window.motionBlur == ((mask & 4) ? 0 : blur));
        SettingsBackup recovered;
        recovered.Initialize(dir);
        recovered.Update(nullptr, nullptr);
        recovered.Update(nullptr, &live.window);
        recovered.Update(&live.options, nullptr);
        settle(recovered);
        CHECK(live.options.HUD == hud && live.window.AA == aa && live.window.motionBlur == blur);
        if (++count % 8 == 0) Logger::Drain();
    }
    CHECK(count == 384);
}
}

void SequencerTest(std::string_view test, const std::filesystem::path& dir);
void SceneTest(std::string_view test, const std::filesystem::path& dir);
void DirectorTest(std::string_view test, const std::filesystem::path& dir, const std::filesystem::path& config);

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    try {
        const std::string_view test = argv[1];
        if (test == "keybindings") {
            Keybindings(argv[2]);
        } else if (test == "director-pad") {
            // As in the keyboard case, Config owns the fixture logger.
            DirectorTest(test, {}, argv[2]);
        } else {
            // Windows recycles PIDs. Keep previous evidence intact and claim
            // the new directory atomically even during parallel CTest runs.
            const auto run=std::chrono::steady_clock::now().time_since_epoch().count();
            const auto root=fs::current_path()/"evidence";
            const auto name=std::format("{}-{}-{}",test,GetCurrentProcessId(),run);
            const auto dir=root/name;
            if (!fs::create_directories(dir))
                throw std::runtime_error("Evidence directory already exists: "+name);
            std::printf("test.evidence source=fixture run=%s\n",name.c_str());
            Logger::InitFile(dir, "offline-test");
            if (test == "movement-lock") MovementLock(dir);
            else if (test == "mixed-rotation") MixedRotation();
            else if (test == "locked-playback") LockedPlayback(dir);
            else if (test == "roll-reset") RollReset(dir);
            else if (test == "roll-replay") RollReplay(dir);
            else if (test == "roll-inertia") RollInertia(dir);
            else if (test == "command-order") CommandOrder(dir);
            else if (test == "freeze-targets") FreezeTargets(dir);
            else if (test == "freeze-config") FreezeConfig(dir);
            else if (test == "freeze-popup") FreezePopup(dir);
            else if (test == "flight-trace") Capture(dir);
            else if (test == "trace-export") Export(dir);
            else if (test == "visibility-reads") VisibilityReads(dir);
            else if (test == "visibility-grid") VisibilityGrid(dir);
            else if (test == "scenery-preview") SceneryPreview(dir);
            else if (test == "visibility-marks") VisibilityMarks(dir);
            else if (test == "visibility-command") VisibilityCommand(dir);
            else if (test == "visibility-capacity") VisibilityCapacity(dir);
            else if (test == "visibility-panel") VisibilityPanel(dir);
            else if (test.starts_with("scene-")) SceneTest(test, dir);
            else if (test == "log-stress") LogStress(dir);
            else if (test == "options-cycle") OptionsCycle(dir);
            else if (test == "options-recovery") Recovery(dir);
            else if (test == "options-invalid") InvalidOptions(dir);
            else if (test == "options-failure") BackupFailure(dir);
            else if (test == "options-contention") BackupContention(dir);
            else if (test == "options-cancel") BackupCancel(dir);
            else if (test == "options-budget") BackupBudget(dir);
            else if (test == "options-cleanup") BackupCleanup(dir);
            else if (test == "options-restarts") BackupRestarts(dir);
            else if (test == "sequence-blender") SequencerTest(test, argv[2]);
            else if (test.starts_with("sequence-")) SequencerTest(test, dir);
            else if (test.starts_with("director-")) DirectorTest(test, dir, argv[2]);
            else return 2;
        }
        Logger::Shutdown();
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s failed: %s\n", argv[1], e.what());
        Logger::Shutdown();
        return 1;
    }
}
