// Test-only executable. No game, hooks or window. Exercise the production
// callbacks with local, owned fixtures for a single field and two resources.
#include "hook/grid_stream.cpp"
#include <cstdio>

namespace Grid {
static XZ* SimulatedProject(void*,XZ* out,const Point* in) {
    *out={48.5f+in->x/256.f,48.5f+in->z/256.f};
    return out;
}
#define EXPECT(q) do { if (!(q)) { std::printf("grid fixture failed line %d\n",__LINE__);return 1; } } while(0)
int Fixture() {
    struct Field {
        uint8_t unused[0xcd0]{};
        Header header{};
        Requests retained{};
        uint8_t gap[8]{};
        Point player{};
    } field{};
    static_assert(offsetof(Field,player)==0xdb0 && offsetof(Field,retained)==0xd18);
    struct Metadata { uint32_t padding[3]{},area=60; uint8_t gap[84]{}; XZ scale{256,256}; } meta;
    static_assert(offsetof(Metadata,scale)==0x64);
    Node head{},home{},side{};
    const uintptr_t sentinel=uintptr_t(&head);
    head.nil=1;
    head.parent=uintptr_t(&home);
    home.left=side.left=side.right=sentinel;
    home.right=uintptr_t(&side);
    home.id=0x3c303000;
    side.id=home.id+0x100;
    field.header={uintptr_t(&meta),60,{},sentinel,2};
    project=SimulatedProject;
    stats.attached=true;
    Flight::Observation obs{};
    obs.mapStatus=Flight::MapStatus::Estimated;
    obs.playerBlock=Flight::Block{60,48,48,0};
    obs.cameraTile=Flight::Block{60,51,48,0};
    obs.player=float3{0,0,0};
    obs.camera=float3{710,200,0};
    Requests original{};
    original.Pin(side.id);
    bool replaced{};
    XZ output{};
    auto tick=[&](bool lose=false) {
        Sample(obs);
        Requests extra{};
        replaced=Select(uintptr_t(&field),&field.player,1,&original,extra);
        field.retained=replaced && !lose?extra:original;
        SimulatedProject(&meta,&output,&field.player);
        Resolve(&meta,&output,&field.player,&output);
    };
    for(int i=0;i<32;++i) tick();
    EXPECT(!replaced && State()==Ready && output.x==48.5f);
    stats.armed=true;
    tick();
    EXPECT(replaced && State()==Shifting && output.x==48.5f+710.f/256 && output.z==48.5f);
    EXPECT(original.count==1 && field.retained.Has(home.id) && field.player.x==0 && field.player.y==0);
    EXPECT(stats.redirected==1 && stats.protectedCount==2 && !stats.targetTracked);
    tick(true);
    EXPECT(!stats.armed && stats.rejected==1 && output.x==48.5f);
    for(int i=0;i<32;++i) tick();
    stats.armed=true;
    home.right=uintptr_t(&home);
    tick();
    EXPECT(!replaced && !stats.armed && output.x==48.5f);
    home.right=uintptr_t(&side);
    for(int i=0;i<32;++i) tick();
    stats.armed=true;
    obs.mapStatus=Flight::MapStatus::Haligtree;
    obs.playerBlock=Flight::Block{15,0,0,0};
    tick();
    EXPECT(!replaced && !stats.armed && State()==Interior && output.x==48.5f);
    Stop();
    EXPECT(!stats.armed && State()==Idle && stats.redirected==1);
    Report("fixture");
    Logger::Drain();
    auto records=Logger::GetLogLines();
    // No disk sink in this fixture. Drain also emits a disk warning.
    EXPECT(!records.empty() && records.front().find("grid.work source=fixture")!=std::string::npos);
    for(const auto& record:records) EXPECT(record.find("log.loss")==std::string::npos);
    EXPECT(records.size()>=2 && records.front().find("active_mean_us=")!=std::string::npos);
    std::string summary;
    for (auto& record:records)
        if (record.find("grid.stats source=fixture")!=std::string::npos) summary=record;
    EXPECT(summary.find("shifted=1 pins=2 tracked_target=0")!=std::string::npos);
    EXPECT(summary.find("peak_us=")!=std::string::npos);

    // Re-enter a field. Travel across three boundaries in either direction
    // and back, retaining the native center whenever both tiles coincide.
    obs.mapStatus=Flight::MapStatus::Estimated;
    obs.playerBlock=Flight::Block{60,48,48,0};
    obs.cameraTile=obs.playerBlock;
    obs.camera=float3{0,0,0};
    for (int i=0;i<32;++i) tick();
    EXPECT(State()==Ready);
    stats.armed=true;
    unsigned shifted=1;
    for (int direction:{1,-1}) for (int i=0;i<=1536;++i) {
        const int offset=direction*(i<=768 ? i : 1536-i);
        const int step=int(std::floor((offset+128)/256.));
        obs.cameraTile=Flight::Block{60,uint8_t(48+step),48,0};
        obs.camera=float3{float(offset),300,0};
        tick();
        EXPECT(stats.armed && replaced==(step!=0));
        EXPECT(output.x==48.5f+(step?offset/256.f:0) && output.z==48.5f);
        EXPECT(original.count==1 && field.player.x==0 && field.player.y==0);
        if(step) { ++shifted; EXPECT(field.retained.Has(home.id) && field.retained.Has(side.id)); }
    }
    EXPECT(stats.redirected==shifted);
    EXPECT(stats.activeCalls>=shifted && stats.walked>=2*shifted && stats.probes>6 && stats.hits>0);
    EXPECT(stats.comparisons>0 && stats.added==0 && stats.retired==0);
    auto& budget=SceneryBudget::control;
    budget.Configure(true);
    obs.camera=float3{256,0,0};
    obs.cameraTile=Flight::Block{60,49,48,0};
    tick();
    EXPECT(!replaced && !stats.armed && stats.budgetStops==1 && output.x==48.5f);
    EXPECT(std::string_view(StopLabel(stats.lastStop))=="budget");
    budget.Configure(false);
    for(int i=0;i<32;++i) tick();
    EXPECT(State()==Ready);
    stats.armed=true;
    snapshot.ms=GetTickCount64()-307;
    tick();
    EXPECT(!replaced && !stats.armed && (stats.lastStop.load()>>8)>=307);
    for(int i=0;i<32;++i) tick();
    EXPECT(!stats.armed && State()==Ready && std::string_view(StopLabel(stats.lastStop))=="camera timeout");
    Report("stalled");
    Logger::Drain();
    bool evidence=false;
    for (auto& line:Logger::GetLogLines())
        evidence|=line.find("grid.stop source=stalled")!=std::string::npos &&
                  line.find("camera timeout")!=std::string::npos;
    EXPECT(evidence);
    uint32_t invalid{};
    EXPECT(!Read(uintptr_t(1),invalid) && !Read(UINTPTR_MAX,invalid));
    EXPECT(!Read(uintptr_t(0x00007fffffffffff),invalid));
    obs.camera=float3{769,0,0};
    obs.cameraTile=Flight::Block{60,51,48,0};
    tick();
    EXPECT(!stats.armed && !replaced && State()==Outside && output.x==48.5f);
    Stop();
    obs.camera=float3{710,200,0};
    obs.cameraTile=Flight::Block{60,51,48,0};
    for (int i=0;i<32;++i) tick();
    stats.armed=stats.compact=true;
    tick();
    EXPECT(!stats.holding && !field.retained.Has(0x3c333000) && output.x>51);
    Node target{};
    target.id=0x3c333000;
    target.left=target.right=sentinel;
    side.right=uintptr_t(&target);
    field.header.count=3;
    tick();
    EXPECT(stats.holding && stats.holds==1 && field.retained.Has(target.id) && output.x==48.5f);
    EXPECT(original.count==1 && field.retained.Has(home.id) && stats.protectedCount==2);
    side.right=sentinel; field.header.count=2;
    tick();
    EXPECT(stats.fallback==1 && !stats.holding && output.x>51);
    side.right=uintptr_t(&target); field.header.count=3;
    tick();
    EXPECT(!stats.holding && !field.retained.Has(target.id) && output.x>51);
    obs.cameraTile=obs.playerBlock; obs.camera=float3{};
    tick();
    EXPECT(!replaced && !stats.holding);
    obs.cameraTile=Flight::Block{60,51,48,0}; obs.camera=float3{710,200,0};
    tick();
    EXPECT(stats.holding && field.retained.Has(target.id));
    tick(true);
    EXPECT(!stats.armed && !stats.holding && output.x==48.5f);
    Report("compact_fixture");
    Logger::Drain();
    bool compactLog=false;
    for (const auto& line: Logger::GetLogLines())
        compactLog|=line.find("grid.compact source=compact_fixture")!=std::string::npos &&
                    line.find("held=2 lost=1")!=std::string::npos;
    EXPECT(compactLog);
    // At 28 requests the normal camera projection must win over an optional
    // 29th tile. Losing that opportunity must not cost any player protection.
    for (int i=0;i<32;++i) tick();
    Requests full=original;
    EXPECT(full.Pin(home.id));
    while (full.count<28) EXPECT(full.Pin(0x3c242000+Id(full.count)*256));
    original=full;
    stats.armed=true;
    tick();
    EXPECT(stats.armed && !stats.holding && stats.unavailable==1 && output.x>51);
    EXPECT(field.retained.count==28 && field.retained.Covers(full) && !field.retained.Has(target.id));
    original={};
    EXPECT(original.Pin(side.id));
    tick();
    EXPECT(!stats.holding && stats.unavailable==1 && output.x>51);
    stats.compact=false;
    tick();
    stats.compact=true;
    tick();
    EXPECT(stats.holding && output.x==48.5f);
    budget.Configure(true);
    tick();
    EXPECT(!stats.armed && !stats.holding && !replaced && stats.budgetStops==2);
    budget.Configure(false);
    Stop();
    std::printf("grid sweep OK samples=3074 projected=%u over_limit=native log=ok\n",shifted-1);
    std::puts("grid integration OK projected=1 pins=2 lost_pin=native cycle=native m15=native stop=native");
    return 0;
}
}
int main() { return Grid::Fixture(); }
