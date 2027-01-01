// Owned offline fixtures. No game, DLL loading, or installed hooks.
#include "hook/shot_visibility.cpp"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <vector>
#include <string_view>
#include <thread>

#define CHECK(test) do { if (!(test)) { std::printf("shot visibility line %d: %s\n",__LINE__,#test); return 1; } } while (0)

namespace ShotVisibility {
// Optional read-only check. Resolve raw PE sections without loading the image.
int CheckFile(const wchar_t* path) {
    std::ifstream file(std::filesystem::path(path), std::ios::binary);
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    CHECK(file.read((char*)&dos, sizeof dos) && dos.e_magic == IMAGE_DOS_SIGNATURE);
    CHECK(file.seekg(dos.e_lfanew) && file.read((char*)&nt, sizeof nt));
    CHECK(nt.Signature == IMAGE_NT_SIGNATURE && nt.FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64);
    CHECK(nt.FileHeader.SizeOfOptionalHeader == sizeof nt.OptionalHeader && nt.FileHeader.NumberOfSections <= 96);
    std::vector<IMAGE_SECTION_HEADER> sections(nt.FileHeader.NumberOfSections);
    CHECK(file.read((char*)sections.data(), sections.size()*sizeof sections.front()));
    auto check = [&](uintptr_t reject) {
        return Layout::Check(nt.OptionalHeader.ImageBase, [&](uintptr_t rva, void* dest, size_t count) {
            if (reject == rva) return false;
            for (const auto& section : sections) {
                if (rva < section.VirtualAddress) continue;
                auto offset = rva - section.VirtualAddress;
                if (offset+count > section.SizeOfRawData) continue;
                return bool(file.seekg(section.PointerToRawData + offset) && file.read((char*)dest, count));
            }
            return false;
        });
    };
    unsigned mask = check(0);
    std::printf("read-only PE layout mask=%u models=%u pickups=%u\n", mask, mask & Characters, mask & Pickups);
    CHECK(mask == Mask);
    CHECK(check(Layout::ModelSubmit) == Pickups);
    CHECK(check(Layout::Visible) == Characters);
    CHECK(check(Layout::Unlink) == Characters);
    CHECK(check(Layout::Particle.table+0x20) == Characters);
    CHECK(check(0x55bb20) == Characters);
    return 0;
}

namespace {
constexpr uintptr_t Base = 0x140000000;
template<size_t N> struct alignas(8) Data {
    unsigned char bytes[N]{};
    uintptr_t address() const { return uintptr_t(bytes); }
    template<class T> void put(size_t offset, T value) {
        if (offset+sizeof value > N) std::abort();
        std::memcpy(bytes+offset, &value, sizeof value);
    }
};
using Actor = Data<0x650>;
using Model = Data<0x20>;
using Node = Data<0xd0>;
using Owner = Data<0x88>;
using Display = Data<8>;
static Data<0x1f1e0> world;
uintptr_t slot;
GameData::Players players;
Actor local, enemy, npc, other;
Data<0x108> gear;
Model body, armor, weapon, foe, humanoid, scenery;
Display primary, suit, sword, soldier, visitor, rock;
uintptr_t list[]{local.address(), enemy.address(), npc.address(), other.address(), 0};
std::atomic<unsigned> submitted{};
unsigned toggled{}, removed{};
bool Native(void* address) { return (((Node*)address)->bytes[0xc8] & 1) != 0; }
void Set(void* address, bool value) {
    auto& flags = ((Node*)address)->bytes[0xc8];
    flags = (flags & ~1u) | unsigned(value);
    ++toggled;
}
void Sink(void*,void*) { ++submitted; }
void Gone(void*) { ++removed; }
bool Skipped(Display& display) {
    unsigned prev = submitted;
    OnModel(&display, nullptr);
    return prev == submitted;
}
void Link(Model& model, Display& display) {
    display.put(0, Base + Layout::Display);
    model.put(0x18, display.address());
}
void Setup() {
    slot = world.address();
    worldSlot = uintptr_t(&slot);
    image = Base;
    players.player0 = (GameData::ChrIns*)&local;
    world.put(0x10ef8, uintptr_t(&players));
    world.put(0x1f1c8, uintptr_t(list));
    world.put(0x1f1d0, uintptr_t(std::end(list)));
    local.put(0, Base + Layout::Player);
    local.put(0x50, body.address());
    local.put(0x648, gear.address());
    gear.put(0, Base + Layout::Assembly);
    gear.put(0x28, armor.address());
    gear.put(0x28+26*8, weapon.address());
    enemy.put(0, Base + Layout::Enemy);
    enemy.put(0x50, foe.address());
    npc.put(0, Base + Layout::Player);
    npc.put(0x50, humanoid.address());
    other.put(0x50, scenery.address());
    Link(body, primary); Link(armor, suit); Link(weapon, sword);
    Link(foe, soldier); Link(humanoid, visitor); Link(scenery, rock);
    supported = Mask;
    submit = Sink; query = Native; setParticle = setAuxiliary = Set; unlinkNode = Gone;
}
void Configure(unsigned mask) {
    Camera(true);
    for (auto target : {Pickups, Local, Others})
        if (bool(state.load() & target) != bool(mask & target)) Select(target, bool(mask & target));
    Pump();
}
void Emitter(Node& node, Owner& owner, Layout::Emitter type = Layout::Particle) {
    node.put(0, Base + type.table);
    node.put(0x18, owner.address());
    node.put(0xc8, 0x81u);
    owner.put(0, 6101u);
    owner.put(0x80, 3u);
}
bool Logged(std::string_view text) {
    Logger::Drain();
    for (auto& line : Logger::GetLogLines()) if (line.find(text) != std::string::npos) return true;
    return false;
}
}

int Test() {
    Attach(false, Base, 0);
    CHECK(supported == 0 && !Select(Local, true));
    CHECK(!Layout::Check(Base, [](uintptr_t, void*, size_t) { return false; }));
    CHECK(Logged("layout=0 ready=0 default=0"));
    Setup();
    Node item;
    Owner owner;
    Emitter(item, owner);
    constexpr auto tick = Layout::Particle.queryReturn;
    CHECK(!Select(Pickups, true));
    Configure(0);
    CHECK(!(state.load() & Mask) && !metrics.scans && !pending);
    CHECK(!Skipped(primary) && Visibility(&item, tick) && !toggled && !metrics.queries);
    for (unsigned mask = 0; mask <= Mask; ++mask) {
        Configure(mask);
        CHECK((state.load() & Mask) == mask);
        CHECK(Skipped(primary) == bool(mask & Local));
        CHECK(Skipped(suit) == bool(mask & Local));
        CHECK(Skipped(sword) == bool(mask & Local));
        CHECK(Skipped(soldier) == bool(mask & Others));
        CHECK(Skipped(visitor) == bool(mask & Others));
        CHECK(!Skipped(rock));
        CHECK(Visibility(&item, tick) == !(mask & Pickups));
        CHECK(Visibility(&item, tick) == !(mask & Pickups));
        CHECK(item.bytes[0xc8] == (0x81u ^ (mask & 1u)));
        CHECK(owner.bytes[0x80] == 3 && pending == (mask & 1u));
    }
    Camera(false);
    CHECK(!Skipped(primary) && !Skipped(soldier) && Visibility(&item, tick));
    CHECK(!pending && toggled == 8);
    Camera(true);
    CHECK(!(state.load() & Mask));
    Configure(Pickups);
    for (auto type : {Layout::Particle, Layout::Auxiliary}) {
        Emitter(item, owner, type);
        CHECK(Visibility(&item, 0) && !pending);
        item.put(0xc8, 0x80u);
        CHECK(!Visibility(&item, type.queryReturn) && !pending);
        Configure(0);
        CHECK(!Visibility(&item, type.queryReturn));
        Configure(Pickups);
        item.put(0xc8, 0x81u);
        owner.put(0x80, 0u);
        CHECK(Visibility(&item, type.queryReturn) && !pending);
        owner.put(0x80, 3u);
        for (auto id : {0, 1, 499, 505, 507, 6099, 6104, 6111, 6204, 6211, 6304, 6400, 99999}) {
            owner.put(0, id);
            CHECK(Visibility(&item, type.queryReturn) && !pending);
        }
        for (auto id : {500,501,502,503,504,506,6100,6101,6102,6103,6109,6110,6200,6201,6202,6203,6210,6300,6301,6302,6303}) {
            owner.put(0, id);
            CHECK(!Visibility(&item, type.queryReturn) && pending == 1);
            OnUnlink(&item);
            CHECK(!pending);
            item.put(0xc8, 0x81u);
        }
        CHECK(removed > 0);
        CHECK(!Visibility(&item, type.queryReturn));
        // Parent suppressed the effect independently. Unchecking must not reveal it.
        owner.put(0x80, 0u);
        Configure(0);
        CHECK(!Visibility(&item, type.queryReturn) && !pending);
        Configure(Pickups);
    }
    Emitter(item, owner);
    CHECK(!Visibility(&item, Layout::DrawReturn) && Native(&item) && !pending);
    item.put(0x18, uintptr_t(0x10000));
    CHECK(Visibility(&item, tick) && metrics.invalid > 0);
    Emitter(item, owner);
    item.put(0, uintptr_t(1234));
    CHECK(Visibility(&item, tick) && !pending);
    Emitter(item, owner);
    for (auto& ticket : tickets) ticket.store(1);
    CHECK(Visibility(&item, tick) && !pending && metrics.full == 1);
    for (auto& ticket : tickets) ticket.store(0);
    CHECK(!Visibility(&item, tick));
    heartbeat = 0;
    CHECK(Visibility(&item, tick) && !pending);
    Configure(Mask);
    players.player1 = (GameData::ChrIns*)&enemy;
    Scan(state, GetTickCount64());
    CHECK(status == Status::Multiplayer && !Skipped(primary) && Visibility(&item, tick));
    players.player1 = nullptr;
    auto scan = [] { Scan(state, GetTickCount64()); };
    slot = 0; scan();
    CHECK(status == Status::NoPlayer && !Skipped(soldier));
    slot = world.address();
    const auto originalEnd = uintptr_t(std::end(list));
    world.put(0x1f1d0, uintptr_t(list)-8);
    scan();
    CHECK(status == Status::ReadFailure && !Skipped(soldier));
    auto excess = uintptr_t(list)+(ActorLimit+1)*8;
    world.put(0x1f1d0, excess);
    scan();
    CHECK(status == Status::Capacity && !Skipped(primary));
    world.put(0x1f1d0, originalEnd);
    list[1] = 0x10000; scan();
    CHECK(Skipped(primary) && !Skipped(soldier) && metrics.failed);
    list[1] = enemy.address();
    scan();
    CHECK(Skipped(soldier));
    // Both spare banks busy. Preserve the last fresh snapshot for this shot.
    for (auto& bank : buffers) ++bank.readers;
    scan();
    CHECK(Skipped(soldier) && metrics.busy);
    for (auto& bank : buffers) --bank.readers;
    CHECK(Select(Pickups, false));
    CHECK(Skipped(primary) && Skipped(soldier));
    CHECK(Select(Pickups, true));
    permittedUntil = 0;
    CHECK(!Skipped(soldier) && metrics.stale);
    scan();
    CHECK(!Visibility(&item, tick));
    const auto previous = toggled;
    for (int i=0; i<50000; ++i) {
        if (!(i % 1024)) { Camera(true); scan(); }
        CHECK(!Visibility(&item, tick) && Skipped(primary));
    }
    CHECK(toggled == previous);
    Camera(false);
    CHECK(Visibility(&item, tick) && !pending);
    Pump();
    CHECK(Logged("source=menu target=pickups hide=1 result=accepted"));
    CHECK(Logged("source=menu target=enemies_npcs"));
    CHECK(Logged("source=menu target=player"));
    CHECK(Logged("source=camera_off"));
    CHECK(Logged("visibility.pickups source=worker"));
    CHECK(Logged("player_skipped=") && Logged("restored=") && Logged("placed="));
    CHECK(Logger::GetLogLines().size() < Logger::QueueLimit);

    // Alternate banks while several renderers read the same world. Any gap
    // during publication would submit a visible player or enemy for one pass.
    Configure(Characters);
    auto oldCount = submitted.load();
    std::atomic<bool> go{};
    std::thread readers[3];
    for (auto& reader : readers) reader = std::thread([&] {
        while (!go.load()) std::this_thread::yield();
        for (int i = 0; i < 20000; ++i) {
            OnModel(&primary, nullptr);
            OnModel(&suit, nullptr);
            OnModel(&soldier, nullptr);
        }
    });
    go = true;
    for (int i = 0; i < 200; ++i) { Camera(true); scan(); }
    for (auto& reader : readers) reader.join();
    CHECK(submitted == oldCount);
    CHECK(lookupCost.samples > 0 && filterCost.samples > 0 && !modelCalls.count && !unlinkCalls.count);
    Report("fixture");
    CHECK(Logged("visibility.cost source=fixture sample_every=256"));
    CHECK(Logged("pending=0 placed=") && Logged("capacity_drops=2"));
    CHECK(Logged("source=fixture status=ready mask=6"));
    Camera(false);
    Pump();

    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1100,900};
    io.DeltaTime = 1.1f;
    unsigned char* pixels{}; int width{}, height{};
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    for (auto scale : {1.f,1.5f,2.f}) {
        ImGui::GetStyle().FontScaleDpi = scale;
        for (int i=0; i<2; ++i) {
            ImGui::NewFrame();
            ImGui::SetNextWindowSize({420,750});
            ImGui::Begin("Features", nullptr, ImGuiWindowFlags_NoSavedSettings);
            ImGui::SetNextItemOpen(true);
            Panel();
            CHECK(ImGui::GetItemRectMax().x <= ImGui::GetWindowPos().x + ImGui::GetWindowSize().x);
            ImGui::End();
            ImGui::Render();
            Camera(true);
        }
    }
    // Drive the actual widgets, including mixed selections and a disabled click.
    io.DeltaTime = 1.f/60;
    auto frame = [&](int row, bool down) {
        const auto h = 26.f + ImGui::GetStyle().FramePadding.y*2;
        const auto interval = h + ImGui::GetStyle().ItemSpacing.y;
        io.AddMousePosEvent(54, 48 + h/2 + interval*row);
        io.AddMouseButtonEvent(0, down);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({40,40});
        ImGui::SetNextWindowSize({440,550});
        ImGui::Begin("Shot test", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar);
        ImGui::SetNextItemOpen(true);
        Panel();
        ImGui::End();
        ImGui::Render();
    };
    auto click = [&](int row) { frame(row, false); frame(row, true); frame(row, false); };
    frame(1,false);
    click(1);
    CHECK((state & Mask) == Pickups);
    click(2);
    CHECK((state & Mask) == (Pickups | Local));
    click(3);
    CHECK((state & Mask) == Mask);
    click(1);
    CHECK((state & Mask) == Characters);
    Camera(false);
    click(2);
    CHECK(!(state & Mask));
    ImGui::DestroyContext();
    CHECK(Logged("panel=Features/ShotVisibility") && Logged("dpi=2.00 narrow=0"));
    Detach(false);
    CHECK(!supported && !state && Logged("result=complete pending=0"));
    std::puts("Shot visibility: 8 combinations, 21 loot IDs x 2 emitters, restore, limits, 50000 repeated queries, 180000 concurrent submissions, 3 UI scales and clicks OK");
    return 0;
}
} // namespace ShotVisibility
int wmain(int argc, wchar_t** argv) {
    if (argc == 3 && std::wstring_view(argv[1]) == L"--layout")
        return ShotVisibility::CheckFile(argv[2]);
    return ShotVisibility::Test();
}
