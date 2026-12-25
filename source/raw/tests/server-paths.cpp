#define NOMINMAX
#include "Core/RuneSchemaDataRoot.h"
#include "RSSavesRoot.h"
#include "GamePassXavCodec.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#include <chrono>
using Json=nlohmann::json;namespace fs=std::filesystem;namespace S=PS::ServerPaths;namespace R=PS::RuneSchemaData;
void Check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
template<class F>void Refuses(F f){bool failed=false;try{f();}catch(...){failed=true;}Check(failed,"Unsafe server path was accepted");}
std::string Utf8(const fs::path& p){const auto s=p.generic_u8string();return {s.begin(),s.end()};}
void Write(const fs::path& p,const std::string& s){fs::create_directories(p.parent_path());std::ofstream(p,std::ios::binary)<<s;}
Json Read(const fs::path& p){std::ifstream input(p);return Json::parse(input);}
void Run(const fs::path& image,const fs::path& report,bool bind=false,const fs::path& mod={}){
    std::wstring command=L"\""+image.wstring()+L"\" --probe \""+report.wstring()+L"\""+(bind?L" \""+mod.wstring()+L"\"":L"");
    STARTUPINFOW start{sizeof(start)};PROCESS_INFORMATION process{};
    Check(CreateProcessW(image.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&start,&process)!=FALSE,"Cannot start isolated server path fixture");
    const auto wait=WaitForSingleObject(process.hProcess,30000);DWORD exit=999;GetExitCodeProcess(process.hProcess,&exit);CloseHandle(process.hThread);CloseHandle(process.hProcess);
    Check(wait==WAIT_OBJECT_0&&exit==0,"Isolated server path fixture failed");
}
int wmain(int argc,wchar_t** argv)try{
    if(argc>=3&&std::wstring_view(argv[1])==L"--probe"){
        if(argc==4)S::BindHelpy(argv[3],true);
        const auto data=R::Directory(),saved=R::GameSavedDirectory(),rssaves=PS::RSSavesRoot::Root(true);
        Check(!rssaves.empty(),"Server RSSaves root is unavailable");
        const auto client=saved.parent_path()/L"fake-client";
        fs::create_directories(client/L"Packages/JagexLimited.Dominion_srxstwq7wczqa/SystemAppData/wgs");
        Check(SetEnvironmentVariableW(L"LOCALAPPDATA",client.c_str())!=FALSE,"Cannot seed a client WGS sentinel");
        Check(PS::GamePassXavCodec::DefaultXboxWgsRoot().empty(),"A dedicated profile discovered client WGS saves");
        SetEnvironmentVariableW(L"LOCALAPPDATA",nullptr);
        Write(argv[2],Json{{"Data",Utf8(data)},{"Saved",Utf8(saved)},{"Runtime",Utf8(R::PlatformDirectory("server"))},{"RSSaves",Utf8(rssaves)},{"Characters",Utf8(PS::RSSavesRoot::LocalSaveCharactersDir())}}.dump());return 0;
    }
    const auto fixture=fs::absolute(fs::path(L"server-path-fixtures")/std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto projectA=fixture/L"Profile A/RSDragonwilds",projectB=fixture/L"Profile B/RSDragonwilds";
    const auto imageA=projectA/L"Binaries/Win64/RSDragonwildsServer-Win64-Shipping.exe",imageB=projectB/L"Binaries/Win64/RSDragonwildsServer-Win64-Shipping.exe";
    const auto modA=S::RuntimeFor(imageA),modB=S::RuntimeFor(imageB),client=fixture/L"client/RSDragonwilds-Win64-Shipping.exe";
    Check(S::Data(modA)!=S::Data(modB),"Server profiles share a data root");
    Check(S::ResolveSaved(modA)==projectA/L"Saved","Wrong automatic native Saved directory");
    Check(S::ResolveSaved(modB,L"Custom Saved")==projectB/L"Custom Saved","Relative Saved override escaped the selected profile");
    Check(S::ResolveSaved(modA,fixture/L"external")==fixture/L"external","Explicit absolute Saved override failed");
    Check(S::RuntimeFor(client,modB).empty(),"A client inherited server storage");
    Check(S::RuntimeFor(fixture/L"helpy.exe",modA)==modA,"Assigned server desktop lost its profile");
    Refuses([&]{S::Project(fixture/L"other-layout/RuneSchema");});
    for(const auto* unsafe:{L"../Other/Saved",L"D:relative",L"\\relative"})Refuses([&]{S::ResolveSaved(modA,unsafe);});
    Write(modA/L"settings/settings.ini","[serverPaths]\r\nsavedDirectory =\r\n");
    Check(S::ConfiguredSaved(modA).empty(),"Legacy blank Saved setting must use profile default");
    Check(!S::HasExplicitSavedOverride(modA),"Blank Saved setting must not count as explicit override");
    Write(modA/L"settings/settings.ini","[serverPaths]\r\nsavedDirectory = \"\"\r\n");
    Check(S::ConfiguredSaved(modA).empty(),"Quoted empty Saved setting must use profile default");
    Write(modB/L"settings/settings.ini","\xef\xbb\xbf[serverPaths]\r\nsavedDirectory = \"Custom Saved\"\r\n");
    Check(S::ConfiguredSaved(modB)==L"Custom Saved","BOM/quoted Saved setting failed");
    Check(S::HasExplicitSavedOverride(modB),"Configured INI Saved setting must count as explicit override");
    Check(S::CommandLineSavedDir(L"Server.exe -log -SavedDir=\"D:\\Servers\\Host A\\Saved\" -port=7777")==fs::path(L"D:\\Servers\\Host A\\Saved"),"Quoted -SavedDir= parsing failed");
    Check(S::CommandLineSavedDir(L"Server.exe \"-UserDir=D:\\Servers\\Host B\" -log")==fs::path(L"D:\\Servers\\Host B\\Saved"),"Outer-quoted -UserDir= parsing failed");
    Check(S::CommandLineSavedDir(L"Server.exe -UserDir=D:\\Servers\\HostC\\Saved")==fs::path(L"D:\\Servers\\HostC\\Saved"),"-UserDir= ending in Saved duplicated Saved");
    Check(S::CommandLineSavedDir(L"Server.exe -SavedDir=relative\\Saved").empty(),"Relative -SavedDir= must be ignored");
    Check(S::CommandLineSavedDir(L"Server.exe -UserDir=D:\\Servers\\..\\Other").empty(),"Traversal -UserDir= must be ignored");
    Write(modB/L"settings/settings.ini","[serverPaths]\nsavedDirectory = \xe4\xb8\x96\xe7\x95\x8c/Saved\n");
    Check(S::ConfiguredSaved(modB)==L"\u4e16\u754c/Saved","UTF-8 server Saved path failed");
    Write(modB/L"settings/settings.ini","[serverPaths]\nsavedDirectory = \xff\n");Refuses([&]{S::ConfiguredSaved(modB);});
    S::BindHelpy(modA,false);S::BindHelpy(modA,false);Check(S::Environment(L"RUNESCHEMA_SERVER_RUNTIME_ROOT").empty(),"Client binding retained a server profile");
    Write(modB/L"settings/settings.ini","[serverPaths]\nsavedDirectory = one\nsavedDirectory = two\n");Refuses([&]{S::ConfiguredSaved(modB);});
    Write(modB/L"settings/settings.ini","[serverPaths]\nsavedDirectory = Custom Saved\n");
    const auto self=S::Executable();for(const auto& image:{imageA,imageB}){fs::create_directories(image.parent_path());fs::copy_file(self,image);}
    const auto desktop=fixture/L"desktop/Helpy.exe";fs::create_directories(desktop.parent_path());fs::copy_file(self,desktop);
    const auto sentinel=fixture/L"client-data/RSDragonwilds/RuneSchema/RSSaves/keep.txt";Write(sentinel,"preserve client data");
    const auto clientLocal=fixture/L"client-data",clientWgs=clientLocal/L"Packages/JagexLimited.Dominion_srxstwq7wczqa/SystemAppData/wgs";
    fs::create_directories(clientWgs);SetEnvironmentVariableW(L"LOCALAPPDATA",clientLocal.c_str());
    Check(PS::GamePassXavCodec::DefaultXboxWgsRoot()==clientWgs,"Client WGS discovery regressed");
    SetEnvironmentVariableW(L"LOCALAPPDATA",nullptr);SetEnvironmentVariableW(L"RUNESCHEMA_SERVER_SAVED_DIR",nullptr);
    SetEnvironmentVariableW(L"RUNESCHEMA_SERVER_RUNTIME_ROOT",modB.c_str()); // Native server A must ignore an inherited B desktop binding.
    Run(imageA,fixture/L"a.json");Run(imageB,fixture/L"b.json");Run(desktop,fixture/L"desktop.json",true,modB);
    const auto a=Read(fixture/L"a.json"),b=Read(fixture/L"b.json"),d=Read(fixture/L"desktop.json");
    Check(a["Data"]==Utf8(modA/L"server")&&a["Runtime"]==a["Data"],"Server runtime did not stay in RuneSchema/server");
    Check(a["RSSaves"]==Utf8(modA/L"server/RSSaves")&&a["Saved"]==Utf8(projectA/L"Saved"),"Server save roots are wrong");
    Check(b["Saved"]==Utf8(projectB/L"Custom Saved")&&b==d,"Core and assigned server desktop disagree on the profile");
    Check(a["Data"]!=b["Data"]&&a["RSSaves"]!=b["RSSaves"],"Profiles cross-contaminated RSSaves");
    std::ifstream keep(sentinel);std::string text;std::getline(keep,text);Check(text=="preserve client data","Existing client data changed");keep.close();
    Check(!fs::exists(fixture/L"client-data/J4SSaves"),"A server created a client legacy junction");
    const auto external=fixture/L"redirected Native Saved";SetEnvironmentVariableW(L"RUNESCHEMA_SERVER_SAVED_DIR",external.c_str());Run(imageA,fixture/L"override.json");
    Check(Read(fixture/L"override.json")["Saved"]==Utf8(external),"Launcher Saved override was ignored");
    Check(fixture.filename().wstring().find_first_not_of(L"0123456789")==std::wstring::npos,"Unsafe fixture cleanup boundary");fs::remove_all(fixture);
    std::cout<<"PASS: two server profiles, Core/desktop parity, overrides, no AppData, client preservation and unsafe path rejection\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
