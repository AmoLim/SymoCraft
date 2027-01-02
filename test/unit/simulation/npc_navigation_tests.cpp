// SPDX-License-Identifier: MIT AND Apache-2.0
// Symocraft npc-voxel-pathfinding @ 55f2d68c. Copyright (c) 2022 ACTOTG (LICENSE-MIT).
// Modified for standalone planning. New standalone checks and test adaptations are Apache-2.0 (LICENSE).

#include <symocraft/simulation/navigation.h>
#include <symocraft/physics/physics.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <fstream>
#include <stdexcept>
#include <limits>
#include <new>

// This executable is single-threaded. Arm one allocation only, and verify that
// the requested allocation was reached before checking the fallback result.
namespace {
    struct AllocationFault {
        bool armed{};
        std::size_t requested{},hit{};
    };
    thread_local AllocationFault fault;
}
void* operator new(std::size_t bytes) {
    if (fault.armed && (!fault.requested || fault.requested==bytes)) {
        fault.armed=false;
        fault.hit=bytes;
        throw std::bad_alloc();
    }
    if (auto* p=std::malloc(bytes ? bytes : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p,std::size_t) noexcept { std::free(p); }


namespace {
    using namespace SymoCraft;
    using namespace Simulation::Navigation;
    void Require(bool ok,const char* message) {
        if (!ok) throw std::runtime_error(message);
    }
    void TerrainChecks() {
        Terrain bridge(1,{-3,0,-2},{3,7,2},[](Cell c){
            return c.y==0 || c.y==3 ? Material::Solid : Material::Clear;
        });
        Require(Stand(bridge,{-1,1,-1})==Access::Open && Stand(bridge,{-1,4,-1})==Access::Open,
                "Negative/multi-level positions");
        Require(Stand(bridge,{-4,1,0})==Access::Blocked && Stand(bridge,{0,0,0})==Access::Blocked,
                "World and view bounds");
        const Bounds village{Center({0,1,0}),1.5f};
        Require(Stand(bridge,{2,1,0},village)==Access::Blocked && Stand(bridge,{2,1,0})==Access::Open,
                "Buildable terrain leaked outside home radius");
        Terrain fog(1,{-1,0,0},{2,4,0},[](Cell c){
            if (c.x==1) return Material::Unknown;
            return c.y==0 ? Material::Solid : Material::Clear;
        });
        Require(Stand(fog,{1,1,0})==Access::Unknown,"Assumed an unknown column was empty");
        try {
            Terrain huge(1,{0,0,0},{1000000,255,1000000},[](Cell){return Material::Clear;});
            throw std::runtime_error("Missing allocation bound");
        } catch (const std::length_error&) {}
    }
    void Edges() {
        const Cell a{0,1,0}, b{1,2,0};
        auto stair=[](int ceiling) {
            return Terrain(1,{-1,0,-1},{2,8,1},[=](Cell p){
                return p.y==0 || (p.x==1 && p.y==1) || p.y==ceiling ? Material::Solid : Material::Clear;
            });
        };
        const auto terrain=stair(7);
        Require(Traverse(terrain,a,b)==Access::Open && Traverse(terrain,b,a)==Access::Open,"One block stairs");
        Require(Traverse(stair(4),a,b)==Access::Blocked && Traverse(stair(4),b,a)==Access::Open,
                "Jump must clear ceiling, drop needs less clearance");
        Require(Traverse(terrain,a,b,Agent{.5f})==Access::Blocked,"Too slow for jump");
        Require(Traverse(terrain,a,{1,2,1})==Access::Blocked && Traverse(terrain,a,{2,1,0})==Access::Blocked,
                "Diagonal or gap jump");
        Terrain high(1,{0,0,0},{1,8,0},[](Cell p){
            return p.y<=2*p.x ? Material::Solid : Material::Clear;
        });
        Require(Traverse(high,a,{1,3,0})==Access::Blocked && Traverse(high,{1,3,0},a)==Access::Blocked,
                "Two block drop/climb");
    }
    void Planning() {
        Search search;
        const Cell start{0,1,0}, finish{4,1,0};
        const std::array goals{finish};
        auto corridor=[](bool hidden,bool wall){
            return std::make_shared<const Terrain>(1,Cell{0,0,0},Cell{4,6,0},[=](Cell p){
                if (hidden && p.x==2) return Material::Unknown;
                return p.y==0 || (p.x==2 && wall) ? Material::Solid : Material::Clear;
            });
        };
        for (bool wall : {false,true}) {
            search.Begin(corridor(true,wall),start,goals);
            search.Advance(100);
            Require(search.State()==Status::UnknownTerrain,"Unknown frontier leaked road information");
        }
        search.Begin(corridor(false,true),start,goals);
        search.Advance(100);
        Require(search.State()==Status::NoPath,"Solid enclosure");
        const auto line=corridor(false,false);
        search.Begin(line,start,{});
        Require(search.State()==Status::InvalidInput,"Empty goals");
        search.Begin(line,start,goals,{},Limits{3,10});
        search.Advance(100);
        Require(search.State()==Status::LimitReached,"Node limit");
        search.Begin(line,start,goals,{},Limits{10,2});
        search.Advance(100);
        Require(search.State()==Status::LimitReached,"Path limit");
        search.Begin(line,start,goals);
        Require(search.Advance(0)==0 && search.Advance(5)==5 && search.State()==Status::Pending,
                "Unbudgeted reconstruction");
        Require(search.Advance(100)==4 && search.TakePath().cost==40,"Known road");
        search.Begin(line,finish,goals);
        search.Advance(1);
        Require(search.TakePath().reversed.empty(),"Start at goal");
    }
    const Agent round_trip{2.f,{},true};
    unsigned Complete(Search& search,unsigned quantum=1) {
        unsigned total=0;
        while (search.State()==Status::Pending) {
            const auto spent=search.Advance(quantum);
            total+=spent;
            Require(spent && spent<=quantum && total<=8192+1024,"Invalid search progress or budget");
        }
        return total;
    }
    template<class Error, class Action>
    void Reject(Action action) {
        try { action(); } catch (const Error&) { return; }
        throw std::runtime_error("Expected rejection");
    }

    void CaptureChecks(const World::BlockDefinition& definition) {
        const Cell low{-1,199,0},high{1,205,0},start{-1,200,0},gap{0,200,0},goal{1,200,0};
        int samples=0;
        const Terrain::Source sample=[&](Cell){++samples; return Material::Clear;};
        Reject<std::invalid_argument>([&]{Terrain t(0,low,high,sample);});
        Reject<std::invalid_argument>([&]{Terrain t(1,low,high,{});});
        Reject<std::invalid_argument>([&]{Terrain t(1,high,low,sample);});
        Reject<std::invalid_argument>([&]{Terrain t(1,low,{1,256,0},sample);});
        Reject<std::invalid_argument>([&]{Terrain t(1,low,{1000001,205,0},sample);});
        Reject<std::length_error>([&]{Terrain t(1,{0,0,0},{131072,0,0},sample);});
        Reject<std::length_error>([&]{Terrain t(1,{0,0,0},{511,64,255},sample);});
        Require(!samples,"Invalid view sampled its source");
        Reject<std::logic_error>([&]{
            Terrain t(1,low,high,[](Cell)->Material {throw std::logic_error("Missing collision rule");});
        });

        auto world=World::VoxelWorld::Create(definition,{424242,2,false},nullptr,true);
        const auto stone=world->FindBlockId("stone").value();
        const auto water=world->FindBlockId("water_still").value();
        auto set=[&](Cell p,World::BlockId id) {
            Require(world->TryEdit({World::EditOperation::Set,p,id}).Accepted() &&
                    world->QueryBlock(p).block.block_id==id,"World edit did not take effect");
        };
        for (int x=-1;x<=1;++x) set({x,199,0},stone);
        auto masked=[&] {
            int visited=0;
            auto view=Terrain::Capture(*world,low,high,[](Cell p){return p.x!=0;},
                [&](Cell p,World::BlockId) {
                    Require(p.x!=0,"Hidden material reached the collision policy");
                    ++visited;
                    return false;
                });
            Require(visited==2 && view->At(gap)==Material::Unknown,"Incorrect capture mask");
            return view;
        };
        const auto first=masked(),road=Terrain::Capture(*world,low,high);
        Require(road->WorldId()==world->Identity() && road->Low()==low && road->High()==high &&
                road->At(low)==Material::Solid && road->At(high)==Material::Clear &&
                road->At({2,199,0})==Material::Forbidden,"Capture identity or inclusive bounds");
        const auto old=VillageMap::Build(road,round_trip);
        set(gap,stone);
        const auto temporary=Terrain::Capture(*world,low,high,{},[&](Cell p,World::BlockId){return p==gap;});
        Require(temporary->At(gap)==Material::Obstacle && Stand(*temporary,gap)==Access::Blocked &&
                Stand(*temporary,{0,201,0})==Access::Blocked,"Invalid temporary support");
        set({0,201,0},stone);
        Search search;
        for (const auto& view : {first,masked()}) {
            search.Begin(view,start,std::array{goal},round_trip,{},old);
            Complete(search);
            Require(!search.UsedGraph() && search.State()==Status::UnknownTerrain,"Hidden layout leaked");
        }
        const auto wall=Terrain::Capture(*world,low,high);
        search.Begin(wall,start,std::array{goal},round_trip,{},old);
        Complete(search);
        Require(!search.UsedGraph() && search.State()==Status::NoPath,"New wall used old graph");
        set(gap,water);
        set({0,201,0},water);
        Require(!world->DescribeBlock(water)->m_is_solid,"Water should be non-solid");
        const auto replaced=Terrain::Capture(*world,low,high);
        const auto forbidden=Terrain::Capture(*world,low,high,{},{},std::array{water});
        const std::array removed{World::HarvestTarget{world->Identity(),gap,{},{}}};
        Require(forbidden->Without(removed)->At(gap)==Material::Forbidden &&
                first->Without(removed)->At(gap)==Material::Unknown,"Removal opened a masked or forbidden cell");
        const auto closed=VillageMap::Build(wall,round_trip);
        search.Begin(replaced,start,std::array{goal},round_trip,{},closed);
        Complete(search);
        Require(!search.UsedGraph() && search.TakePath().cost==20,"Replacement retained stale topology");
        Require(world->QueryBlock(gap).block.block_id==water,"Planning edited the world");
        world.reset();
        Require(Stand(*road,gap)==Access::Open && wall->At(gap)==Material::Solid &&
                Stand(*forbidden,gap)==Access::Blocked,"Captured material changed with its source");
        search.Begin(road,start,std::array{goal},round_trip,{},old);
        Complete(search);
        Require(search.UsedGraph() && search.TakePath().cost==20,"Released source invalidated a search");
    }

    void MotionChecks() {
        static_assert(2*half_width==.55f && 2*half_height==1.8f);
        const Cell a{0,1,0},b{1,1,0},high{1,2,0};
        const auto flat=std::make_shared<const Terrain>(1,Cell{0,0,0},Cell{1,6,0},
            [](Cell p){return p.y==0 ? Material::Solid : Material::Clear;});
        const auto stair=std::make_shared<const Terrain>(1,Cell{0,0,0},Cell{1,6,0},
            [](Cell p){return p.y<=p.x ? Material::Solid : Material::Clear;});
        Terrain roof(1,{0,0,0},{1,6,0},[](Cell p){
            return p.y<=p.x || p.y==4 ? Material::Solid : Material::Clear;
        });
        Require(Traverse(*stair,a,high,Agent{1.83f})==Access::Blocked &&
                Traverse(*stair,a,high,Agent{1.84f})==Access::Open &&
                Traverse(*flat,a,b,Agent{20})==Access::Open && Traverse(*flat,a,b,Agent{20.01f})==Access::Blocked,
                "Speed or jump window mismatch");
        Require(Traverse(roof,high,a,round_trip)==Access::Blocked &&
                Traverse(roof,a,high)==Access::Blocked && Traverse(roof,high,a)==Access::Open,
                "Drop under low ceiling was assumed reversible");

        const Physics::AabbShape shape{{.55f,1.8f,.55f},glm::vec3(0)};
        auto move=[&](const Terrain& view,Cell from,Cell to,float speed) {
            Physics::TerrainCollisionQuery query{&view,[](const void* terrain,const Cell& p){
                return static_cast<const Terrain*>(terrain)->At(p)==Material::Solid;
            }};
            Physics::BodyState body{};
            body.position=Center(from);
            body.use_gravity=true;
            body=Physics::StepBody(body,shape,query).body;
            Require(body.on_ground,"Missing takeoff support");
            const bool jump=to.y>from.y;
            if (jump) body.velocity.y=jump_speed;
            bool airborne=false;
            const auto goal=Center(to);
            for (int i=0;i<160;++i) {
                const bool forward=!jump || body.position.y>goal.y+.01f || (airborne && body.on_ground);
                body.velocity.x=forward ? glm::clamp((goal.x-body.position.x)*120.f,-speed,speed) : 0.f;
                body=Physics::StepBody(body,shape,query).body;
                airborne|=!body.on_ground;
            }
            Require(airborne==(to.y!=from.y) && body.on_ground && glm::distance(body.position,goal)<.01f,
                    "StepBody trajectory or landing disagrees with planning");
            return body;
        };
        auto body=move(*flat,a,b,2);
        move(*stair,a,high,1.84f);
        move(*stair,a,high,2);
        move(*stair,high,a,2);
        move(roof,high,a,2);
        const auto hole=flat->Without(std::array{World::HarvestTarget{1,{1,0,0},{},{}}});
        Physics::TerrainCollisionQuery gap{hole.get(),[](const void* t,const Cell& p){
            return static_cast<const Terrain*>(t)->At(p)==Material::Solid;
        }};
        for (int i=0;i<10;++i) body=Physics::StepBody(body,shape,gap).body;
        Require(!body.on_ground && body.position.y<Center(b).y && Traverse(*hole,a,b)==Access::Blocked,
                "Missing support allowed a landing");

        const auto blocked=std::make_shared<const Terrain>(1,Cell{0,0,0},Cell{2,5,0},[](Cell p){
            if (p.x==1) return p.y==1 ? Material::Unknown : Material::Forbidden;
            return p.y==0 ? Material::Solid : Material::Clear;
        });
        Require(Traverse(*blocked,a,b)==Access::Blocked,"Unknown overrode a blocked support");
        Search search;
        search.Begin(blocked,a,std::array{Cell{2,1,0}});
        Complete(search);
        Require(search.State()==Status::NoPath,"Blocked edge reported as unknown");
        const Terrain unknown(1,{0,0,0},{1,5,0},[](Cell p){
            if (p.x) return Material::Unknown;
            return p.y==0 ? Material::Solid : Material::Clear;
        });
        Require(Traverse(unknown,a,b,Agent{2,{Center(a),.75f}})==Access::Blocked &&
                Traverse(unknown,a,b,Agent{2,{{},{},Cell{1,0,0}}})==Access::Blocked,
                "Unknown hid a definitive range or support exclusion");
    }

    void SearchLimits() {
        const auto line=std::make_shared<const Terrain>(1,Cell{0,0,0},Cell{8192,4,0},[](Cell p){
            return p.y==0 ? Material::Solid : Material::Clear;
        });
        const Cell start{0,1,0},goal{4,1,0};
        const std::array goals{goal};
        Search search;
        search.Begin({},start,goals);
        Require(search.State()==Status::InvalidInput,"Missing view accepted");
        const float nan=std::numeric_limits<float>::quiet_NaN(),inf=std::numeric_limits<float>::infinity();
        for (float value : {0.f,-1.f,nan,inf}) {
            search.Begin(line,start,goals,Agent{value});
            Require(search.State()==Status::InvalidInput,"Invalid speed accepted");
            search.Begin(line,start,goals,Agent{2,{Center(start),value}});
            Require(search.State()==Status::InvalidInput,"Invalid radius accepted");
        }
        Require(Stand(*line,start,{Center(start),0.f})==Access::Blocked &&
                Stand(*line,start,{Center(start),inf})==Access::Blocked,"Invalid radius permitted standing");
        search.Begin(line,start,goals,Agent{2,{{0,nan,0},10.f}});
        Require(search.State()==Status::InvalidInput,"Non-finite home accepted");
        std::array<Cell,65> many;
        many.fill(goal);
        search.Begin(line,start,many);
        Require(search.State()==Status::LimitReached,"Duplicates bypassed the input limit");
        search.Begin(line,start,std::span(many).first(64),{},{5,4});
        many.fill(start);
        for (unsigned i=1;i<=5;++i) {
            Require(search.Advance(1)==1 && search.Expanded()==i && search.State()==Status::Pending,
                    "Expansion count or premature completion");
            Reject<std::logic_error>([&]{search.TakePath();});
        }
        for (unsigned i=0;i<4;++i) {
            Require(search.Advance(0)==0 && search.Nodes()==5 && search.Expanded()==5 &&
                    search.State()==Status::Pending && search.Advance(1)==1,"Reconstruction budget");
        }
        Require(search.State()==Status::Ready && search.Advance(1)==0,"Completed search advanced");
        const auto path=search.TakePath();
        Reject<std::logic_error>([&]{search.TakePath();});
        for (const auto limits : {Limits{8193,1},Limits{1,1025},Limits{0,4},Limits{4,4},Limits{5,3}}) {
            search.Begin(line,start,goals,{},limits);
            Complete(search);
            Require(search.State()==Status::LimitReached,"Missing capacity rejection");
            Reject<std::logic_error>([&]{search.TakePath();});
        }
        for (unsigned cap : {0u,3u}) {
            search.Begin(line,start,goals,{},{5,cap});
            Require(search.Advance(100)==5+cap && search.State()==Status::LimitReached,
                    "Charged work for an unperformed backtrack");
        }
        search.Begin(line,start,goals);
        search.Advance(6);
        search.Reset();
        Require(search.State()==Status::Idle && !search.Advance(1) && !search.Nodes(),"Reset retained work");
        search.Begin(line,start,std::array{start},{},{1,0});
        Complete(search);
        const auto zero=search.TakePath();
        Require(!zero.cost && zero.goal==start && zero.reversed.empty(),"Zero-segment result");
        search.Begin(line,start,std::array{Cell{1024,1,0}});
        Complete(search,32);
        Require(search.TakePath().reversed.size()==1024,"Exact step capacity rejected");
        search.Begin(line,start,std::array{Cell{1025,1,0}});
        Complete(search,32);
        Require(search.State()==Status::LimitReached,"Overlong path returned");
        search.Begin(line,start,std::array{Cell{8192,1,0}});
        Complete(search,32);
        Require(search.State()==Status::LimitReached && search.Nodes()==8192 && search.Expanded()==8192,
                "Node cap exceeded or applied early");
        Require(path.cost==40 && path.goal==goal && path.reversed.size()==4 && path.reversed.front()==goal &&
                path.reversed.back()==Cell{1,1,0},"Goal input or handed-off route was borrowed");
        const auto fog=std::make_shared<const Terrain>(1,Cell{0,0,0},Cell{5,4,0},[](Cell p){
            if (p.x==5) return Material::Unknown;
            return p.y==0 ? Material::Solid : Material::Clear;
        });
        search.Begin(fog,start,std::array{Cell{5,1,0},goal,goal});
        Complete(search);
        Require(search.TakePath().cost==40,"Unknown candidate vetoed a known solution");
    }

    void RemovalChecks() {
        const auto terrain=std::make_shared<const Terrain>(1,Cell{-8,0,0},Cell{31,31,0},[](Cell p){
            if (p==Cell{24,1,0} || p==Cell{7,1,0}) return Material::Obstacle;
            return p.y==0 ? Material::Solid : Material::Clear;
        });
        auto map=VillageMap::Build(terrain,round_trip);
        const std::array gates{World::HarvestTarget{1,{7,1,0},{},{}},World::HarvestTarget{1,{24,1,0},{},{}}};
        const auto foreign=World::HarvestTarget{2,{24,1,0},{},{}};
        Reject<std::invalid_argument>([&]{map->Without(std::array{gates[0],foreign});});
        Reject<std::invalid_argument>([&]{terrain->Without(std::array{foreign});});
        const auto opened=map->Without(gates);
        Require(terrain->At(gates[0].position)==Material::Obstacle &&
                terrain->At(gates[1].position)==Material::Obstacle &&
                opened && opened->Connected({-8,1,0},{31,1,0}),"Multi-page batch damaged snapshot");
        const auto broken=opened->Without(std::array{World::HarvestTarget{1,{8,0,0},{},{}}});
        Require(broken && broken->KnownDisconnected({-8,1,0},{31,1,0}),"Permanent support retained");
        for (const auto& view : {map,opened,broken}) {
            const auto rebuilt=VillageMap::Build(view->View(),round_trip);
            for (const auto& graph : {view,rebuilt}) {
                Search search;
                search.Begin(view->View(),{-8,1,0},std::array{Cell{31,1,0}},round_trip,{},graph);
                Complete(search);
                Require(search.UsedGraph() && (view==opened ? search.TakePath().cost==390 :
                        search.State()==Status::NoPath),"Incremental route differs from full rebuild");
            }
        }
    }

    using Map=std::shared_ptr<const VillageMap>;
    unsigned FinishBuild(CurrentFieldBuild& build,unsigned quantum) {
        unsigned total=0;
        while (!build.Done()) {
            const unsigned spent=build.Advance(quantum);
            Require(spent && spent<=quantum && !build.Failed(),"Invalid build work count or failure");
            total+=spent;
        }
        Require(!build.Failed() && !build.Advance(1),"Terminal builder advanced");
        return total;
    }
    Map WithCurrent(const Map& map,unsigned quantum=32) {
        CurrentFieldBuild build(*map);
        FinishBuild(build,quantum);
        auto published=build.Publish(*map);
        Require(published && published->CurrentFieldBytes(),"Completed current table unavailable");
        return published;
    }
    void AirExclusions(const World::BlockDefinition& definition) {
        auto world=World::VoxelWorld::Create(definition,{424242,2,false},nullptr,true);
        const auto air=world->FindBlockId("air_block").value();
        const auto stone=world->FindBlockId("stone").value();
        const auto water=world->FindBlockId("water_still").value();
        const Cell start{-1,200,0},gap{0,200,0},goal{1,200,0};
        auto set=[&](Cell p,World::BlockId id) {
            Require(world->TryEdit({World::EditOperation::Set,p,id}).Accepted(),"Air policy fixture");
        };
        // Non-solid water leaves the endpoints usable. Only the middle cell is air.
        for (int x=-1;x<=1;++x) {
            set({x,199,0},stone);
            if (x) set({x,200,0},water);
            set({x,201,0},water);
        }
        auto capture=[&](bool temporary=false,bool hide=false) {
            return Terrain::Capture(*world,{-1,199,0},{1,201,0},
                [&](Cell p){return !hide || p!=gap;},
                [&](Cell p,World::BlockId){return temporary && p==gap;},std::array{air});
        };
        const auto road=capture();
        Require(road->At(gap)==Material::Forbidden && Stand(*road,start)==Access::Open &&
                Stand(*road,goal)==Access::Open && Stand(*road,gap)==Access::Blocked,
                "Explicit ban bypassed by the air fast path");
        Require(capture(false,true)->At(gap)==Material::Unknown,"Air policy bypassed known mask");
        const auto map=VillageMap::Build(road,round_trip);
        Search search;
        for (const auto& graph : {Map{},map,WithCurrent(map)}) {
            search.Begin(road,start,std::array{goal},round_trip,{},graph);
            Complete(search);
            Require(search.State()==Status::NoPath,"Search crossed forbidden air");
        }

        set(gap,stone);
        const auto permanent=capture(),temporary=capture(true);
        const auto closed=VillageMap::Build(temporary,round_trip);
        Require(closed && closed->FieldBytes()==2*32,"Relaxation opened forbidden air");
        const std::array removed{World::HarvestTarget{world->Identity(),gap,{},{}}};
        const auto updated=closed->Without(removed);
        Require(world->TryEdit({World::EditOperation::Remove,gap}).Accepted(),"Air fixture removal");
        const auto recaptured=capture();
        Require(updated && updated->View()->At(gap)==Material::Forbidden &&
                permanent->Without(removed)->At(gap)==recaptured->At(gap) &&
                recaptured->At(gap)==Material::Forbidden && updated->KnownDisconnected(start,goal),
                "Removal lost the captured air policy");

        // A traversable non-solid is distinct from air when air is forbidden.
        set(gap,water);
        const auto wet=WithCurrent(VillageMap::Build(capture(),round_trip));
        const auto target=world->CaptureTarget(gap).value();
        const auto drained=wet->Without(std::array{target});
        Require(world->TryRemove(world->PlanRemoval(target)).status==World::EditStatus::Changed,
                "Water removal failed");
        const auto fresh=VillageMap::Build(capture(),round_trip);
        Require(wet->Connected(start,goal) && drained && !drained->FieldBytes() &&
                drained->KnownDisconnected(start,goal) && fresh->KnownDisconnected(start,goal) &&
                drained->View()->At(gap)==fresh->View()->At(gap),
                "Removing non-solid material bypassed forbidden air");
        search.Begin(drained->View(),start,std::array{goal},round_trip,{},drained);
        Complete(search);
        Require(search.State()==Status::NoPath,"Stale route after non-solid removal");
    }

    void HorizontalPrecision() {
        const Physics::AabbShape shape{{.55f,1.8f,.55f},glm::vec3(0)};
        Search search;
        auto check=[&](Cell a,Cell b,float speed,bool passable) {
            const auto terrain=std::make_shared<const Terrain>(1,glm::min(a,b)-Cell{0,1,0},
                glm::max(a,b)+Cell{0,4,0},[=](Cell p){
                    const int feet=(p.x==a.x && p.z==a.z) ? a.y : b.y;
                    return p.y<feet ? Material::Solid : Material::Clear;
                });
            const Agent agent{speed,{},true};
            const auto graph=VillageMap::Build(terrain,agent);
            Require(graph && graph->Connected(a,b)==passable && graph->Connected(b,a)==passable,
                    "Graph did not respect horizontal precision");
            for (const auto from : {a,b}) {
                const auto to=from==a ? b : a;
                Require(Traverse(*terrain,from,to,Agent{speed})==(passable ? Access::Open : Access::Blocked),
                        "Directed step disagrees with horizontal precision");
                for (const auto& map : {Map{},graph,WithCurrent(graph)}) {
                    search.Begin(terrain,from,std::array{to},agent,{},map);
                    Complete(search);
                    Require(search.State()==(passable ? Status::Ready : Status::NoPath),
                            "Search mode changed horizontal precision rule");
                }
            }
            if (a.y!=b.y) return;
            Physics::TerrainCollisionQuery query{terrain.get(),[](const void* t,const Cell& p) {
                return static_cast<const Terrain*>(t)->At(p)==Material::Solid;
            }};
            Physics::BodyState body{};
            body.position=Center(a);
            body.use_gravity=true;
            body=Physics::StepBody(body,shape,query).body;
            const int axis=a.x==b.x ? 2 : 0;
            const auto destination=Center(b)[axis];
            // Run through a possible change in float spacing partway along the edge.
            for (int i=0;i<128 && body.position[axis]!=destination;++i) {
                const float before=body.position[axis];
                body.velocity[axis]=std::clamp((destination-before)*120.f,-speed,speed);
                body=Physics::StepBody(body,shape,query).body;
                if (body.position[axis]==before) {
                    Require(!passable && body.on_ground,"Open edge stalled in StepBody");
                    return;
                }
            }
            Require(passable && body.on_ground && (speed<1 || body.position[axis]==destination),
                    "Unexpected physical progress on a flat edge");
        };
        check({20,1,0},{21,1,0},.0001f,false);
        check({0,1,0},{1,1,0},.0001f,true);
        check({524288,1,0},{524289,1,0},2,false);
        check({0,1,-1000000},{0,1,-999999},2,false);
        check({524287,1,0},{524288,1,0},2,false);
        check({0,1,-524288},{0,1,-524289},2,false);
        check({999999,1,0},{1000000,1,0},8,true);
        check({999999,1,0},{999999,1,1},2,true);
        check({999999,1,0},{1000000,2,0},2,false);
    }

    void DisconnectionEvidence() {
        const Cell start{0,1,0},nearby{1,1,0},far{4,1,0},unknown{6,1,0};
        Search search;
        for (bool frontier : {true,false}) {
            const auto view=std::make_shared<const Terrain>(1,Cell{0,0,0},Cell{6,5,0},[&](Cell p){
                if (p.x==2 && frontier) return Material::Unknown;
                if (p.x==2 || p.x==5) return Material::Forbidden;
                if (p.x==6) return Material::Unknown;
                return p.y==0 ? Material::Solid : Material::Clear;
            });
            const auto map=VillageMap::Build(view,round_trip);
            const unsigned confirmed=frontier ? 0u : 1u;
            Require(map && map->KnownDisconnected(start,far)==!frontier,"Incorrect preflight evidence");
            for (const auto& graph : {map,WithCurrent(map)}) {
                search.Begin(view,start,std::array{far,far},round_trip,{},graph);
                Complete(search);
                Require(search.State()==(frontier ? Status::UnknownTerrain : Status::NoPath) &&
                        search.DisconnectedGoals()==confirmed,"Unknown frontier counted as proven disconnection");
                // An unrelated hidden target cannot change the proof for a known one.
                search.Begin(view,start,std::array{far,unknown,far},round_trip,{},graph);
                Complete(search);
                Require(search.State()==Status::UnknownTerrain && search.DisconnectedGoals()==confirmed,
                        "Unknown goal changed the proven disconnection count");
                search.Begin(view,start,std::array{far,unknown,nearby,far},round_trip,{},graph);
                Complete(search);
                Require(search.UsedFields() && search.TakePath().goal==nearby &&
                        search.DisconnectedGoals()==confirmed,"Mixed candidate evidence or selection");
            }
            search.Begin(view,start,std::array{far},round_trip);
            Complete(search);
            Require(!search.UsedGraph() && !search.DisconnectedGoals(),"Stale graph count in plain search");
        }
    }

    void BuildLifetime() {
        const Cell start{0,1,0},goal{8,1,0},gate{4,1,0};
        const auto terrain=std::make_shared<const Terrain>(1,Cell{0,0,0},Cell{8,6,1},[&](Cell p){
            if (p==gate) return Material::Obstacle;
            return p.y==0 ? Material::Solid : Material::Clear;
        });
        const auto map=VillageMap::Build(terrain,round_trip);
        const std::array batch{World::HarvestTarget{1,gate,{},{}}};
        const std::array goals{goal};
        Search before,during,after;
        before.Begin(terrain,start,goals,round_trip,{},map);
        before.Advance(1);
        {
            CurrentFieldBuild canceled(*map);
            Require(!canceled.Advance(0) && canceled.Advance(1)==1 && !canceled.Publish(*map),
                    "Early publication or unexpected zero budget work");
        }
        CurrentFieldBuild build(*map);
        Require(build.Advance(7)==7 && !build.Done() && !map->CurrentFieldBytes(),"Partial table visible");
        during.Begin(terrain,start,goals,round_trip,{},map);
        during.Advance(2);
        const auto changed=map->Without(batch);
        FinishBuild(build,1);
        Require(!build.Publish(*changed) && !build.Failed(),"Stale build attached to a replacement graph");
        const auto published=build.Publish(*map);
        Require(published && published->CurrentFieldBytes()==17*32 && published->FieldBytes()==35*32 &&
                map->FieldBytes()==18*32 && !map->CurrentFieldBytes(),"Published bytes include private storage");
        after.Begin(terrain,start,goals,round_trip,{},published);
        after.Advance(1);
        const auto open=published->Without(batch);
        Require(open && !open->CurrentFieldBytes() && open->FieldBytes()==18*32 &&
                open->LowerBound(start,goal)==80,"Shortcut retained old exact distances");
        for (Search* request : {&before,&during,&after}) {
            Complete(*request);
            Require(request->UsedFields() && request->UsedCurrentFields()==(request==&after) &&
                    request->TakePath().cost==100,"In-flight request switched fields or terrain");
        }
        after.Begin(open->View(),start,goals,round_trip,{},open);
        Complete(after);
        Require(after.UsedFields() && !after.UsedCurrentFields() && after.TakePath().cost==80,
                "Relaxed table lost after temporary removal");
        const auto edited=WithCurrent(open)->Without(std::array{World::HarvestTarget{1,{4,0,0},{},{}}});
        Require(edited && !edited->FieldBytes(),"Support removal retained a stale domain");
        after.Begin(edited->View(),start,goals,round_trip,{},edited);
        Complete(after);
        Require(after.UsedGraph() && !after.UsedFields() && after.TakePath().cost==100,
                "Fallback did not use exact adjacency");
    }

    // Two parallel lanes join only at the far end. One ascent makes the
    // symmetric cost of the first 6,553 steps exactly 65,534. The actual
    // uphill cost already exceeds 16 bits, but only the symmetric labels narrow.
    std::shared_ptr<const Terrain> Hairpin(World::WorldId id,bool extra,bool closed) {
        return std::make_shared<const Terrain>(id,Cell{-2,199,0},Cell{3274,206,2},[=](Cell p) {
            if ((p.z==1 && p.x!=3274) || (!extra && p.z==2 && p.x==-2))
                return Material::Forbidden;
            if (closed && p==Cell{0,200,0}) return Material::Obstacle;
            const int feet=p.z==2 && p.x<=-1 ? 201 : 200;
            return p.y<feet ? Material::Solid : Material::Clear;
        });
    }
    void Widening() {
        constexpr unsigned stations=6555, wide=stations*16*4;
        const auto closed=WithCurrent(VillageMap::Build(Hairpin(1,true,true),round_trip),1024);
        Require(closed->CurrentFieldBytes()==6554*16*2 && closed->FieldBytes()==wide+6554*16*2,
                "Two field widths must be independent");
        const auto open=closed->Without(std::array{World::HarvestTarget{1,{0,200,0},{},{}}});
        Require(open && open->FieldBytes()==wide && !open->CurrentFieldBytes(),"Shortcut invalidation");
        // The first landmark is at the low end. The penultimate pop triggers promotion.
        constexpr unsigned promote=3*stations-1;
        {
            CurrentFieldBuild cancel(*open);
            Require(cancel.Advance(promote)==promote && cancel.Advance(1)==1 &&
                    !cancel.Publish(*open),"Partially widened table published");
        }
        CurrentFieldBuild build(*open);
        unsigned total=build.Advance(promote);
        Require(total==promote,"Promotion work count");
        for (unsigned i=0;i<stations;++i) {
            Require(build.Advance(1)==1 && !build.Advance(0) && !build.Publish(*open) &&
                    open->FieldBytes()==wide,"Conversion exposed a mixed-width table");
            ++total;
        }
        total+=FinishBuild(build,1024);
        const auto result=build.Publish(*open);
        Require(result && total==34*stations+1 && result->CurrentFieldBytes()==wide &&
                result->FieldBytes()==2*wide,"Expected one replay and one conversion per row");
        const Cell start{-2,200,0},end{-2,201,2};
        Require(result->LowerBound(start,end)==65546 && result->LowerBound(end,start)==65542,
                "Widening corrupted sentinel or direction");
        Search search;
        search.Begin(result->View(),start,std::array{Cell{2,200,0}},round_trip,{},result);
        Complete(search);
        Require(search.UsedCurrentFields() && search.TakePath().cost==40,"Promoted table was ignored");

        // The six slopes cost 84. A flat detour costs 80. For each end as
        // landmark a tentative 84 is superseded, leaving two stale heap pops.
        const auto strip=std::make_shared<const Terrain>(1,Cell{0,0,0},Cell{6,6,1},[](Cell p){
            return p.y<=(p.z ? 0 : p.x%2) ? Material::Solid : Material::Clear;
        });
        const auto map=VillageMap::Build(strip,round_trip);
        CurrentFieldBuild stale(*map);
        Require(FinishBuild(stale,1)==14+14*(14+14)+2,"Stale heap entries escaped the budget");
        std::cout<<"Hairpin work="<<total<<" current_bytes="<<wide<<" total_bytes="<<2*wide<<'\n';
    }

    template<class Action>
    std::size_t FailAllocation(std::size_t bytes,Action action) {
        fault={true,bytes,0};
        try { action(); } catch (...) { fault.armed=false; throw; }
        fault.armed=false;
        if (!fault.hit) std::cerr<<"Missing allocation of "<<bytes<<" bytes\n";
        Require(fault.hit && (!bytes || fault.hit==bytes),"Allocation fault missed");
        return fault.hit;
    }
    template<class T>
    std::size_t TableRequest(unsigned stations) {
        // Large vectors can request extra alignment bytes. Probe the actual row
        // type and capacity instead of assuming any specific allocator ABI.
        std::vector<std::array<T,16>> probe;
        return FailAllocation(0,[&]{Reject<std::bad_alloc>([&]{probe.reserve(stations);});});
    }
    Map GraphOnly(const std::shared_ptr<const Terrain>& view,unsigned relaxed_stations) {
        Map graph;
        bool failed=false;
        FailAllocation(TableRequest<std::uint16_t>(relaxed_stations),[&]{
            graph=VillageMap::Build(view,round_trip,&failed);
            if (!failed) std::cerr<<"Expected "<<relaxed_stations<<" stations, got "
                                  <<(graph ? graph->FieldBytes()/32 : 0)<<'\n';
        });
        Require(graph && failed && !graph->FieldBytes(),"Failed relaxed table discarded the exact map");
        return graph;
    }
    void AllocationChecks() {
        const Cell start{-2,200,0},gate{0,200,0};
        const std::array goals{Cell{2,200,0}};
        const std::array batch{World::HarvestTarget{1,gate,{},{}}};
        const auto view=std::make_shared<const Terrain>(1,Cell{-5,199,-4},Cell{5,206,4},[&](Cell p){
            if (p==gate) return Material::Obstacle;
            return p.y==199 ? Material::Solid : Material::Clear;
        });
        bool failed=true;
        Map map;
        const auto graph_bytes=FailAllocation(0,[&]{map=VillageMap::Build(view,round_trip,&failed);});
        Require(!map && !failed,"Graph failure reported as a field failure");
        Search search;
        search.Begin(view,start,goals,round_trip,{},map);
        Complete(search);
        Require(!search.UsedGraph() && search.TakePath().cost==60,"No base search after graph failure");

        const auto exact=GraphOnly(view,11*9);
        const auto current=WithCurrent(exact);
        Require(current->FieldBytes()==98*32 && current->CurrentFieldBytes()==98*32,
                "Relaxed field failure counted twice or current table lost");
        const auto cleared=current->Without(batch);
        Require(cleared && !cleared->FieldBytes(),"No valid table should survive the shortcut");
        search.Begin(cleared->View(),start,goals,round_trip,{},cleared);
        Complete(search);
        Require(search.UsedGraph() && !search.UsedFields() && search.TakePath().cost==40,
                "Opening after relaxed allocation failure lost exact navigation");

        failed=true;
        map=VillageMap::Build(view,round_trip,&failed);
        Require(map && !failed && map->FieldBytes()==99*32,"Failure leaked into another build");
        FailAllocation(98*32,[&]{
            CurrentFieldBuild build(*map);
            Require(build.Failed() && build.Done() && !build.Advance(1) && !build.Publish(*map),
                    "Failed initialization was retried");
        });
        CurrentFieldBuild heap(*map);
        FailAllocation(0,[&]{
            Require(heap.Advance(1000)==2*98 && heap.Failed() && heap.Done() && !heap.Advance(1),
                    "Heap allocation failure lost consumed work or restarted");
        });
        CurrentFieldBuild publish(*map);
        FinishBuild(publish,17);
        FailAllocation(sizeof(VillageMap),[&]{
            Require(!publish.Publish(*map) && publish.Failed() && !publish.Publish(*map),
                    "Failed publication retried partial state");
        });
        search.Begin(view,start,goals,round_trip,{},map);
        Complete(search);
        Require(search.UsedFields() && !search.UsedCurrentFields() && search.TakePath().cost==60,
                "Current field failure discarded safe guidance");

        for (const auto bytes : {sizeof(VillageMap),graph_bytes}) {
            FailAllocation(bytes,[&]{Require(!map->Without(batch),"Failed update returned a stale map");});
            const auto fallback=view->Without(batch);
            search.Begin(fallback,start,goals,round_trip,{},map);
            Complete(search);
            Require(!search.UsedGraph() && search.TakePath().cost==40 && map->View()->At(gate)==Material::Obstacle,
                    "Failed update reused old view or changed it");
        }
        const auto long_map=VillageMap::Build(Hairpin(1,true,false),round_trip);
        CurrentFieldBuild widen(*long_map);
        const auto wide_bytes=TableRequest<std::int32_t>(6555);
        FailAllocation(wide_bytes,[&]{
            Require(widen.Advance(30000)==3*6555-1 && widen.Failed() && !widen.Publish(*long_map),
                    "Promotion fault missed the overflowing pop");
        });
        Require(long_map->FieldBytes()==6555*16*4 && !long_map->CurrentFieldBytes(),
                "Promotion failure corrupted published data");

        const auto empty=std::make_shared<const Terrain>(1,Cell{0,0,0},Cell{2,3,0},
            [](Cell){return Material::Clear;});
        failed=true;
        const auto no_stations=VillageMap::Build(empty,round_trip,&failed);
        Require(no_stations && !failed && !no_stations->FieldBytes(),"Empty graph marked failed");
        CurrentFieldBuild none(*no_stations);
        Require(none.Done() && !none.Failed() && !none.Publish(*no_stations),"Empty table published");

        FailAllocation(0,[&]{Reject<std::bad_alloc>([&]{view->Without(batch);});});
        FailAllocation(0,[]{Reject<std::bad_alloc>([]{Search unavailable;});});
        Search fresh;
        FailAllocation(0,[&]{Reject<std::bad_alloc>([&]{fresh.Begin(view,start,goals);});});
        Require(fresh.State()!=Status::NoPath && fresh.State()!=Status::Ready,"Storage failure invented a result");
        fresh.Reset();
        fresh.Begin(view,start,goals);
        Complete(fresh);
        Require(fresh.TakePath().cost==60,"Search failed after reset");
    }

    void CheckRoute(const Terrain& view,Cell from,const Agent& agent,std::span<const Cell> goals,
                    const Path& path,int expected) {
        int total=0;
        for (auto it=path.reversed.rbegin();it!=path.reversed.rend();++it) {
            Require(Traverse(view,from,*it,agent)==Access::Open,"Path contains an illegal edge");
            total+=it->y==from.y ? 10 : it->y>from.y ? 16 : 12;
            from=*it;
        }
        Require(from==path.goal && std::ranges::find(goals,from)!=goals.end() &&
                total==expected && path.cost==expected,"Route cost or endpoint disagrees with oracle");
    }

    void CompareModes(const Map& relaxed,unsigned stations,Cell from,Cell to,const Agent& agent,
                      Status state,int expected=0) {
        const auto view=relaxed->View();
        const auto exact=GraphOnly(view,stations), current=WithCurrent(relaxed);
        for (const auto& map : {Map{},exact,relaxed,current}) {
            Search search;
            const std::array goals{to};
            search.Begin(view,from,goals,agent,{},map);
            Complete(search);
            Require(search.State()==state && search.UsedGraph()==(map && agent.round_trip),
                    "Modes disagree on reachability, direction or failure class");
            if (state==Status::Ready) {
                Require(search.UsedFields()==(agent.round_trip && (map==relaxed || map==current)) &&
                        search.UsedCurrentFields()==(agent.round_trip && map==current),"Wrong mode");
                CheckRoute(*view,from,agent,goals,search.TakePath(),expected);
            }
        }
    }
    void DirectedAndEditedModes() {
        const Cell a{0,1,0},b{1,2,0},end{10,1,0},gate{5,1,0};
        const auto stairs=VillageMap::Build(std::make_shared<const Terrain>(1,Cell{0,0,0},Cell{10,4,0},
            [](Cell p){return !p.y || (p.x && p.y==1) || p.y==4 ? Material::Solid : Material::Clear;}),
            round_trip);
        CompareModes(stairs,11,b,a,{},Status::Ready,12);
        CompareModes(stairs,11,a,b,{},Status::NoPath);
        CompareModes(stairs,11,b,a,round_trip,Status::NoPath);
        CompareModes(stairs,11,a,b,round_trip,Status::NoPath);
        auto road=[&](Material middle) {
            return VillageMap::Build(std::make_shared<const Terrain>(1,Cell{0,0,0},Cell{10,6,0},
                [&](Cell p){
                    if (p==gate) return middle;
                    return p.y==0 ? Material::Solid : Material::Clear;
                }),round_trip);
        };
        CompareModes(road(Material::Unknown),10,a,end,round_trip,Status::UnknownTerrain);
        const auto closed=road(Material::Obstacle);
        CompareModes(closed,11,a,end,round_trip,Status::NoPath);
        const auto opened=closed->Without(std::array{World::HarvestTarget{1,gate,{},{}}});
        CompareModes(opened,11,a,end,round_trip,Status::Ready,100);
        const auto broken=opened->Without(std::array{World::HarvestTarget{1,{4,0,0},{},{}}});
        CompareModes(VillageMap::Build(broken->View(),round_trip),10,a,end,round_trip,Status::NoPath);
    }

    void Optimality() {
        // Compare with Dijkstra on independently generated 7x7 height fields.
        Search search;
        for (unsigned seed=0;seed<40;++seed) {
            std::array<int,49> h{};
            unsigned rng=seed;
            for (auto& y : h) {
                rng=1664525u*rng+1013904223u;
                y=1+int((rng>>16)%3);
            }
            auto at=[&](int i){return Cell{i%7,h[i],i/7};};
            const auto map=std::make_shared<const Terrain>(1,Cell{0,0,0},Cell{6,7,6},[&](Cell p){
                return p.y<h[p.z*7+p.x] ? Material::Solid : Material::Clear;
            });
            std::array<int,49> distance{};
            distance.fill(100000);
            distance[0]=0;
            std::array<bool,49> visited{};
            for (int step=0;step<49;++step) {
                int best=-1;
                for (int i=0;i<49;++i)
                    if (!visited[i] && (best<0 || distance[i]<distance[best])) best=i;
                visited[best]=true;
                for (int i=0;i<49;++i) {
                    if (std::abs(i/7-best/7)+std::abs(i%7-best%7)!=1) continue;
                    const int d=h[i]-h[best];
                    if (std::abs(d)<=1)
                        distance[i]=std::min(distance[i],distance[best]+(d==0 ? 10 : d>0 ? 16 : 12));
                }
            }
            const auto exact=GraphOnly(map,49), relaxed=VillageMap::Build(map,round_trip);
            const auto sliced=WithCurrent(relaxed,1), bulk=WithCurrent(relaxed,4096);
            for (const auto& fields : {relaxed,sliced,bulk}) {
                for (int i=0;i<49;++i) if (distance[i]<100000) {
                    const int bound=fields->LowerBound(at(0),at(i));
                    Require(bound>=0 && bound<=distance[i],"Inadmissible directed lower bound");
                    for (int j=0;j<49;++j) {
                        if (std::abs(i/7-j/7)+std::abs(i%7-j%7)!=1 || std::abs(h[j]-h[i])>1) continue;
                        const int cost=h[j]==h[i] ? 10 : h[j]>h[i] ? 16 : 12;
                        for (int target : {42,48})
                            Require(fields->LowerBound(at(i),at(target))<=cost+fields->LowerBound(at(j),at(target)),
                                    "Inconsistent landmark estimate");
                    }
                }
            }
            for (bool single : {false,true}) {
                const int expected=single ? distance[48] : std::min(distance[48],distance[42]);
                for (const auto& mode : {Map{},exact,relaxed,sliced}) {
                    std::vector<Cell> saved;
                    for (unsigned quantum : {1u,100u}) {
                        const auto& graph=mode==sliced && quantum>1 ? bulk : mode;
                        std::array targets{at(48),at(single ? 48 : 42),at(48)};
                        if (quantum>1) std::swap(targets[0],targets[1]);
                        const auto goals=std::span(targets).first(single ? 1u : 3u);
                        search.Begin(map,at(0),goals,round_trip,{},graph);
                        Complete(search,quantum);
                        Require(search.UsedGraph()==bool(graph),"Wrong graph selection");
                        if (expected==100000) {
                            Require(search.State()==Status::NoPath,"Disconnected height field");
                            continue;
                        }
                        auto result=search.TakePath();
                        CheckRoute(*map,at(0),round_trip,goals,result,expected);
                        if (quantum==1) saved=result.reversed;
                        else Require(result.reversed==saved,"Input order or slice changed the optimum");
                    }
                }
            }
        }
    }
    void VillageRoutes() {
        // A wall forces travel to the far end of the map. The horizontal distance
        // alone makes the entire near side look cheaper than the detour.
        const auto terrain=std::make_shared<const Terrain>(1,Cell{0,0,0},Cell{31,7,23},[](Cell p){
            return p.y==0 || (p.x==16 && p.z<23) ? Material::Solid : Material::Clear;
        });
        const Cell start{0,1,0};
        const std::array goals{Cell{31,1,0}};
        const auto map=VillageMap::Build(terrain,round_trip);
        Require(map && map->RegionCount()>1 && map->ComponentCount()==1 && map->FieldCount() &&
                map->Connected(start,goals[0]),"Regional detour missing");
        Search search;
        const auto exact=GraphOnly(terrain,32*24-23);
        CurrentFieldBuild build(*map);
        const auto work=FinishBuild(build,128);
        const auto current=build.Publish(*map);
        Require(work==33*745 && current && current->CurrentFieldBytes()==745*32 && current->FieldBytes()==745*64,
                "Unexpected wall table bytes");
        std::cout<<"Wall current_build_work="<<work<<'\n';
        unsigned baseline=0;
        for (const auto& mode : {Map{},exact,map,current}) {
            for (unsigned quantum : {1u,32u}) {
                search.Begin(terrain,start,goals,round_trip,{},mode);
                Require(!search.Advance(0) && !search.Expanded(),"Unbudgeted graph expansion");
                const auto total=Complete(search,quantum);
                const auto expanded=search.Expanded();
                const auto path=search.TakePath();
                Require(search.UsedGraph()==bool(mode) && search.UsedFields()==(mode==map || mode==current) &&
                        search.UsedCurrentFields()==(mode==current),"Detour cache selection");
                Require(path.reversed.size()==77 && total-expanded==77,"Uncharged detour reconstruction");
                CheckRoute(*terrain,start,round_trip,goals,path,770);
                Require(expanded==(search.UsedFields() ? 78u : 408u),"Unexpected wall expansion count");
                if (!mode) baseline=expanded;
                if (search.UsedFields()) Require(expanded<baseline,"Detour fields failed to reduce expansions");
                if (quantum==1)
                    std::cout<<"Wall "<<(!mode ? "base" : mode==exact ? "graph" : mode==map ? "relaxed" : "current")
                             <<" expanded="<<expanded<<" backtrack="<<total-expanded<<" cost="<<path.cost
                             <<" bytes="<<(mode ? mode->FieldBytes() : 0)<<'\n';
            }
        }
        search.Begin(terrain,start,goals,round_trip,Limits{8192,76},map);
        Complete(search);
        Require(search.State()==Status::LimitReached,"Cached path bypassed step limit");
    }
    void VillageConnectivity() {
        const auto bridge=std::make_shared<const Terrain>(1,Cell{-8,0,0},Cell{8,7,0},[](Cell p){
            return p.y==0 || p.y==3 ? Material::Solid : Material::Clear;
        });
        const auto map=VillageMap::Build(bridge,round_trip);
        const Cell start{-8,1,0},lower{8,1,0},upper{8,4,0};
        Require(map && map->ComponentCount()==2 && !map->Connected(lower,upper),"Merged overlapping floors");
        Search search;
        search.Begin(bridge,start,std::array{upper,lower},round_trip,{},map);
        Complete(search);
        Require(search.UsedGraph() && search.DisconnectedGoals()==1 && search.TakePath().goal==lower,
                "Disconnected goal affected reachable candidate");
        search.Begin(bridge,start,std::array{upper},round_trip,{},map);
        Complete(search);
        Require(search.State()==Status::NoPath && !search.Expanded(),"Unreachable floor expanded");

        const auto fog=std::make_shared<const Terrain>(1,Cell{-8,0,0},Cell{8,7,0},[](Cell p){
            if (p.x==0) return Material::Unknown;
            return p.y==0 ? Material::Solid : Material::Clear;
        });
        const auto masked=VillageMap::Build(fog,round_trip);
        Require(masked && !masked->KnownDisconnected(start,lower) && !masked->KnownDisconnected(start,{0,1,0}) &&
                map->KnownDisconnected(start,upper) && !map->KnownDisconnected(start,lower),
                "Candidate filter confused unknown terrain with a proven disconnection");
        search.Begin(fog,start,std::array{lower},round_trip,{},masked);
        Complete(search);
        Require(search.UsedGraph() && search.State()==Status::UnknownTerrain,"Unknown gap reported as sealed");

        const Cell a{0,1,0}, b{1,2,0};
        for (bool roof : {false,true}) {
            const auto stair=std::make_shared<const Terrain>(1,Cell{0,0,0},Cell{1,7,0},[=](Cell p){
                return p.y<=p.x || (roof && p.y==4) ? Material::Solid : Material::Clear;
            });
            const auto graph=VillageMap::Build(stair,round_trip);
            Require(graph && graph->Connected(a,b)==!roof,"One-way drop treated as round trip");
            search.Begin(stair,b,std::array{a},{},{},graph);
            Complete(search);
            Require(!search.UsedGraph() && !search.UsedFields() && search.TakePath().cost==12,
                    "Round-trip graph restricted a one-way drop");
            if (roof) continue;
            Require(graph->LowerBound(a,b)==16 && graph->LowerBound(b,a)==12,"Asymmetric stair lower bound");
            for (auto agent : {Agent{.5f,{},true},Agent{2.f,{Center(a),.75f},true},
                               Agent{2.f,{{},{},Cell{1,1,0}},true}}) {
                search.Begin(stair,a,std::array{b},agent,{},graph);
                Complete(search);
                Require(!search.UsedGraph() && !search.UsedFields() && search.State()==Status::NoPath,
                        "Cached traversal bypassed speed or work constraints");
            }
        }
    }
    void VillageFallbackAndTies() {
        const auto thin=std::make_shared<const Terrain>(1,Cell{0,0,0},Cell{8192,3,0},[](Cell p){
            return p.y==0 ? Material::Solid : Material::Clear;
        });
        const auto too_wide=VillageMap::Build(thin,round_trip);
        Require(!too_wide,"An oversized graph bypassed the tile limit");
        Search search;
        search.Begin(thin,{0,1,0},std::array{Cell{1,1,0}},round_trip,{},too_wide);
        Complete(search);
        Require(!search.UsedGraph() && search.TakePath().cost==10,"Unsupported volume lost plain navigation");

        // More disconnected islands than landmarks. Uncovered components still
        // use cached adjacency with the ordinary admissible heuristic.
        const auto islands=std::make_shared<const Terrain>(1,Cell{0,0,0},Cell{63,4,0},[](Cell p){
            if (p.x%3==2) return Material::Forbidden;
            return p.y==0 ? Material::Solid : Material::Clear;
        });
        const auto sparse=VillageMap::Build(islands,round_trip);
        Require(sparse && sparse->FieldCount()<sparse->ComponentCount() && sparse->FieldBytes(),
                "Expected finite landmark coverage");
        search.Begin(islands,{60,1,0},std::array{Cell{61,1,0}},round_trip,{},sparse);
        Complete(search);
        Require(search.UsedGraph() && !search.UsedFields() && search.TakePath().cost==10,
                "Component without a landmark lost its path");
        const auto dense=std::make_shared<const Terrain>(1,Cell{0,0,0},Cell{63,98,31},[](Cell p){
            return p.y%3==0 ? Material::Solid : Material::Clear;
        });
        Require(!VillageMap::Build(dense,round_trip),"Over 65536 stations bypassed the graph cap");

        // Equal-cost endpoints via descent/ascent in opposite order. Both search
        // profiles must select a stable optimum for every input order and slice.
        const auto valley=std::make_shared<const Terrain>(1,Cell{-2,0,0},Cell{2,7,0},[](Cell p){
            const int height=p.x==-1 ? 1 : p.x==1 ? 3 : 2;
            return p.y<height ? Material::Solid : Material::Clear;
        });
        Require(!VillageMap::Build(valley,{}),"Directed profile accepted a reciprocal graph");
        const auto map=VillageMap::Build(valley,round_trip);
        Require(map && map->FieldCount(),"Missing landmark tie fixture");
        for (bool shared : {false,true}) {
            std::array goals{Cell{-2,2,0},Cell{2,2,0}};
            std::vector<Cell> saved;
            for (unsigned quantum : {1u,32u,100u}) {
                std::swap(goals[0],goals[1]);
                search.Begin(valley,{0,2,0},goals,round_trip,{},shared ? map : nullptr);
                Complete(search,quantum);
                const auto path=search.TakePath();
                Require(search.UsedFields()==shared && path.cost==28 && path.reversed.size()==2 &&
                        path.reversed.front()==path.goal,"Non-optimal equal-cost route");
                if (saved.empty()) saved=path.reversed;
                else Require(path.reversed==saved,"Tie depended on candidate enumeration or slice");
            }
        }
    }
    void AdaptiveDistances() {
        constexpr std::size_t stations=6554;
        const Cell start{-2,200,0};
        for (bool extra : {false,true}) {
            const auto terrain=Hairpin(1,extra,false);
            const auto map=VillageMap::Build(terrain,round_trip);
            const Cell end{extra ? -2 : -1,201,2};
            const int symmetric=65534+(extra ? 10 : 0);
            Require(map && map->FieldCount()==16 && map->FieldBytes()==(stations+extra)*16*(extra ? 4 : 2),
                    "Wrong landmark storage at the 16-bit boundary");
            Require(map->LowerBound(start,end)==symmetric+2 && map->LowerBound(end,start)==symmetric-2,
                    "Distance lost across widening or directed height adjustment");
            // Exercise cached multi-goal labels near the end of a long route,
            // with a short request that fits the separate 1,024-step limit.
            Search search;
            const std::array goals{Cell{10,200,2},end};
            search.Begin(terrain,{3,200,2},goals,round_trip,{},map);
            Complete(search);
            const auto path=search.TakePath();
            Require(search.UsedFields() && path.goal==end && path.cost==(extra ? 56 : 46),
                    "Multi-goal search lost the optimum on a long distance field");
        }
    }
    void VillageEdits() {
        const Cell start{-8,1,0}, goal{31,1,0};
        const auto terrain=std::make_shared<const Terrain>(1,Cell{-8,0,0},Cell{31,7,0},[](Cell p){
            if (p==Cell{8,1,0}) return Material::Obstacle;
            return p.y==0 ? Material::Solid : Material::Clear;
        });
        const auto closed=VillageMap::Build(terrain,round_trip);
        Require(closed && closed->FieldCount(),"Missing obstacle-tolerant distance fields");
        const auto opened=closed->Without(std::array{World::HarvestTarget{1,{8,1,0},{},{}}});
        Require(opened && !closed->Connected(start,goal) && opened->Connected(start,goal) &&
                opened->FieldCount()==closed->FieldCount() && opened->LowerBound(start,goal)<=390 &&
                opened->RebuiltRegions() && opened->RebuiltRegions()<opened->RegionCount(),
                "Obstacle removal failed to reconnect a regional seam locally");
        Search search;
        search.Begin(opened->View(),start,std::array{goal},round_trip,{},closed);
        Complete(search);
        Require(!search.UsedGraph() && !search.UsedFields() && search.TakePath().cost==390,
                "Stale graph matched a different view of the same world");
        search.Begin(opened->View(),start,std::array{goal},round_trip,{},opened);
        search.Advance(1);
        // Removing support on the opposite side of the seam splits the map.
        // An in-flight search still owns the earlier immutable view.
        const auto broken=opened->Without(std::array{World::HarvestTarget{1,{7,0,0},{},{}}});
        Complete(search);
        Require(search.UsedFields() && search.TakePath().cost==390 && opened->Connected(start,goal),
                "Local edit damaged earlier snapshot or discarded valid relaxed fields");
        Require(broken && !broken->Connected(start,goal) && !broken->FieldCount(),"Unsupported crossing retained");
        search.Begin(broken->View(),start,std::array{goal},round_trip,{},broken);
        Complete(search);
        Require(search.UsedGraph() && search.DisconnectedGoals()==1 && !search.Expanded() &&
                search.State()==Status::NoPath,"Split component still reachable");
    }
    void VillageEditSequence() {
        // An obstacle curtain at x=0 cuts a seeded height field in two. Each gate
        // first opens, then loses its footing. The first two touch four tiles.
        unsigned seed=424242;
        const auto terrain=std::make_shared<const Terrain>(1,Cell{-16,0,-8},Cell{15,7,7},[&](Cell p){
            if (!p.y) return Material::Solid;
            if (p.y!=1) return Material::Clear;
            if (!p.x) return Material::Obstacle;
            seed=1664525u*seed+1013904223u;
            return std::abs(p.x)<15 && (seed>>30)==0 ? Material::Solid : Material::Clear;
        });
        auto map=VillageMap::Build(terrain,round_trip);
        Require(map!=nullptr,"Missing multi-tile map");
        Search plain,cached;
        for (int z : {-1,0,-7,6}) for (int y : {1,0}) {
            map=map->Without(std::array{World::HarvestTarget{1,{0,y,z},{},{}}});
            Require(map!=nullptr,"Incremental gate update failed");
            const auto fresh=VillageMap::Build(map->View(),round_trip);
            Require(fresh && fresh->RegionCount()==map->RegionCount() && fresh->ComponentCount()==map->ComponentCount(),
                    "Incremental region topology differs from rebuild");
            for (int x : {-15,15}) {
                const Cell start{x,1,0};
                const std::array goals{Cell{-x,1,-7},Cell{-x,1,6}};
                plain.Begin(map->View(),start,goals,round_trip);
                cached.Begin(map->View(),start,goals,round_trip,{},map);
                Complete(plain,32);
                Complete(cached,1);
                Require(cached.UsedGraph() && cached.State()==plain.State() &&
                        plain.State()==(y ? Status::Ready : Status::NoPath),
                        "Incremental connectivity disagrees with uncached A*");
                if (y) Require(cached.TakePath().cost==plain.TakePath().cost,"Wrong cost after gate edit");
            }
        }
    }
}
int main(int argc,char** argv) {
    try {
        TerrainChecks();
        Edges();
        Planning();
        Optimality();
        VillageRoutes();
        VillageConnectivity();
        VillageFallbackAndTies();
        AdaptiveDistances();
        VillageEdits();
        VillageEditSequence();
        Require(argc==2,"Expected block definitions");
        std::ifstream file(argv[1],std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(file)),{});
        const auto definition=World::BlockDefinition::FromConfig(text);
        CaptureChecks(definition);
        MotionChecks();
        SearchLimits();
        RemovalChecks();
        AirExclusions(definition);
        HorizontalPrecision();
        DisconnectionEvidence();
        BuildLifetime();
        Widening();
        AllocationChecks();
        DirectedAndEditedModes();
        std::cout<<"Navigation checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr<<error.what()<<'\n';
        return 1;
    }
}
