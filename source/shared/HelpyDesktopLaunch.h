#pragma once
#include "RuntimePaths.h"
#include "HelpyDesktopTransport.h"
#include "WineRuntime.h"
#include "Core/ConfigFiles.h"
#include "Core/RuneSchemaDataRoot.h"
#include <shlobj.h>
#include <exdisp.h>
#include <shldisp.h>
#include <shlguid.h>
#include <wrl/client.h>
#include <memory>
#include <vector>

namespace PS::HelpyDesktopLaunch {
namespace fs=std::filesystem;
inline constexpr LONG NoPackageError = 15700L; // APPMODEL_ERROR_NO_PACKAGE
inline std::wstring InstanceName(const fs::path& root){const auto pipe=HelpyDesktop::PipeName(root);return L"Local\\"+pipe.substr(pipe.find_last_of(L'\\')+1);}
inline bool ActivateExisting(const fs::path& root,bool show){
    const auto name=InstanceName(root);const auto instance=OpenMutexW(SYNCHRONIZE,FALSE,name.c_str());if(!instance)return false;CloseHandle(instance);
    if(show){const auto event=OpenEventW(EVENT_MODIFY_STATE,FALSE,(name+L".activate").c_str());if(event){SetEvent(event);CloseHandle(event);}}return true;
}
inline fs::path Application(const fs::path& root){
    const auto directory=RuntimePaths::HelpyBinary(fs::weakly_canonical(root),"Helpy.exe").parent_path();RuneSchemaData::Safe(directory);
    for(const auto* name:{"SDL3.dll","Helpy.exe"}){
        const auto file=directory/name;RuneSchemaData::Safe(file);
        if(!fs::is_regular_file(file))throw std::runtime_error(std::string("Helpy runtime file unavailable: ")+name);
        if(fs::file_size(file)==0)throw std::runtime_error(std::string("Helpy runtime file is empty: ")+name);
    }
    return directory/"Helpy.exe";
}
inline bool InGameContext(){
    // Under Wine/Proton there is no Windows MSIX package boundary and Helpy intentionally runs inside the game's Proton prefix.
    if(WineRuntime::Active())return false;
    using GetCurrentPackageFullNameFn=LONG(WINAPI*)(UINT32*,PWSTR);
    const HMODULE kernel32=GetModuleHandleW(L"kernel32.dll");
    const auto readPackage=kernel32?reinterpret_cast<GetCurrentPackageFullNameFn>(GetProcAddress(kernel32,"GetCurrentPackageFullName")):nullptr;
    if(readPackage){
        UINT32 length=0;const auto package=readPackage(&length,nullptr);
        if(package==ERROR_INSUFFICIENT_BUFFER)return true;
        if(package!=NoPackageError&&package!=ERROR_CALL_NOT_IMPLEMENTED)throw std::runtime_error("Cannot verify Helpy's Windows package identity");
    }
    return GetEnvironmentVariableW(L"SteamAppId",nullptr,0)||GetEnvironmentVariableW(L"SteamGameId",nullptr,0)||GetEnvironmentVariableW(L"SteamOverlayGameId",nullptr,0);
}
inline std::wstring Arguments(const fs::path& root,const std::string& platform,bool hidden,uint32_t gamePid=0){
    const auto text=root.wstring();if(text.find_first_of(L"\"\r\n")!=text.npos)throw std::runtime_error("Invalid assigned runtime path");
    const auto key=RuneSchemaData::RuntimeKey(platform);if(key=="core/runtime/unknown")throw std::runtime_error("Choose a Helpy runtime");
    const auto saved=platform=="server"?ServerPaths::Saved(root).generic_wstring():std::wstring{};
    if(saved.find_first_of(L"\"\r\n")!=saved.npos)throw std::runtime_error("Invalid server Saved directory");
    return L"--runtime-root \""+text+L"\" --platform "+std::wstring(platform.begin(),platform.end())+(saved.empty()?L"":L" --server-saved-directory \""+saved+L"\"")+(hidden?L" --start-hidden":L"")+(gamePid?L" --game-pid "+std::to_wstring(gamePid):L"");
}
inline std::vector<wchar_t> SanitizedWineEnvironment(){
    std::vector<wchar_t> block;
    wchar_t* raw=GetEnvironmentStringsW();
    if(!raw)return block;
    struct Guard{wchar_t* Ptr;~Guard(){FreeEnvironmentStringsW(Ptr);}} guard{raw};
    auto append=[&](std::wstring_view entry){
        block.insert(block.end(),entry.begin(),entry.end());
        block.push_back(L'\0');
    };
    for(const wchar_t* cursor=raw;*cursor;cursor+=wcslen(cursor)+1){
        const std::wstring_view entry(cursor);
        const size_t eq=entry.find(L'=');
        if(eq==std::wstring_view::npos||eq==0){append(entry);continue;}
        const std::wstring key(entry.substr(0,eq));
        if(_wcsicmp(key.c_str(),L"SteamAppId")==0||_wcsicmp(key.c_str(),L"SteamGameId")==0||_wcsicmp(key.c_str(),L"SteamOverlayGameId")==0)continue;
        if(_wcsicmp(key.c_str(),L"WINEDLLOVERRIDES")==0){
            const auto cleaned=WineRuntime::StripProxyDllOverrides(entry.substr(eq+1));
            if(!cleaned.empty())append(L"WINEDLLOVERRIDES="+cleaned);
            continue;
        }
        append(entry);
    }
    block.push_back(L'\0');
    return block;
}
inline HANDLE OpenUnpackagedShellParent(){
    const DWORD selfPid=GetCurrentProcessId();
    for(HWND hwnd:{FindWindowW(L"Shell_TrayWnd",nullptr),GetShellWindow()}){
        if(!hwnd)continue;
        DWORD pid=0;
        GetWindowThreadProcessId(hwnd,&pid);
        if(!pid||pid==selfPid)continue;
        if(HANDLE h=OpenProcess(PROCESS_CREATE_PROCESS,FALSE,pid))return h;
    }
    return nullptr;
}
inline void DirectLaunch(const fs::path& executable,const std::wstring& arguments){
    std::wstring command=L"\""+executable.wstring()+L"\"";
    if(!arguments.empty()){command.push_back(L' ');command+=arguments;}
    std::vector<wchar_t> cmdBuffer(command.begin(),command.end());
    cmdBuffer.push_back(L'\0');
    const auto directory=executable.parent_path().wstring();
    auto env=SanitizedWineEnvironment();
    const DWORD envFlag=env.empty()?0u:CREATE_UNICODE_ENVIRONMENT;
    LPVOID envPtr=env.empty()?nullptr:env.data();
    PROCESS_INFORMATION process{};
    BOOL created=FALSE;
    // On native Windows (e.g. when an alternate shell/file manager like rustyfiles replaces Explorer's
    // SWC_DESKTOP COM window), parent Helpy to the live unpackaged taskbar/shell process and request
    // desktop-app breakaway so Helpy spawns completely outside any MSIX/Game Pass package.
    if(!WineRuntime::Active()){
        HANDLE parentHandle=OpenUnpackagedShellParent();
        struct HandleGuard{HANDLE H;~HandleGuard(){if(H)CloseHandle(H);}} parentGuard{parentHandle};
        auto tryWithAttributes=[&](bool useParent){
            const DWORD attrCount=useParent?2u:1u;
            SIZE_T attrSize=0;
            InitializeProcThreadAttributeList(nullptr,attrCount,0,&attrSize);
            if(attrSize==0)return false;
            std::vector<std::byte> attrBuf(attrSize);
            auto* attrList=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
            if(!InitializeProcThreadAttributeList(attrList,attrCount,0,&attrSize))return false;
            struct ListGuard{LPPROC_THREAD_ATTRIBUTE_LIST L;~ListGuard(){DeleteProcThreadAttributeList(L);}} listGuard{attrList};
            if(useParent&&!UpdateProcThreadAttribute(attrList,0,PROC_THREAD_ATTRIBUTE_PARENT_PROCESS,&parentHandle,sizeof(parentHandle),nullptr,nullptr))
                return false;
            DWORD policy=PROCESS_CREATION_DESKTOP_APP_BREAKAWAY_OVERRIDE|PROCESS_CREATION_DESKTOP_APP_BREAKAWAY_ENABLE_PROCESS_TREE;
            if(!UpdateProcThreadAttribute(attrList,0,PROC_THREAD_ATTRIBUTE_DESKTOP_APP_POLICY,&policy,sizeof(policy),nullptr,nullptr))
                return false;
            STARTUPINFOEXW startupEx{};
            startupEx.StartupInfo.cb=sizeof(startupEx);
            startupEx.StartupInfo.dwFlags=STARTF_USESHOWWINDOW;
            startupEx.StartupInfo.wShowWindow=SW_SHOWNOACTIVATE;
            startupEx.lpAttributeList=attrList;
            std::vector<wchar_t> cmdTry=cmdBuffer;
            if(CreateProcessW(executable.c_str(),cmdTry.data(),nullptr,nullptr,FALSE,
                EXTENDED_STARTUPINFO_PRESENT|CREATE_NEW_PROCESS_GROUP|CREATE_BREAKAWAY_FROM_JOB|envFlag,
                envPtr,directory.c_str(),&startupEx.StartupInfo,&process))return true;
            cmdTry=cmdBuffer;
            return CreateProcessW(executable.c_str(),cmdTry.data(),nullptr,nullptr,FALSE,
                EXTENDED_STARTUPINFO_PRESENT|CREATE_NEW_PROCESS_GROUP|envFlag,
                envPtr,directory.c_str(),&startupEx.StartupInfo,&process)!=FALSE;
        };
        if(parentHandle)created=tryWithAttributes(true);
        if(!created)created=tryWithAttributes(false);
    }
    if(!created){
        STARTUPINFOW startup{};startup.cb=sizeof(startup);startup.dwFlags=STARTF_USESHOWWINDOW;startup.wShowWindow=SW_SHOWNOACTIVATE;
        std::vector<wchar_t> cmdTry=cmdBuffer;
        created=CreateProcessW(executable.c_str(),cmdTry.data(),nullptr,nullptr,FALSE,
            CREATE_NEW_PROCESS_GROUP|CREATE_BREAKAWAY_FROM_JOB|envFlag,envPtr,directory.c_str(),&startup,&process);
        if(!created){
            cmdTry=cmdBuffer;
            created=CreateProcessW(executable.c_str(),cmdTry.data(),nullptr,nullptr,FALSE,
                CREATE_NEW_PROCESS_GROUP|envFlag,envPtr,directory.c_str(),&startup,&process);
        }
    }
    if(!created)throw std::runtime_error("Could not launch Helpy");
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
}
inline void FromDesktop(const fs::path& executable,const std::wstring& arguments){
    if(WineRuntime::Active()){DirectLaunch(executable,arguments);return;}
    // Prefer Explorer's desktop COM automation when available so Explorer supplies its own
    // package/job/environment; if an alternate shell/file manager (e.g. rustyfiles) is active
    // and SWC_DESKTOP is unavailable, fall back to sanitized DirectLaunch with MSIX breakaway.
    try{
        const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        struct Apartment{HRESULT Result;~Apartment(){if(SUCCEEDED(Result))CoUninitialize();}} apartment{initialized};
        if(FAILED(initialized)&&initialized!=RPC_E_CHANGED_MODE)throw std::runtime_error("Windows desktop automation is unavailable");
        const auto check=[](HRESULT result){if(FAILED(result))throw std::runtime_error("Could not ask the Windows desktop to launch Helpy");};
        using Microsoft::WRL::ComPtr;
        ComPtr<IShellWindows> windows;check(CoCreateInstance(CLSID_ShellWindows,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(&windows)));
        VARIANT location{},empty{};location.vt=VT_I4;location.lVal=CSIDL_DESKTOP;long window=0;ComPtr<IDispatch> desktop;
        check(windows->FindWindowSW(&location,&empty,SWC_DESKTOP,&window,SWFO_NEEDDISPATCH,&desktop));if(!desktop)throw std::runtime_error("Windows Explorer desktop is unavailable");
        ComPtr<IServiceProvider> services;check(desktop.As(&services));ComPtr<IShellBrowser> browser;check(services->QueryService(SID_STopLevelBrowser,IID_PPV_ARGS(&browser)));
        ComPtr<IShellView> view;check(browser->QueryActiveShellView(&view));ComPtr<IDispatch> background;check(view->GetItemObject(SVGIO_BACKGROUND,IID_PPV_ARGS(&background)));
        ComPtr<IShellFolderViewDual> folder;check(background.As(&folder));ComPtr<IDispatch> application;check(folder->get_Application(&application));ComPtr<IShellDispatch2> shell;check(application.As(&shell));
        using Text=std::unique_ptr<OLECHAR,decltype(&SysFreeString)>;
        Text file(SysAllocString(executable.c_str()),SysFreeString),args(SysAllocString(arguments.c_str()),SysFreeString),directory(SysAllocString(executable.parent_path().c_str()),SysFreeString),operation(SysAllocString(L"open"),SysFreeString);
        if(!file||!args||!directory||!operation)throw std::bad_alloc();
        VARIANT a{},d{},o{},show{};a.vt=d.vt=o.vt=VT_BSTR;a.bstrVal=args.get();d.bstrVal=directory.get();o.bstrVal=operation.get();show.vt=VT_I4;show.lVal=SW_SHOWNOACTIVATE;
        check(shell->ShellExecute(file.get(),a,d,o,show));
        return;
    }catch(const std::exception&){
        DirectLaunch(executable,arguments);
    }
}
inline void Start(const fs::path& root,const std::string& platform,bool hidden,uint32_t gamePid=0){
    if(ActivateExisting(root,!hidden))return;
    FromDesktop(Application(root),Arguments(root,platform,hidden,gamePid));
}
}
