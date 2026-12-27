#include "Core/WorldCleanupPolicy.h"
#include "Runtime/WorldBuildingSavePreflight.h"
#include "Runtime/WorldBuildingRegistryValidation.h"
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
namespace P=PS::WorldBuildingSavePreflight;
static unsigned checks=0;
static void Need(bool ok,const char* reason){++checks;if(!ok)throw std::runtime_error(reason);}
template<class F>static void Reject(F run){bool failed=false;try{run();}catch(...){failed=true;}Need(failed,"invalid save accepted");}
static void U32(P::Bytes& bytes,std::uint32_t value){const auto at=bytes.size();bytes.resize(at+4);P::PutU32(bytes,at,value);}
static void Text(P::Bytes& bytes,const std::string& value){U32(bytes,static_cast<std::uint32_t>(value.size()+1));bytes.insert(bytes.end(),value.begin(),value.end());bytes.push_back(0);}
static P::Bytes Chunk(const char* tag,const P::Bytes& payload){P::Bytes out(tag,tag+4);U32(out,static_cast<std::uint32_t>(payload.size()));out.insert(out.end(),payload.begin(),payload.end());return out;}
static P::Bytes Piece(std::uint32_t id,const std::string& identity,std::initializer_list<std::uint32_t> links,
    double z=0.0,float stability=0.0f,bool forceMaxStability=false) {
    P::Bytes out;U32(out,id);Text(out,identity);
    const auto transformStart=out.size();
    out.resize(transformStart+36,0); // Location[3] (24B) + Yaw (4B) + StabilityValue (4B) + FractionalHealth (4B)
    std::memcpy(out.data()+transformStart+16,&z,sizeof(z));
    std::memcpy(out.data()+transformStart+28,&stability,sizeof(stability));
    U32(out,0);out.push_back(forceMaxStability?1u:0u);
    U32(out,static_cast<std::uint32_t>(links.size()));for(auto link:links)U32(out,link);return out;
}
static P::Bytes WrapPces(const P::Bytes& rows) {
    const auto pieces=Chunk("Pces",rows);P::Bytes payload;U32(payload,static_cast<std::uint32_t>(pieces.size()));payload.insert(payload.end(),pieces.begin(),pieces.end());
    for(const auto* tag:{"CUST","NOBJ","LATS","LEVL","LVLS","SAVE"})payload=Chunk(tag,payload);return payload;
}
static P::Bytes World(bool stations) {
    auto rows=Piece(1,"vanilla-platform",stations?std::initializer_list<std::uint32_t>{2,3}:std::initializer_list<std::uint32_t>{3});
    if(stations){auto station=Piece(2,"dye-station",{1});rows.insert(rows.end(),station.begin(),station.end());}
    auto separate=Piece(3,"vanilla-platform",{1});rows.insert(rows.end(),separate.begin(),separate.end());
    const auto pieces=Chunk("Pces",rows);P::Bytes payload;U32(payload,static_cast<std::uint32_t>(pieces.size()));payload.insert(payload.end(),pieces.begin(),pieces.end());
    for(const auto* tag:{"CUST","NOBJ","LATS","LEVL","LVLS","SAVE"})payload=Chunk(tag,payload);return payload;
}
static void Policies() {
    using namespace PS::WorldCleanupPolicy;
    Need(!BlanketAtEntry(false,true,false),"next-launch choice changed this session");
    Need(BlanketAtEntry(false,true,true),"next-entry choice was not applied");
    Need(BlanketAtEntry(true,false,false),"active blanket mode was not retained until restart");
    Need(!BlanketAtEntry(true,false,true),"blanket mode could not be disabled at the next entry");
    Need(LocalSlotEligible(L"World #2; New",false),"ordinary selected world rejected");
    Need(LocalSlotEligible(L"DYE",false),"selected world rejected");
    for(const auto* slot:{L"",L"<unavailable>",L"../Other",L"..\\Other",L"C:\\Other",L"/Other",L"\\\\server\\share",L"EnhancedInputUserSettings",L"World.",L"World ",L"World\nOther"})
        Need(!LocalSlotEligible(slot,false),"unsafe selected slot accepted");
    Need(!LocalSlotEligible(L"DYE",true),"network client can edit a local world");
    Need(RemoteWorldLoad(true,false)&&!LocalSlotEligible(L"DYE",RemoteWorldLoad(true,false)),"remote network client join can edit a local world");
    Need(!RemoteWorldLoad(true,false,true)&&LocalSlotEligible(L"CoopHost",RemoteWorldLoad(true,false,true)),"hosted co-op listen server skipped its own local SPUD world");
    Need(!RemoteWorldLoad(true,true,true)&&!RemoteWorldLoad(true,true,false)&&LocalSlotEligible(L"ModTestServer",RemoteWorldLoad(true,true,true)),"dedicated server skipped its own world");
    Need(!RemoteWorldLoad(false,false,true)&&!RemoteWorldLoad(false,false,false)&&!RemoteWorldLoad(false,true,true),"local world load treated as remote");
    Need(CharacterEntryEligible(true,L"L_Gameplay"),"gameplay entry rejected");
    Need(!CharacterEntryEligible(false,L"L_Gameplay"),"unverified gameplay context accepted");
    for(const auto* world:{L"",L"<unavailable>",L"L_FrontEnd",L"L_MainMenu",L"CharacterPreview",L"CharacterSelection"})
        Need(!CharacterEntryEligible(true,world),"preview/selection can authorize pruning");
    Need(NativeGameplayMap(L"/Game/Maps/World/L_World"),"native world entry rejected");
    Need(!NativeGameplayMap(L"/Game/Maps/UI/L_FrontEnd")&&!NativeGameplayMap(L"<unavailable>")
        &&!NativeGameplayMap(L"/Game/UnknownMap"),"unverified map can authorize a blanket pass");
    const auto maximum=std::numeric_limits<std::int64_t>::max();
    Need(ArchiveEligible(L"DYE",0,0,maximum,1024),"unlimited native archive rejected");
    Need(ArchiveEligible(L"DYE",0,0,1024,1024),"finite exact-size native archive rejected");
    Need(ArchiveEligible(L"DYE",0,0,2048,1024),"bounded larger native archive rejected");
    Need(ArchiveEligible(L"DYE",0,0,maximum,64ll*1024*1024),"supported world larger than old 32MB cap rejected");
    Need(!ArchiveEligible(L"DYE",0,1,maximum,1024),"partly consumed archive accepted");
    Need(!ArchiveEligible(L"DYE",0,0,1023,1024),"truncated archive accepted");
    Need(!ArchiveEligible(L"DYE",1,0,maximum,1024),"network load accepted");
    Need(!ArchiveEligible(L"",0,0,maximum,1024),"unidentified load accepted");
    Need(!ArchiveEligible(L"<unavailable>",0,0,maximum,1024),"unidentified slot accepted");
    Need(!ArchiveEligible(L"DYE",0,0,maximum,MaximumPayloadBytes+1),"unbounded payload accepted");
    const auto start=MenuWindow::Clock::time_point{};MenuWindow window(start);
    Need(window.MayWrite(start),"initial preflight unavailable");
    Need(window.MayWrite(start+std::chrono::seconds(29)),"menu registry retry ended early");
    Need(!window.MayWrite(start+std::chrono::seconds(31)),"expired write window accepted");
    window.Close();Need(!window.MayWrite(start+std::chrono::seconds(1)),"write allowed after world entry/shutdown");
    {
        namespace fs=std::filesystem;
        const auto root=fs::temp_directory_path()/(L"rs-world-cleanup-select-"+std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count()));
        const auto primary=root/L"install/Saved/SaveGames";
        const auto fallback=root/L"localappdata/RSDragonwilds/Saved/SaveGames";
        fs::create_directories(fallback);
        const auto fallbackSav=fallback/L"ModTestServer.sav";
        {std::ofstream f(fallbackSav,std::ios::binary);f<<"SAVE";}
        // Dedicated server without install-side SaveGames resolves the process LOCALAPPDATA save.
        const auto viaFallback=SelectWorldSaveFile(primary,L"ModTestServer",fallback);
        Need(viaFallback.Target==fallbackSav&&viaFallback.UsedProcessLocalAppData,"dedicated-server LOCALAPPDATA fallback save was not selected");
        // Without a fallback (explicit override or client), missing primary returns empty.
        const auto noFallback=SelectWorldSaveFile(primary,L"ModTestServer");
        Need(noFallback.Target.empty()&&!noFallback.UsedProcessLocalAppData,"unexpected save selected without fallback");
        // Primary takes precedence once present.
        fs::create_directories(primary);
        const auto primarySav=primary/L"ModTestServer.sav";
        {std::ofstream f(primarySav,std::ios::binary);f<<"SAVE";}
        const auto viaPrimary=SelectWorldSaveFile(primary,L"ModTestServer",fallback);
        Need(viaPrimary.Target==primarySav&&!viaPrimary.UsedProcessLocalAppData,"primary SaveGames directory did not take precedence");
        // Unknown slot returns empty.
        const auto missing=SelectWorldSaveFile(primary,L"BrandNewWorld",fallback);
        Need(missing.Target.empty()&&!missing.UsedProcessLocalAppData,"missing slot unexpectedly resolved");
        fs::remove_all(root);
    }
}
static void Transform() {
    {namespace V=PS::WorldBuildingRegistryValidation;
        const auto pending=V::Validate({{"vanilla-platform",1}},{1},{{"Dye","dye_station","dye-station",2}},{{1,0}},{{"platform",1}},V::ExpectedMode::ProtectPendingDefinition);
        Need(P::RemoveUnresolved(World(false),pending).bytes.empty(),"An enabled but pending dye station falsely blocked a world containing other buildings");
        Need(P::RemoveUnresolved(World(true),pending).bytes.empty(),"An enabled pending station already in the world was incorrectly removed");
    }
    {namespace V=PS::WorldBuildingRegistryValidation;
        // One broken mod: only pieces nothing can load are removed; other mods, registered or still pending, stay.
        P::Bytes rows;
        for(const auto& row:{Piece(1,"vanilla-platform",{2,3,4}),Piece(2,"removed-mod",{1}),Piece(3,"broken-mod",{1}),Piece(4,"pending-mod",{1})})
            rows.insert(rows.end(),row.begin(),row.end());
        const auto world=WrapPces(rows);
        struct Definition{const char* key;const char* id;std::uintptr_t object;bool failed;};
        const auto removed=[&](std::initializer_list<Definition> definitions,std::vector<std::string>* failed){
            std::vector<V::Expected> expected;
            for(const auto& row:definitions){
                if(V::SetAsideFailed(row.failed,row.key,failed))continue;
                if(!row.object)throw std::runtime_error("unresolved");
                expected.push_back({"Mod",row.key,row.id,row.object});
            }
            return P::RemoveUnresolved(world,V::Validate({{"vanilla-platform",1}},{1},expected,{{1,0}},{},
                V::ExpectedMode::ProtectPendingDefinition)).removedIds;
        };
        std::vector<std::string> failed;
        Need(removed({{"broken","",0,true},{"pending","pending-mod",2,false}},&failed)==std::vector<std::uint32_t>({2,3}),
            "one broken building mod changed which pieces are removed");
        Need(failed==std::vector<std::string>{"broken"},"broken building mod was not reported");
        // Not proven broken, or a caller that needs every definition: still no cleanup at all.
        Reject([&]{removed({{"unresolved","",0,false},{"pending","pending-mod",2,false}},&failed);});
        Reject([&]{removed({{"broken","",0,true},{"pending","pending-mod",2,false}},nullptr);});
    }
    const auto original=World(true);
    Need(P::Parse(original).pieces.size()==3,"fixture parse failed");
    Need(P::RemoveUnresolved(original,{"vanilla-platform","dye-station"}).bytes.empty(),"enabled content rewritten");
    const auto repair=P::RemoveUnresolved(original,{"vanilla-platform"});
    Need(repair.removedIds==std::vector<std::uint32_t>{2},"unrelated building removed");
    Need(repair.removedPersistenceIds==std::vector<std::string>{"dye-station"},"wrong orphan identity");
    Need(repair.bytes==World(false),"platform transform or unrelated world bytes changed");
    const auto clean=P::Parse(repair.bytes);
    Need(clean.pieces.size()==2&&clean.pieces[0].links==std::vector<std::uint32_t>{3}
        &&clean.pieces[1].id==3,"platform connections were not retained");
    Need(P::RemoveUnresolved(repair.bytes,{"vanilla-platform"}).bytes.empty(),"second cleanup was not a no-op");
    {
        auto rows=Piece(1,"vanilla-platform",{2,3,4});
        for(const auto& row:{Piece(2,"retired-siege-piece",{1}),Piece(3,"enabled-other-mod",{1}),Piece(4,"retired-siege-piece",{1})})rows.insert(rows.end(),row.begin(),row.end());
        auto pieces=Chunk("Pces",rows);P::Bytes mixed;U32(mixed,static_cast<std::uint32_t>(pieces.size()));mixed.insert(mixed.end(),pieces.begin(),pieces.end());
        for(const auto* tag:{"CUST","NOBJ","LATS","LEVL","LVLS","SAVE"})mixed=Chunk(tag,mixed);
        const auto retired=P::RemoveUnresolved(mixed,{"vanilla-platform","enabled-other-mod"});
        Need(retired.removedIds==std::vector<std::uint32_t>({2,4}),"removing Siege affected another mod or vanilla");
        const auto kept=P::Parse(retired.bytes);
        Need(kept.pieces.size()==2&&kept.pieces[0].id==1&&kept.pieces[1].id==3&&kept.pieces[0].links==std::vector<std::uint32_t>{3},"unrelated buildings or their retained links changed");
        // Kept-building restoration round-trip: capture removed pieces, stay untouched while mod is absent,
        // restore cleanly when mod returns, and retire duplicates on a second pass.
        Need(retired.removedPieces.size()==2&&retired.removedPieces[0].id==2&&retired.removedPieces[1].id==4,
            "removed building binary slices were not captured");
        const auto stillMissing=P::RestorePieces(retired.bytes,retired.removedPieces,{"vanilla-platform","enabled-other-mod"});
        Need(stillMissing.restoredIds.empty()&&stillMissing.bytes.empty()&&stillMissing.remaining.size()==2,
            "kept buildings restored before their mod returned");
        const auto restored=P::RestorePieces(retired.bytes,retired.removedPieces,{"vanilla-platform","enabled-other-mod","retired-siege-piece"});
        Need(restored.restoredIds.size()==2&&restored.remaining.empty()&&!restored.bytes.empty(),
            "kept buildings did not restore when mod returned");
        const auto afterRestore=P::Parse(restored.bytes);
        Need(afterRestore.pieces.size()==4,"restored world piece count mismatch");
        Need(P::RemoveUnresolved(restored.bytes,{"vanilla-platform","enabled-other-mod","retired-siege-piece"}).bytes.empty(),
            "restored world did not pass unresolved check");
        const auto secondPass=P::RestorePieces(restored.bytes,retired.removedPieces,{"vanilla-platform","enabled-other-mod","retired-siege-piece"});
        Need(secondPass.restoredIds.empty()&&secondPass.remaining.empty(),
            "duplicate kept buildings were not retired when already present");
        // Restored pieces must re-establish symmetric neighbor links on surviving pieces.
        Need(afterRestore.pieces[0].id==1&&afterRestore.pieces[0].links==std::vector<std::uint32_t>({3,2,4}),
            "restored building pieces did not restore symmetric back-links on surviving neighbors");
    }
    // Structural stability preservation: removing load-bearing modded pieces must anchor
    // connected surviving vanilla and unaffected mod pieces so Dominion's stability solver
    // does not prune/collapse the connected structure on load.
    {
        // Case A: Modded grounded foundation (1) supports vanilla wall (2) and unaffected mod roof (3).
        P::Bytes rows;
        for(const auto& row:{
            Piece(1,"mod-foundation",{2},0.0,1515.0f,true),
            Piece(2,"vanilla-wall",{1,3},150.0,1290.0f,false),
            Piece(3,"other-mod-roof",{2},300.0,1050.0f,false)})
            rows.insert(rows.end(),row.begin(),row.end());
        const auto repair=P::RemoveUnresolved(WrapPces(rows),{"vanilla-wall","other-mod-roof"});
        Need(repair.removedIds==std::vector<std::uint32_t>{1},"mod foundation not removed");
        Need(repair.stabilizedIds==std::vector<std::uint32_t>{2},"connected vanilla wall not anchored when modded foundation removed");
        const auto clean=P::Parse(repair.bytes);
        Need(clean.pieces.size()==2&&clean.pieces[0].id==2&&clean.pieces[0].forceMaxStability
            &&clean.pieces[1].id==3&&!clean.pieces[1].forceMaxStability,
            "connected vanilla/other-mod stability preservation failed");
    }
    {
        // Case B: Distant vanilla foundation (1) + load-bearing modded pillar (2, vertical equal-stability support)
        // + vanilla upper floor (3) + vanilla decorative roof (4). Removing pillar (2) must anchor (3).
        P::Bytes rows;
        for(const auto& row:{
            Piece(1,"vanilla-foundation",{2},0.0,1515.0f,true),
            Piece(2,"mod-pillar",{1,3},150.0,1515.0f,false),
            Piece(3,"vanilla-floor",{2,4},300.0,1515.0f,false),
            Piece(4,"vanilla-roof",{3,1},450.0,1100.0f,false)})
            rows.insert(rows.end(),row.begin(),row.end());
        const auto repair=P::RemoveUnresolved(WrapPces(rows),{"vanilla-foundation","vanilla-floor","vanilla-roof"});
        Need(repair.removedIds==std::vector<std::uint32_t>{2},"mod pillar not removed");
        Need(repair.stabilizedIds==std::vector<std::uint32_t>{3},"vanilla floor supported vertically by modded pillar was not anchored");
        const auto clean=P::Parse(repair.bytes);
        Need(clean.pieces[0].forceMaxStability&&clean.pieces[1].forceMaxStability&&!clean.pieces[2].forceMaxStability,
            "vertical support preservation mutated wrong pieces");
    }
    {
        // Case C: Modded horizontal bridge (2) connects vanilla foundation (1) to vanilla wing (3,4) at equal stability.
        // Removing bridge (2) severs wing (3,4) from all grounded anchors -> boundary piece (3) must be anchored.
        P::Bytes rows;
        for(const auto& row:{
            Piece(1,"vanilla-foundation",{2},0.0,1515.0f,true),
            Piece(2,"mod-bridge",{1,3},0.0,1200.0f,false),
            Piece(3,"vanilla-floor",{2,4},0.0,1200.0f,false),
            Piece(4,"other-mod-chest",{3},5.0,1200.0f,false)})
            rows.insert(rows.end(),row.begin(),row.end());
        const auto repair=P::RemoveUnresolved(WrapPces(rows),{"vanilla-foundation","vanilla-floor","other-mod-chest"});
        Need(repair.removedIds==std::vector<std::uint32_t>{2},"mod bridge not removed");
        Need(repair.stabilizedIds==std::vector<std::uint32_t>{3},"severed vanilla wing boundary piece was not anchored");
        const auto clean=P::Parse(repair.bytes);
        Need(clean.pieces[1].id==3&&clean.pieces[1].forceMaxStability&&!clean.pieces[2].forceMaxStability,
            "severed component anchor promotion failed");
    }
    {
        // Case D: Non-load-bearing decorative modded piece (3) sitting ON TOP of a supported vanilla floor (2)
        // backed by vanilla foundation (1). Removing (3) must NOT promote (2).
        P::Bytes rows;
        for(const auto& row:{
            Piece(1,"vanilla-foundation",{2},0.0,1515.0f,true),
            Piece(2,"vanilla-floor",{1,3},150.0,1200.0f,false),
            Piece(3,"mod-decor",{2},155.0,1000.0f,false)})
            rows.insert(rows.end(),row.begin(),row.end());
        const auto repair=P::RemoveUnresolved(WrapPces(rows),{"vanilla-foundation","vanilla-floor"});
        Need(repair.removedIds==std::vector<std::uint32_t>{3},"decorative mod piece not removed");
        Need(repair.stabilizedIds.empty(),"non-load-bearing decorative mod piece needlessly promoted supporting vanilla floor");
        const auto clean=P::Parse(repair.bytes);
        Need(clean.pieces[0].forceMaxStability&&!clean.pieces[1].forceMaxStability,
            "decorative removal altered vanilla floor stability flag");
    }
    Reject([&]{P::RemoveUnresolved(original,{});});
    auto malformed=original;P::PutU32(malformed,4,1);Reject([&]{P::RemoveUnresolved(malformed,{"vanilla-platform"});});
    malformed=original;malformed.pop_back();Reject([&]{P::Parse(malformed);});
    Need(original==World(true),"source bytes mutated");
}
static void Audit(const char* path,const char* retired,const char* expected=nullptr) {
    std::ifstream file(path,std::ios::binary);if(!file)throw std::runtime_error("save unavailable");
    const P::Bytes original(std::istreambuf_iterator<char>{file},{});const auto parsed=P::Parse(original);
    std::unordered_set<std::string> live;for(const auto& row:parsed.pieces)live.insert(row.persistenceId);
    if(retired&&std::string_view(retired)=="--list") {
        for(const auto& id:live)std::cout<<"Building identity: "<<id<<'\n';
        retired=nullptr;
    }
    if(live.empty())live.insert("audit-only-empty-world");
    Need(P::RemoveUnresolved(original,live).bytes.empty(),"all-live save unexpectedly rewritten");
    if(retired) {
        std::string_view ids(retired);
        while(!ids.empty()) {
            const auto end=ids.find(',');live.erase(std::string(ids.substr(0,end)));
            if(end==ids.npos)break;ids.remove_prefix(end+1);
        }
    }
    const auto repair=P::RemoveUnresolved(original,live);
    const auto retained=repair.bytes.empty()?parsed.pieces.size():P::Parse(repair.bytes).pieces.size();
    Need(retained+repair.removedIds.size()==parsed.pieces.size(),"record count changed unexpectedly");
    if(expected) {
        std::ifstream reference(expected,std::ios::binary);if(!reference)throw std::runtime_error("expected repaired payload unavailable");
        const P::Bytes knownClean(std::istreambuf_iterator<char>{reference},{});
        Need((repair.bytes.empty()?original:repair.bytes)==knownClean,"repair differs from preserved clean payload");
    }
    std::cout<<"Read-only save audit: records="<<parsed.pieces.size()<<", simulated removals="<<repair.removedIds.size()<<", retained="<<retained<<"; source file never written.\n";
}
int main(int argc,char** argv) {
    try {Policies();Transform();if(argc>=3&&std::string_view(argv[1])=="--audit-save")Audit(argv[2],argc>=4?argv[3]:nullptr,argc==5?argv[4]:nullptr);
        std::cout<<checks<<" world cleanup policy/byte-preservation checks passed.\n";return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
