#include "HelpyDesktopLaunch.h"
#include "HelpyDesktopShortcut.h"
#include "Core/RsmkResources.h"
#include <winver.h>
#include <shellapi.h>
#include <cstring>
#include <cassert>
#include <iostream>
int main(int argc,char** argv)try{
    if(argc==4&&std::string_view(argv[1])=="--shortcut-runtime"){
        const auto root=std::filesystem::u8path(argv[2]);const bool changed=PS::HelpyDesktopShortcut::Ensure(PS::HelpyDesktopLaunch::Application(root),argv[3],PS::RuneSchemaData::PlatformDirectory(argv[3]));std::cout<<PS::HelpyDesktop::Json{{"Changed",changed}}.dump()<<'\n';return 0;
    }
    if(argc==3&&std::string_view(argv[1])=="--application"){
        const auto file=PS::HelpyDesktopLaunch::Application(std::filesystem::u8path(argv[2])).u8string();
        std::cout<<PS::HelpyDesktop::Json{{"Executable",std::string(file.begin(),file.end())}}.dump()<<'\n';return 0;
    }
    assert(argc==3);namespace fs=std::filesystem;using namespace PS;using namespace HelpyDesktopLaunch;
    const auto executable=fs::u8path(argv[2]);DWORD ignored=0;
    std::vector<char> version(GetFileVersionInfoSizeW(executable.c_str(),&ignored));assert(!version.empty()&&GetFileVersionInfoW(executable.c_str(),0,static_cast<DWORD>(version.size()),version.data()));
    UINT length=0;VS_FIXEDFILEINFO* fixed=nullptr;assert(VerQueryValueW(version.data(),L"\\",reinterpret_cast<void**>(&fixed),&length)&&length>=sizeof(*fixed)&&fixed->dwFileType==VFT_APP);
    wchar_t* product=nullptr;assert(VerQueryValueW(version.data(),L"\\StringFileInfo\\040904b0\\ProductName",reinterpret_cast<void**>(&product),&length)&&std::wstring_view(product)==L"RuneSchema Helpy");
    const auto resources=LoadLibraryExW(executable.c_str(),nullptr,LOAD_LIBRARY_AS_DATAFILE);assert(resources);
    const auto group=FindResourceW(resources,MAKEINTRESOURCEW(IDI_RSMK),RT_GROUP_ICON);assert(group);
    const auto bytes=SizeofResource(resources,group);const auto* icons=static_cast<const unsigned char*>(LockResource(LoadResource(resources,group)));assert(icons&&bytes>=6);
    uint16_t count=0;std::memcpy(&count,icons+4,2);assert(count>=10&&bytes>=6+14u*count);
    bool large=false;for(unsigned i=0;i<count;++i)large|=icons[6+14*i]==0&&icons[7+14*i]==0;assert(large);FreeLibrary(resources);
    const auto fixture=fs::temp_directory_path()/("HelpyLaunch-"+std::to_string(GetCurrentProcessId()));assert(fs::create_directory(fixture));
    struct Cleanup{fs::path Root;~Cleanup(){std::error_code error;fs::remove_all(Root,error);}} cleanup{fixture};
    const auto root=fixture/"Game O'Brien/RSDragonwilds/Binaries/WinGDK/ue4ss/Mods/RuneSchema",local=fixture/"User";
    const auto source=root/"plugins/RuneSchema.Helpy/dll/Helpy.exe";fs::create_directories(source.parent_path());fs::copy_file(argv[1],source);
    fs::copy_file(executable.parent_path()/"SDL3.dll",source.parent_path()/"SDL3.dll");
    const auto app=Application(root);assert(app==source);
    const auto stamp=fs::last_write_time(app);assert(Application(root)==app&&fs::last_write_time(app)==stamp&&!fs::exists(local)&&!fs::exists(app.parent_path()/"runtime.json"));
    fs::remove(source.parent_path()/"SDL3.dll");bool missing=false;try{Application(root);}catch(...){missing=true;}assert(missing);fs::copy_file(executable.parent_path()/"SDL3.dll",source.parent_path()/"SDL3.dll");
    assert(Arguments(root,"gamepass",true).find(L"--start-hidden")!=std::wstring::npos);
    assert(Arguments(root,"gamepass",false).find(L"--server-saved-directory")==std::wstring::npos);
    const auto server=fixture/"Server Profile/RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema";
    const auto previousSaved=ServerPaths::Environment(L"RUNESCHEMA_SERVER_SAVED_DIR");
    struct SavedEnvironment{std::wstring Value;~SavedEnvironment(){SetEnvironmentVariableW(L"RUNESCHEMA_SERVER_SAVED_DIR",Value.empty()?nullptr:Value.c_str());}} savedEnvironment{previousSaved};
    for(const auto& saved:{(fixture/L"Native Saved").wstring(),fixture.root_path().wstring()}){
        assert(SetEnvironmentVariableW(L"RUNESCHEMA_SERVER_SAVED_DIR",saved.c_str()));
        int count=0;const auto command=L"Helpy.exe "+Arguments(server,"server",false);
        auto args=CommandLineToArgvW(command.c_str(),&count);assert(args&&count==7);
        assert(std::wstring_view(args[5])==L"--server-saved-directory");
        assert(fs::path(args[6])==fs::path(saved).lexically_normal());LocalFree(args);
    }
    assert(SetEnvironmentVariableW(L"RUNESCHEMA_SERVER_SAVED_DIR",previousSaved.empty()?nullptr:previousSaved.c_str()));
    const auto name=InstanceName(root);const auto instance=CreateMutexW(nullptr,FALSE,name.c_str()),activate=CreateEventW(nullptr,FALSE,FALSE,(name+L".activate").c_str());assert(instance&&activate);
    assert(ActivateExisting(root,false)&&WaitForSingleObject(activate,0)==WAIT_TIMEOUT);assert(ActivateExisting(root,true)&&WaitForSingleObject(activate,0)==WAIT_OBJECT_0);CloseHandle(instance);CloseHandle(activate);
    wchar_t previous[32768]{};const auto previousSize=GetEnvironmentVariableW(L"SteamGameId",previous,32768);SetEnvironmentVariableW(L"SteamGameId",L"RuneSchema-launch-test");assert(InGameContext());
    const auto report=fixture/"child.json";
    try{FromDesktop(app,L"\""+report.wstring()+L"\"");}catch(...){SetEnvironmentVariableW(L"SteamGameId",previousSize?previous:nullptr);throw;}
    SetEnvironmentVariableW(L"SteamGameId",previousSize?previous:nullptr);
    for(int i=0;i<200&&!fs::exists(report);++i)Sleep(25);assert(fs::is_regular_file(report));
    const auto result=HelpyDesktop::Json::parse(ConfigFiles::Read(report));assert(result.at("PackageResult")==APPMODEL_ERROR_NO_PACKAGE&&!result.at("InheritedSteamContext").get<bool>());
    // Verify the alternate-shell DirectLaunch fallback also strips Steam session state and escapes package context.
    const auto directReport=fixture/"child-direct.json";
    SetEnvironmentVariableW(L"SteamGameId",L"RuneSchema-direct-launch-test");
    try{DirectLaunch(app,L"\""+directReport.wstring()+L"\"");}catch(...){SetEnvironmentVariableW(L"SteamGameId",previousSize?previous:nullptr);throw;}
    SetEnvironmentVariableW(L"SteamGameId",previousSize?previous:nullptr);
    for(int i=0;i<200&&!fs::exists(directReport);++i)Sleep(25);assert(fs::is_regular_file(directReport));
    const auto directResult=HelpyDesktop::Json::parse(ConfigFiles::Read(directReport));assert(directResult.at("PackageResult")==APPMODEL_ERROR_NO_PACKAGE&&!directResult.at("InheritedSteamContext").get<bool>());
    fs::create_directories(root/"Helpy");fs::copy_file(executable,root/"Helpy/Helpy.exe");fs::copy_file(source.parent_path()/"SDL3.dll",root/"Helpy/SDL3.dll");
    assert(Application(root)==root/"Helpy/Helpy.exe"&&InstanceName(root)==name);
    assert(RuntimePaths::ModFromBinary(Application(root))==root);
    assert(HelpyDesktop::Enabled(root));
    const auto settings=HelpySettingsFile::Location(root/"Helpy");
    const auto comment="//"+std::string(80*1024,' ')+"\n";
    ConfigFiles::Write(settings,comment+R"({"enabled":false})");
    assert(!HelpyDesktop::Enabled(root));
    ConfigFiles::Write(settings,comment+R"({"enabled":true})");
    assert(HelpyDesktop::Enabled(root));
    const auto installed=root/"Helpy/Helpy.exe";
    fs::resize_file(installed,16*1024*1024);
    assert(Application(root)==installed);
    fs::resize_file(installed,0);
    bool empty=false;try{Application(root);}catch(const std::exception& error){empty=std::string_view(error.what()).find("is empty")!=std::string_view::npos;}
    assert(empty);
    assert(WineRuntime::StripProxyDllOverrides(L"dwmapi=n,b").empty());
    assert(WineRuntime::StripProxyDllOverrides(L"dwmapi.dll,dinput8=n,b;vcruntime140=n,b;version=n").compare(L"vcruntime140=n,b")==0);
    assert(WineRuntime::StripProxyDllOverrides(L"d3d11,dwmapi,xinput1_3=n,b").compare(L"d3d11=n,b")==0);
    std::cout<<"Desktop launch is outside the game package and does not inherit Steam session state.\n";
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
