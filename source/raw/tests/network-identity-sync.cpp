#include "Core/NetworkIdentitySync.h"
#include "Core/NativeWelcomeLayout.h"
#include "Core/NetworkIdentityState.h"
#include "Core/BuildingNetworkGuard.h"
#include <cassert>
#include <iostream>
#include <random>
#ifdef _WIN32
#include "Core/NetworkIdentityWelcome.h"
#include "Runtime/NativeWelcomeDiscovery.h"
#include <fstream>
#include <chrono>
#endif
using nlohmann::json;
using namespace PS::NetworkIdentitySync;
template<class F> void Refuses(F function) { bool rejected = false; try { function(); } catch (const std::exception&) { rejected = true; } assert(rejected); }
json Document() {
    return {{"kind", "RuneSchemaNetworkIdentityPlan"}, {"version", 1},
        {"registryOwners", {{"example", "definitions-v1"}}}, {"fixedLanes", {{"other", "fixed-v1"}}},
        {"lanes", {{"items", {{"prefixCount", std::size_t{2}}, {"prefixFingerprint", "vanilla-v1"},
            {"entries", json::array({{{"path", "/Example/A.A"}, {"identity", "a"}, {"type", "/Script/Dominion.ItemData"}}, {{"path", "/Example/B.B"}, {"identity", "b"}, {"type", "/Script/Dominion.ItemData"}}})}}}}}};
}
#ifdef _WIN32
namespace WelcomeTest {
using Lane=PS::NativeWelcomeLayout::Lane;
namespace D=PS::NativeWelcomeDiscovery;
struct Image {
    std::vector<unsigned char> Bytes=std::vector<unsigned char>(0x8000);
    IMAGE_NT_HEADERS64& Nt(){return *reinterpret_cast<IMAGE_NT_HEADERS64*>(Bytes.data()+0x80);}
    IMAGE_SECTION_HEADER* Sections(){return IMAGE_FIRST_SECTION(&Nt());}
    IMAGE_RUNTIME_FUNCTION_ENTRY& Function(){return *reinterpret_cast<IMAGE_RUNTIME_FUNCTION_ENTRY*>(Bytes.data()+0x4100);}
    explicit Image(Lane lane){
        auto* dos=reinterpret_cast<IMAGE_DOS_HEADER*>(Bytes.data());dos->e_magic=IMAGE_DOS_SIGNATURE;dos->e_lfanew=0x80;
        auto& nt=Nt();nt.Signature=IMAGE_NT_SIGNATURE;nt.FileHeader.Machine=IMAGE_FILE_MACHINE_AMD64;
        nt.FileHeader.NumberOfSections=2;nt.FileHeader.TimeDateStamp=0x13572468;nt.FileHeader.SizeOfOptionalHeader=sizeof(IMAGE_OPTIONAL_HEADER64);
        nt.OptionalHeader.Magic=IMAGE_NT_OPTIONAL_HDR64_MAGIC;nt.OptionalHeader.SizeOfImage=static_cast<DWORD>(Bytes.size());nt.OptionalHeader.SizeOfHeaders=0x400;
        nt.OptionalHeader.NumberOfRvaAndSizes=IMAGE_NUMBEROF_DIRECTORY_ENTRIES;nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION]={0x4100,sizeof(IMAGE_RUNTIME_FUNCTION_ENTRY)};
        auto* sections=Sections();sections[0].VirtualAddress=0x1000;sections[0].Misc.VirtualSize=0x2000;sections[0].SizeOfRawData=0x2000;
        sections[0].Characteristics=IMAGE_SCN_MEM_READ|IMAGE_SCN_MEM_EXECUTE;
        sections[1].VirtualAddress=0x4000;sections[1].Misc.VirtualSize=0x2000;sections[1].SizeOfRawData=0x2000;sections[1].Characteristics=IMAGE_SCN_MEM_READ;
        std::fill(Bytes.begin()+0x1000,Bytes.begin()+0x3000,0xcc);
        Function()={0x1100,0x1400,0x4200};Bytes[0x4200]=1;
        Put(lane,0x1200);
    }
    void Put(Lane lane,std::size_t at){auto code=PS::NativeWelcomeLayout::CodeFor(lane);assert(at+code.size()<=Bytes.size());std::copy(code.begin(),code.end(),Bytes.begin()+at);}
    D::Result Resolve(Lane lane){return D::ResolveImage(Bytes.data(),lane);}
};
void Synthetic(){
    for(auto lane:{Lane::SteamClient,Lane::GamePassClient,Lane::DedicatedServer}){
        Image image(lane);const auto code=PS::NativeWelcomeLayout::CodeFor(lane);
        auto found=image.Resolve(lane);assert(found.Fallback&&found.CallsiteRva==0x1200&&found.Offset==0x860&&found.FunctionBegin==0x1100&&found.FunctionEnd==0x1400);
        auto moved=image;std::fill_n(moved.Bytes.begin()+0x1200,code.size(),0xcc);moved.Put(lane,0x1300);assert(moved.Resolve(lane).CallsiteRva==0x1300);
        for(std::size_t i=0;i<code.size();++i){auto altered=image;altered.Bytes[0x1200+i]^=1;Refuses([&]{altered.Resolve(lane);});}
        auto duplicate=image;duplicate.Put(lane,0x1500);Refuses([&]{duplicate.Resolve(lane);}); // second match has no containing function
        auto noncode=image;noncode.Put(lane,0x4400);assert(noncode.Resolve(lane).CallsiteRva==0x1200);
        auto secondSection=image;secondSection.Nt().FileHeader.NumberOfSections=3;auto& section=secondSection.Sections()[2];section.VirtualAddress=0x6000;section.Misc.VirtualSize=0x1000;section.Characteristics=IMAGE_SCN_MEM_READ|IMAGE_SCN_MEM_EXECUTE;secondSection.Put(lane,0x6100);Refuses([&]{secondSection.Resolve(lane);});
        section.Characteristics|=IMAGE_SCN_MEM_WRITE;assert(secondSection.Resolve(lane).CallsiteRva==0x1200);
        auto exactEnd=image;exactEnd.Function().EndAddress=0x1200+static_cast<DWORD>(code.size());assert(exactEnd.Resolve(lane).Offset==0x860);
        --exactEnd.Function().EndAddress;Refuses([&]{exactEnd.Resolve(lane);});
        auto truncated=image;std::fill_n(truncated.Bytes.begin()+0x1200,code.size(),0xcc);truncated.Put(lane,0x3000-code.size()+1);Refuses([&]{truncated.Resolve(lane);});
        auto wrong=image;Refuses([&]{wrong.Resolve(lane==Lane::GamePassClient?Lane::SteamClient:Lane::GamePassClient);});
        auto missing=image;missing.Nt().OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION]={};Refuses([&]{missing.Resolve(lane);});
        auto bad=image;bad.Function().UnwindData=0x7000;Refuses([&]{bad.Resolve(lane);});
        bad=image;bad.Bytes[0x4200]=0;Refuses([&]{bad.Resolve(lane);});
        bad=image;bad.Function().BeginAddress=0x1400;Refuses([&]{bad.Resolve(lane);});
        bad=image;bad.Nt().OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION].Size=13;Refuses([&]{bad.Resolve(lane);});
        bad=image;bad.Nt().OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION].VirtualAddress=0x7ffc;Refuses([&]{bad.Resolve(lane);});
        bad=image;bad.Sections()[1].VirtualAddress=0x2000;Refuses([&]{bad.Resolve(lane);});
        bad=image;bad.Sections()[0].VirtualAddress=0xfffff000;Refuses([&]{bad.Resolve(lane);});
        bad=image;bad.Nt().OptionalHeader.SizeOfHeaders=0x100;Refuses([&]{bad.Resolve(lane);});
        bad=image;bad.Nt().FileHeader.NumberOfSections=97;Refuses([&]{bad.Resolve(lane);});
        bad=image;bad.Nt().OptionalHeader.SizeOfImage=0xffffffff;Refuses([&]{bad.Resolve(lane);});
        Refuses([&]{image.Resolve(Lane::Unknown);});
        auto* pages=static_cast<unsigned char*>(VirtualAlloc(nullptr,image.Bytes.size(),MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));assert(pages);
        std::copy(image.Bytes.begin(),image.Bytes.end(),pages);DWORD old=0;assert(VirtualProtect(pages+0x1000,0x1000,PAGE_NOACCESS,&old));
        Refuses([&]{D::ResolveImage(pages,lane);});assert(VirtualProtect(pages+0x1000,0x1000,old,&old));
        assert(VirtualProtect(pages+0x4000,0x1000,PAGE_NOACCESS,&old));Refuses([&]{D::ResolveImage(pages,lane);});assert(VirtualProtect(pages+0x4000,0x1000,old,&old));assert(VirtualFree(pages,0,MEM_RELEASE));
    }
    for(const auto& site:PS::NativeWelcomeLayout::Sites){
        Image known(site.Role);known.Nt().FileHeader.TimeDateStamp=site.Stamp;known.Nt().OptionalHeader.SizeOfImage=site.ImageSize;
        Refuses([&]{known.Resolve(site.Role);}); // a known profile's missing/changed address cannot escape into discovery
        Refuses([&]{known.Resolve(site.Role==Lane::GamePassClient?Lane::SteamClient:Lane::GamePassClient);});
    }
    PS::Storefront::Detection detection;assert(D::DetectLane(detection)==Lane::Unknown);
    detection.Value=PS::Storefront::Kind::SteamEpic;assert(D::DetectLane(detection)==Lane::SteamClient);
    detection.DedicatedServer=true;assert(D::DetectLane(detection)==Lane::DedicatedServer);
    detection.HasPackageIdentity=true;assert(D::DetectLane(detection)==Lane::Unknown);
    detection.DedicatedServer=false;detection.Value=PS::Storefront::Kind::GamePass;assert(D::DetectLane(detection)==Lane::GamePassClient);
    detection.SteamLauncher=true;assert(D::DetectLane(detection)==Lane::Unknown);
    Refuses([]{D::ResolveImage(nullptr,Lane::SteamClient);});
    Refuses([]{D::ResolveImage(reinterpret_cast<const unsigned char*>(UINTPTR_MAX-32),Lane::SteamClient);});
}
void RealImage(const char* mode,const char* filename){
    const std::string kind(mode);const auto lane=kind=="--gamepass-image"?Lane::GamePassClient:kind=="--server-pe"?Lane::DedicatedServer:Lane::SteamClient;
    assert(kind=="--gamepass-image"||kind=="--server-pe"||kind=="--steam-pe");
    std::ifstream input(filename,std::ios::binary|std::ios::ate);assert(input.good());const auto length=input.tellg();assert(length>4096&&length<=512*1024*1024);std::vector<unsigned char> bytes(static_cast<std::size_t>(length));input.seekg(0);input.read(reinterpret_cast<char*>(bytes.data()),length);assert(input.good());
    auto* dos=reinterpret_cast<IMAGE_DOS_HEADER*>(bytes.data());assert(dos->e_magic==IMAGE_DOS_SIGNATURE&&dos->e_lfanew>=sizeof(*dos)&&dos->e_lfanew<=4096);
    auto* nt=reinterpret_cast<IMAGE_NT_HEADERS64*>(bytes.data()+dos->e_lfanew);assert(nt->Signature==IMAGE_NT_SIGNATURE&&nt->OptionalHeader.SizeOfImage<=512*1024*1024);
    if(kind!="--gamepass-image"){
        std::vector<unsigned char> mapped(nt->OptionalHeader.SizeOfImage);assert(nt->OptionalHeader.SizeOfHeaders<=bytes.size()&&nt->OptionalHeader.SizeOfHeaders<=mapped.size());std::copy_n(bytes.data(),nt->OptionalHeader.SizeOfHeaders,mapped.data());
        const auto* sections=IMAGE_FIRST_SECTION(nt);assert(nt->FileHeader.NumberOfSections<=96);
        for(std::size_t i=0;i<nt->FileHeader.NumberOfSections;++i){const auto& s=sections[i];assert(s.PointerToRawData<=bytes.size()&&s.SizeOfRawData<=bytes.size()-s.PointerToRawData&&s.VirtualAddress<=mapped.size()&&s.SizeOfRawData<=mapped.size()-s.VirtualAddress);std::copy_n(bytes.data()+s.PointerToRawData,s.SizeOfRawData,mapped.data()+s.VirtualAddress);}
        bytes=std::move(mapped);
    }
    std::cerr<<"Image loaded; validating known profile\n";auto profile=D::ResolveImage(bytes.data(),lane);assert(!profile.Fallback&&profile.Offset==0x860);
    bytes[profile.CallsiteRva]^=1;Refuses([&]{D::ResolveImage(bytes.data(),lane);});bytes[profile.CallsiteRva]^=1;
    dos=reinterpret_cast<IMAGE_DOS_HEADER*>(bytes.data());nt=reinterpret_cast<IMAGE_NT_HEADERS64*>(bytes.data()+dos->e_lfanew);nt->FileHeader.TimeDateStamp^=0x80000000;assert(!PS::NativeWelcomeLayout::Known(nt->FileHeader.TimeDateStamp,nt->OptionalHeader.SizeOfImage));
    std::cerr<<"Known profile passed; checking relocated contract\n";const auto started=std::chrono::steady_clock::now();auto discovered=D::ResolveImage(bytes.data(),lane);
    assert(discovered.Fallback&&discovered.CallsiteRva==profile.CallsiteRva&&discovered.Offset==profile.Offset);
    std::cout<<"Real image known profile and unknown-fingerprint fallback verified at RVA 0x"<<std::hex<<discovered.CallsiteRva<<std::dec<<" in "<<std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count()<<" ms\n";
}
}
#endif

int Checks() {
#ifdef _WIN32
    WelcomeTest::Synthetic();
#endif
    using namespace PS::NativeWelcomeLayout;
    assert(Find(0x2b8b37bd,0x0c982000).Address == 0x03fd329a);
    assert(Verify(SteamCode,Find(0x2b8b37bd,0x0c982000).Code)==0x860);
    Refuses([]{Find(0x2b8b37be,0x0c982000);});
    Refuses([]{Find(0x2b8b37bd,0x0dfd6000);}); // server identity cannot select the Steam client lane
    assert(Find(0x1dda6671,0x0dfd6000).Address == 0x047869fa);
    assert(Find(0xc25162a0,0x0dd6f000).Address == 0x04f6b581);
    assert(Verify(SteamCode,Find(0x1dda6671,0x0dfd6000).Code)==0x860);
    assert(Verify(GamePassCode,Find(0xc25162a0,0x0dd6f000).Code)==0x860);
    Refuses([]{Find(0x1dda6671,0x0dfd6001);});
    Refuses([]{Find(0xc25162a1,0x0dd6f000);});
    auto alteredGamePass=std::to_array(GamePassCode);alteredGamePass.back()^=1;
    Refuses([&]{Verify(alteredGamePass,Find(0xc25162a0,0x0dd6f000).Code);});
    assert(Find(0x00a58497,0x0de46000).Address == 0x0476b5ba);
    Refuses([]{Find(0x00a58498,0x0de46000);});
    assert(Find(0x7dd5db8a,0x0dfdf000).Address == 0x04787a6a); // Luminance Steam: unique existing call-site signature.
    assert(Find(0x65a36e69,0x0c983000).Address == 0x03fd2a1a); // Luminance dedicated server.
    assert(Find(0x219ee837,0x0dd6d000).Address == 0x04f6a911); // Luminance Game Pass code-only image.
    Refuses([]{Find(0x65a36e6a,0x0c983000);});

    std::array<unsigned char,23> site{0x48,0x8b,0x8e,0xa8,0x01,0x00,0x00,0x4c,0x8d,0x45,0x90,0x48,0x8b,0xd3,0x48,0x8b,0x01,0xff,0x90,0x60,0x08,0x00,0x00};
    assert(Verify(site) == 0x860);
    site[19] = 0x58; Refuses([&]{Verify(site);});
    assert(Verify(GamePassCode, Find(0x315b2d33, 0x0dbc7000).Code) == 0x860);
    using namespace PS::NetworkIdentityState;
    assert(!RecordNativeEnrollment(0,2,"quest-id"));
    assert(RecordNativeEnrollment(1,2,"quest-id"));
    assert(HasNativeEnrollment(1,2,"quest-id"));
    assert(!HasNativeEnrollment(3,2,"quest-id") && !HasNativeEnrollment(1,3,"quest-id") && !HasNativeEnrollment(1,2,"other-id"));
    Reset(); SetAuthorityOrderProof("verified-authority"); assert(GetAuthorityOrderProof()=="verified-authority");
    assert(!HasNativeEnrollment(1,2,"quest-id"));
    Reset(); assert(GetAuthorityOrderProof().empty());
    SetAuthorityOrderProof("verified-buildings",900);assert(GetAuthorityBuildingCount()==900);
    SetAuthorityOrderProof({});assert(GetAuthorityBuildingCount()==0);
    SetAuthorityBuildingCount(450);assert(GetAuthorityBuildingCount()==450&&GetAuthorityOrderProof().empty());
    SetAuthorityOrderProof("verified-buildings",900);Reset();assert(GetAuthorityBuildingCount()==0);
    auto local = Document(), server = local;
    std::swap(server["lanes"]["items"]["entries"][0], server["lanes"]["items"]["entries"][1]);
    const auto untouched = local.dump();
    assert((Plan(local, server).at("items") == std::vector<std::size_t>{1, 0}));
    assert(local.dump() == untouched);
    {
        // Server order wins; a client-only building does not disable shared/native placement.
        auto client=Document(), authority=client;
        auto clientLane=client["lanes"]["items"];
        for(auto& row:clientLane["entries"])row["type"]="/Script/Dominion.BuildingPieceData";
        auto serverLane=clientLane;
        serverLane["entries"]=json::array({clientLane["entries"][1],clientLane["entries"][0]});
        clientLane["entries"].push_back({{"path","/Example/C.C"},{"identity","c"},{"type","/Script/Dominion.BuildingPieceData"}});
        client["lanes"]={{"BUILDING",clientLane}};authority["lanes"]={{"BUILDING",serverLane}};
        const auto order=Plan(client,authority).at("BUILDING");
        assert((order==std::vector<std::size_t>{1,0,2}));
        std::vector<std::string> serverRows{"native-0","native-1","b","a"}, clientRows{"native-0","native-1"};
        for(auto index:order)clientRows.push_back(clientLane["entries"][index]["identity"].get<std::string>());
        const auto fingerprint=[](const auto& rows,std::size_t count){return PS::NetworkIdentityPlan::Fingerprint(std::span(rows).first(count));};
        PS::BuildingNetworkGuard::Registry serverIds{2,serverRows.size(),fingerprint(serverRows,2),fingerprint(serverRows,serverRows.size())};
        PS::BuildingNetworkGuard::Registry clientIds{2,clientRows.size(),fingerprint(clientRows,2),fingerprint(clientRows,clientRows.size()),serverRows.size(),fingerprint(clientRows,serverRows.size())};
        for(std::size_t id=0;id<serverRows.size();++id){assert(clientRows[id]==serverRows[id]);assert(!PS::BuildingNetworkGuard::Rejection(clientIds,serverIds,id));assert(!PS::BuildingNetworkGuard::Rejection(serverIds,clientIds,id));}
        assert(PS::BuildingNetworkGuard::Rejection(clientIds,serverIds,4));
    }
    std::vector<int> forward{11, 22}, reverse{0, 1};
    const auto beforeForward = forward, beforeReverse = reverse;
    Refuses([&]{Commit([&]{forward = {22, 11}; throw std::runtime_error("interrupted second table");}, []{return true;}, [&]{forward = beforeForward; reverse = beforeReverse;});});
    assert(forward == beforeForward && reverse == beforeReverse);
    Refuses([&]{Commit([&]{forward = {22, 11}; reverse = {1, 0};}, []{return false;}, [&]{forward = beforeForward; reverse = beforeReverse;});});
    assert(forward == beforeForward && reverse == beforeReverse);
    Commit([&]{forward = {22, 11}; reverse = {1, 0};}, [&]{return forward[reverse[0]] == 11 && forward[reverse[1]] == 22;}, [&]{forward = beforeForward; reverse = beforeReverse;});
    assert((forward == std::vector<int>{22, 11}));
    assert((Plan(local, local).at("items") == std::vector<std::size_t>{0, 1}));
    assert(Parse(server.dump()) == server);
    { auto changed=server; changed["registryOwners"]["example"]="older-definition"; assert(Plan(local,changed)==Plan(local,server)); }
    { auto bad=server; bad["fixedLanes"]["unexpected"]="changed"; Refuses([&]{Plan(local,bad);}); }
    { auto bad = server; bad["lanes"]["items"]["prefixCount"] = std::size_t{3}; Refuses([&]{Plan(local, bad);}); }
    { auto bad = server; bad["lanes"]["items"]["prefixFingerprint"] = "other-native-order"; Refuses([&]{Plan(local, bad);}); }
    { auto bad = server; bad["lanes"]["items"]["entries"][0]["identity"] = "wrong"; Refuses([&]{Plan(local, bad);}); }
    { auto bad = server; bad["lanes"]["items"]["entries"][0]["type"] = "/Script/Dominion.RecipeData"; Refuses([&]{Plan(local, bad);}); }
    { auto missing = local; missing["lanes"]["items"]["entries"].erase(0); Refuses([&]{Plan(missing,server);}); }
    auto extras=local;
    extras["lanes"]["items"]["entries"].insert(extras["lanes"]["items"]["entries"].begin(),json{{"path","/ClientOnly/C.C"},{"identity","extra"},{"type","/Script/Dominion.ItemData"}});
    assert((Plan(extras,server).at("items")==std::vector<std::size_t>{2,1,0}));
    auto buildings=extras,hostBuildings=server;
    buildings["lanes"]["BUILDING"]=buildings["lanes"]["items"];
    hostBuildings["lanes"]["BUILDING"]=hostBuildings["lanes"]["items"];
    assert((Plan(buildings,hostBuildings).at("BUILDING")==std::vector<std::size_t>{2,1,0}));
    buildings["lanes"]["network:FarmPlants:/Script/Dominion.FarmPlantDataSubsystem"]=buildings["lanes"]["items"];
    hostBuildings["lanes"]["network:FarmPlants:/Script/Dominion.FarmPlantDataSubsystem"]=hostBuildings["lanes"]["items"];
    assert((Plan(buildings,hostBuildings).at("network:FarmPlants:/Script/Dominion.FarmPlantDataSubsystem")==std::vector<std::size_t>{2,1,0}));
    // A late join only changes that client's tables; reconnects may use a different authority order.
    const auto authorityBeforeJoins = server.dump();
    auto firstClient = extras, lateClient = extras;
    const auto align = [](json& client, const json& authority) {
        for (const auto& [key, order] : Plan(client, authority)) {
            const auto original = client["lanes"][key]["entries"];
            for (std::size_t i = 0; i < order.size(); ++i) client["lanes"][key]["entries"][i] = original.at(order[i]);
        }
    };
    align(firstClient, server);
    const auto firstClientAfterJoin = firstClient.dump();
    align(lateClient, server);
    assert(server.dump() == authorityBeforeJoins && firstClient.dump() == firstClientAfterJoin);
    assert(lateClient == firstClient);
    assert((Plan(lateClient, server).at("items") == std::vector<std::size_t>{0, 1, 2}));
    align(lateClient, local);
    assert((Plan(lateClient, local).at("items") == std::vector<std::size_t>{0, 1, 2}));
    assert(lateClient["lanes"]["items"]["entries"][2]["identity"] == "extra");
    assert(firstClient.dump() == firstClientAfterJoin && server.dump() == authorityBeforeJoins);
    { auto bad = server; bad["lanes"]["items"]["entries"][0] = bad["lanes"]["items"]["entries"][1]; Refuses([&]{Validate(bad);}); }
    { auto bad = server; bad["lanes"]["items"]["prefixCount"] = std::size_t{65535}; Refuses([&]{Validate(bad);}); }
    { auto bad = server; bad["lanes"]["items"]["entries"][0]["path"] = "/../escape"; Refuses([&]{Validate(bad);}); }
    { auto bad = server; bad["lanes"]["items"]["prefixCount"] = -1; Refuses([&]{Validate(bad);}); }
    Refuses([]{Parse(std::string(MaxDocument + 1, ' '));});
    Refuses([]{ParseJson(std::string(17,'[')+"0"+std::string(17,']'));});
    {std::string many="[";for(std::size_t i=0;i<MaxJsonEvents;++i)many+="0,";many+="0]";Refuses([&]{ParseJson(many);});}
#ifdef _WIN32
    using namespace PS::NetworkIdentityWelcome;
    // Frozen Python zlib and Windows XPRESS streams exercise independent encoders.
    assert(DecodeWire("runeschema-ids-v2:EQAAAHjaq1YqyC8qSUzKSVWyKikqTa0FADonBpA=")==R"({"portable":true})");
    if(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"wine_get_version"))
        Refuses([&]{DecodeWire("runeschema-ids-v1:EQAAAApR5cAYAKIEEQAAAAAAAAARAAAAAAAAABEAAAB7InBvcnRhYmxlIjp0cnVlfQ==");});
    else assert(DecodeWire("runeschema-ids-v1:EQAAAApR5cAYAKIEEQAAAAAAAAARAAAAAAAAABEAAAB7InBvcnRhYmxlIjp0cnVlfQ==")==R"({"portable":true})");
    {auto frame=Unbase64(std::string_view("runeschema-ids-v2:EQAAAHjaq1YqyC8qSUzKSVWyKikqTa0FADonBpA=").substr(WelcomePrefix.size()));
        auto trailing=frame;trailing.push_back(0);Refuses([&]{DecodeWire(std::string(WelcomePrefix)+Base64(trailing));});
        auto corrupt=frame;corrupt.back()^=1;Refuses([&]{DecodeWire(std::string(WelcomePrefix)+Base64(corrupt));});
        frame.pop_back();Refuses([&]{DecodeWire(std::string(WelcomePrefix)+Base64(frame));});}
    assert(Reusable("roster","roster",true));
    assert(!Reusable("roster","roster",false));
    assert(!Reusable("","",true));
    assert(!Reusable("AB","BA",true));
    assert(!Reusable(std::string("A\0B",3),std::string("A\0C",3),true));
    OfferCache cache;
    assert(cache.Refresh(server) && !cache.Refresh(server));
    assert(cache.Proof == OrderProof(server) && Decode(cache.Token,local)==server);
    auto changedOffer=server;
    changedOffer["sourceVersions"]={{"example","2"}};
    assert(cache.Refresh(changedOffer) && cache.Proof==OrderProof(server));
    assert(Decode(cache.Token,local)==changedOffer);
    assert(cache.Refresh(local) && cache.Proof==OrderProof(local));
    auto invalidOffer=local;
    invalidOffer["lanes"]["items"]["entries"][0]["identity"]="";
    Refuses([&]{cache.Refresh(invalidOffer);});
    assert(!cache.Refresh(local) && Decode(cache.Token,local)==local);
    cache={};
    assert(cache.Refresh(local));
    const auto token = Encode(server); assert(token.starts_with("runeschema-ids-v2:")); assert(token.size() < MaxWelcome && Decode(token, local) == server);
    {
        auto legacy=server;legacy["indexEncoding"]="identity-delta-v1";auto& lane=legacy["lanes"]["items"];
        lane["identityProof"]=PS::CacheBundleIO::Hash(CanonicalEntries(lane["entries"]).dump());
        lane["sources"]=json::array({PS::HelpyCacheSources::Source("/Example/A.A")});lane["entries"]=json::array({1,-1});
        const auto legacyToken=EncodeWire(legacy);assert(legacyToken&&Decode(*legacyToken,local)==server);
        lane["entries"]=json::array({1,0});Refuses([&]{Decode(*EncodeWire(legacy),local);});
    }
    assert(Decode(token,extras)==server);
    {
        auto tagged = server;
        tagged["runeSchemaBuild"] = "1.0.2";
        const auto welcome = Decode(Encode(tagged), extras);
        CheckBuild(welcome, "1.0.2");
        for (auto incompatible : {server, tagged}) {
            bool skipped = false;
            try { CheckBuild(incompatible, "1.0.1"); } catch (const Incompatible&) { skipped = true; }
            assert(skipped);
        }
        const auto plan = Plan(extras, welcome);
        auto actual = extras;
        auto& rows = actual["lanes"]["items"]["entries"];
        std::swap(rows[0],rows[2]);
        VerifyApplied(extras, plan, actual);
        Refuses([&]{ VerifyApplied(extras, plan, extras); });
        for (const auto index : {0, 2}) {
            auto wrong = actual;
            wrong["lanes"]["items"]["entries"][index]["type"] = "/Script/Dominion.RecipeData";
            Refuses([&]{ VerifyApplied(extras, plan, wrong); });
        }
        actual["lanes"]["items"]["prefixFingerprint"] = "changed";
        Refuses([&]{ VerifyApplied(extras, plan, actual); });
    }
    auto sameSource=local;
    sameSource["lanes"]["items"]["entries"].push_back({{"path","/Example/Items/New.New"},{"identity","extra-same-source"},{"type","/Script/Dominion.ItemData"}});
    assert(Decode(token,sameSource)==server);
    assert((Plan(sameSource,Decode(token,sameSource)).at("items")==std::vector<std::size_t>{1,0,2}));
    auto absent=local;absent["lanes"]["items"]["entries"].erase(0);Refuses([&]{Decode(token,absent);});
    PS::HelpyCacheSources::Reset(); PS::HelpyCacheSources::SetDisplayName("Example","Example","1.0");
    assert(PS::HelpyCacheSources::Versions()==PS::HelpyCacheSources::Snapshot().Versions);
    assert(PS::HelpyCacheSources::Versions().at("example")=="1.0");
    auto versions=server; versions["sourceVersions"]={{"example","2.0"}};
    auto older=local; older["sourceVersions"]={{"example","1.0"}};
    assert(Decode(Encode(versions),older)==versions && Plan(older,versions)==Plan(local,server));
    { auto bad = local; bad["lanes"]["items"]["entries"][0]["identity"] = "wrong"; Refuses([&]{Decode(token, bad);}); }
    { auto bad = local; bad["lanes"]["items"]["entries"][0]["type"] = "/Script/Dominion.RecipeData"; Refuses([&]{Decode(token, bad);}); }
    for (const auto* malformed : {"=AAA", "A===", "AA=A", "!!!!", "AB==", "AAB="}) Refuses([&]{Unbase64(malformed);});
    Refuses([&]{Decode(token.substr(0, token.size() - 1), local);});
    auto damaged = Unbase64(std::string_view(token).substr(WelcomePrefix.size()));
    damaged[0] = damaged[1] = damaged[2] = damaged[3] = 255;
    Refuses([&]{Decode(std::string(WelcomePrefix) + Base64(damaged), local);});
    auto large = Document();
    for (int i = 0; i < 4000; ++i) large["lanes"]["items"]["entries"].push_back({{"path", "/Example/Items/RepeatedPrefix/Item_" + std::to_string(i)}, {"identity", "item-" + std::to_string(i)}, {"type", "/Script/Dominion.ItemData"}});
    assert(Decode(Encode(large), large) == large);
    std::reverse(large["lanes"]["items"]["entries"].begin(), large["lanes"]["items"]["entries"].end());
    assert(Decode(Encode(large), large) == large);
    auto many=Document();
    for(int i=0;i<12;++i)many["lanes"]["lane"+std::to_string(i)]=Document()["lanes"]["items"];
    const auto fullToken=Encode(many);
    assert(Decode(fullToken,many)==many);
    const auto wire=ParseJson(DecodeWire(fullToken));
    for(const auto& lane:wire.at("lanes"))assert(lane.at("entryEncoding")=="asset-path-v2");
    auto mixed=large;
    for(int i=4000;i<5000;++i)mixed["lanes"]["items"]["entries"].push_back({{"path","/Example/Item_"+std::to_string(i)},{"identity","item-"+std::to_string(i)},{"type","/Script/Dominion.ItemData"}});
    for(auto& row:mixed["lanes"]["items"]["entries"])row["path"]="/Example/"+std::string(1800,'x')+row["path"].get<std::string>();
    mixed["lanes"]["BUILDING"]=Document()["lanes"]["items"];
    auto mixedClient=mixed;
    mixedClient["lanes"]["BUILDING"]["entries"].push_back({{"path","/Example/Extra.Extra"},{"identity","extra-building"},{"type","/Script/Dominion.ItemData"}});
    assert(Decode(Encode(mixed),mixedClient)==mixed); // Large compact lane plus an exact lane with same-source extras.
    auto broad=Document();std::mt19937_64 random(1);
    for(int i=0;i<800;++i){std::vector<unsigned char> version(48);for(auto& byte:version)byte=static_cast<unsigned char>(random());broad["sourceVersions"]["capacityfixture"+std::to_string(i)]=Base64(version);}
    const auto broadToken=Encode(broad);assert(broadToken.size()>48*1024&&broadToken.size()<=MaxWelcome&&Decode(broadToken,local)==broad);
    auto dense=broad;for(int i=0;i<800;++i){std::vector<unsigned char> identity(48);for(auto& byte:identity)byte=static_cast<unsigned char>(random());dense["registryOwners"]["capacityfixture"+std::to_string(i)]=Base64(identity);}
    const auto reduced=Decode(Encode(dense),local);assert(reduced.value("telemetryOmitted",false)&&reduced.at("lanes")==dense.at("lanes")&&reduced.at("fixedLanes")==dense.at("fixedLanes"));
    assert(OrderProof(reduced)==OrderProof(dense));
    {auto wrong=reduced;wrong["lanes"]["items"]["entries"][0]["identity"]="different";assert(OrderProof(wrong)!=OrderProof(reduced));}
    {auto tooMany=broad;for(std::size_t i=800;i<=MaxSources;++i)tooMany["sourceVersions"]["capacityfixture"+std::to_string(i)]="1";Refuses([&]{Validate(tooMany);});}
    PS::HelpyCacheSources::Reset();
    for(std::size_t i=0;i<MaxSources;++i)PS::HelpyCacheSources::SetDisplayName("capacityfixture"+std::to_string(i),"Capacity fixture","1");
    assert(PS::HelpyCacheSources::Snapshot().Versions.size()==MaxSources);
    PS::HelpyCacheSources::SetDisplayName("overflow","Capacity fixture","1");assert(PS::HelpyCacheSources::Snapshot().Versions.size()==MaxSources);
    PS::HelpyCacheSources::SetDisplayName("capacityfixture0","Updated fixture","2");assert(PS::HelpyCacheSources::Snapshot().Versions.at("capacityfixture0")=="2");
    PS::HelpyCacheSources::Reset();
    {
        // Per-lane best-effort alignment: a missing mod in one lane or a differing
        // fixedLane does not stop compatible lanes (like items and BUILDING) from aligning.
        auto multiServer = Document();
        std::swap(multiServer["lanes"]["items"]["entries"][0], multiServer["lanes"]["items"]["entries"][1]);
        auto buildingLane = Document()["lanes"]["items"];
        for (auto& row : buildingLane["entries"]) row["type"] = "/Script/Dominion.BuildingPieceData";
        std::swap(buildingLane["entries"][0], buildingLane["entries"][1]);
        multiServer["lanes"]["BUILDING"] = buildingLane;
        auto spellLane = Document()["lanes"]["items"];
        spellLane["entries"] = json::array({
            {{"path", "/SpellMod/Fireball.Fireball"}, {"identity", "spell-fire"}, {"type", "/Script/Dominion.SpellData"}},
            {{"path", "/SpellMod/Icebolt.Icebolt"}, {"identity", "spell-ice"}, {"type", "/Script/Dominion.SpellData"}}
        });
        multiServer["lanes"]["SPELLS"] = spellLane;
        multiServer["fixedLanes"]["other"] = "server-fixed-v2";

        auto multiClient = Document();
        multiClient["lanes"]["items"]["entries"].insert(multiClient["lanes"]["items"]["entries"].begin(),
            json{{"path", "/ClientOnly/ExtraItem.ExtraItem"}, {"identity", "extra-item"}, {"type", "/Script/Dominion.ItemData"}});
        auto clientBuildings = Document()["lanes"]["items"];
        for (auto& row : clientBuildings["entries"]) row["type"] = "/Script/Dominion.BuildingPieceData";
        clientBuildings["entries"].push_back({{"path", "/ClientOnly/ExtraWall.ExtraWall"}, {"identity", "extra-wall"}, {"type", "/Script/Dominion.BuildingPieceData"}});
        multiClient["lanes"]["BUILDING"] = clientBuildings;
        auto clientSpells = spellLane;
        clientSpells["entries"].erase(1); // client is missing Icebolt
        multiClient["lanes"]["SPELLS"] = clientSpells;

        const auto multiToken = Encode(multiServer);
        Refuses([&]{ Decode(multiToken, multiClient); }); // strict Decode still rejects
        auto decoded = DecodeBestEffort(multiToken, multiClient);
        assert(decoded.Document["lanes"].contains("items") && decoded.Document["lanes"].contains("BUILDING"));
        assert(!decoded.Document["lanes"].contains("SPELLS") && decoded.SkippedLanes.contains("SPELLS"));

        const auto bestPlan = PlanBestEffort(multiClient, decoded.Document, decoded.SkippedLanes);
        assert(!bestPlan.FixedLanesMatched && bestPlan.DifferingFixedLanes == std::vector<std::string>{"other"});
        assert(bestPlan.AlignedLanes.size() == 2 && bestPlan.SkippedLanes.contains("SPELLS"));
        assert((bestPlan.Order.at("items") == std::vector<std::size_t>{2, 1, 0}));
        assert((bestPlan.Order.at("BUILDING") == std::vector<std::size_t>{1, 0, 2}));
        assert((bestPlan.Order.at("SPELLS") == std::vector<std::size_t>{0})); // untouched identity

        auto applied = multiClient;
        for (const auto& [laneKey, perm] : bestPlan.Order) {
            const auto orig = applied["lanes"][laneKey]["entries"];
            for (std::size_t i = 0; i < perm.size(); ++i) applied["lanes"][laneKey]["entries"][i] = orig.at(perm[i]);
        }
        VerifyApplied(multiClient, bestPlan.Order, applied);
    }
#endif
    std::cout << "Network identity synchronization planning checks passed\n";
    return 0;
}
int main(int argc,char** argv) { try { const auto result=Checks();
#ifdef _WIN32
if(argc==3)WelcomeTest::RealImage(argv[1],argv[2]);
#endif
return result; } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; } }
