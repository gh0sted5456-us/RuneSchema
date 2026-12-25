#pragma once
#include <Windows.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace PS::ServerPaths {
namespace fs=std::filesystem;
inline std::wstring Lower(std::wstring s){std::transform(s.begin(),s.end(),s.begin(),[](wchar_t c){return c>=L'A'&&c<=L'Z'?c+32:c;});return s;}
inline std::wstring Environment(const wchar_t* key){
    const auto size=GetEnvironmentVariableW(key,nullptr,0);if(!size)return {};
    if(size>32768)throw std::runtime_error("Server path environment value is too long");
    std::vector<wchar_t> text(size);if(GetEnvironmentVariableW(key,text.data(),size)+1!=size)throw std::runtime_error("Server path environment changed while being read");return text.data();
}
inline fs::path Executable(){
    wchar_t image[32768]{};const auto size=GetModuleFileNameW(nullptr,image,32768);
    if(!size||size>=32768)throw std::runtime_error("Cannot identify the server executable");return fs::path(std::wstring(image,size));
}
inline bool Dedicated(const fs::path& image){return Lower(image.filename().wstring()).ends_with(L"server-win64-shipping.exe");}
inline fs::path Project(const fs::path& mod){
    if(!mod.is_absolute())throw std::runtime_error("Dedicated runtime root must be absolute");
    const auto bin=mod.parent_path().parent_path().parent_path();
    if(Lower(mod.parent_path().filename().wstring())!=L"mods"||Lower(mod.parent_path().parent_path().filename().wstring())!=L"ue4ss"
        ||Lower(bin.filename().wstring())!=L"win64"||Lower(bin.parent_path().filename().wstring())!=L"binaries")
        throw std::runtime_error("Dedicated runtime layout is unrecognized; refusing a client save fallback");
    return bin.parent_path().parent_path();
}
inline fs::path RuntimeFor(const fs::path& image,const fs::path& assigned={}){
    if(Dedicated(image)){const auto root=image.parent_path()/L"ue4ss/Mods/RuneSchema";Project(root);return root;}
    if(Lower(image.filename().wstring())==L"helpy.exe"&&!assigned.empty()){Project(assigned);return assigned.lexically_normal();}
    return {}; // A client never inherits another process's dedicated-server binding.
}
inline fs::path Runtime(){const auto image=Executable();return RuntimeFor(image,Lower(image.filename().wstring())==L"helpy.exe"?fs::path(Environment(L"RUNESCHEMA_SERVER_RUNTIME_ROOT")):fs::path{});}
inline fs::path Data(const fs::path& mod){Project(mod);return mod/L"server";}
inline std::wstring Decode(const std::string& text){
    if(text.empty())return {};const auto size=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),int(text.size()),nullptr,0);
    if(!size)throw std::runtime_error("Server Saved path is not valid UTF-8");std::wstring result(size,L'\0');
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),int(text.size()),result.data(),size);return result;
}
inline std::string Trim(std::string s){const auto first=s.find_first_not_of(" \t\r\n");if(first==s.npos)return {};const auto last=s.find_last_not_of(" \t\r\n");return s.substr(first,last-first+1);}
inline std::string LowerAscii(std::string s){for(auto& c:s)if(c>='A'&&c<='Z')c+=32;return s;}
inline std::wstring ConfiguredSaved(const fs::path& mod){
    const auto file=mod/L"settings/settings.ini";std::error_code error;if(!fs::exists(file,error)){if(error)throw std::runtime_error("Cannot inspect server path settings");return {};}
    if(fs::file_size(file)>256*1024)throw std::runtime_error("Server path settings exceed 256 KiB");
    std::ifstream input(file,std::ios::binary);if(!input)throw std::runtime_error("Cannot read server path settings");
    std::string line,section,value;bool found=false;while(std::getline(input,line)){
        if(line.starts_with("\xef\xbb\xbf"))line.erase(0,3);line=Trim(line);if(line.empty()||line[0]==';'||line[0]=='#')continue;
        if(line.front()=='['&&line.back()==']'){section=LowerAscii(Trim(line.substr(1,line.size()-2)));continue;}
        const auto at=line.find('=');if(section!="serverpaths"||at==line.npos||LowerAscii(Trim(line.substr(0,at)))!="saveddirectory")continue;
        if(found)throw std::runtime_error("Duplicate serverPaths.savedDirectory setting");found=true;value=Trim(line.substr(at+1));
        if(value.size()>=2&&value.front()=='"'&&value.back()=='"')value=value.substr(1,value.size()-2);
        if(value.find_first_of(std::string("\0\r\n",3))!=value.npos)throw std::runtime_error("Invalid server Saved path");
    }
    if(input.bad())throw std::runtime_error("Cannot finish reading server path settings");return Decode(value);
}
inline fs::path ResolveSaved(const fs::path& mod,const fs::path& configured={}){
    const auto project=Project(mod);if(configured.empty())return project/L"Saved";
    if(configured.has_root_path()&&!configured.is_absolute())throw std::runtime_error("Server Saved path is drive-relative or root-relative");
    if(!configured.is_absolute())for(const auto& part:configured)if(part==L"..")throw std::runtime_error("Relative server Saved path escapes its profile; use an explicit absolute override");
    return (configured.is_absolute()?configured:project/configured).lexically_normal();
}
inline bool HasExplicitSavedOverride(const fs::path& mod){return !Environment(L"RUNESCHEMA_SERVER_SAVED_DIR").empty()||!ConfiguredSaved(mod).empty();}
inline fs::path CommandLineSavedDir(std::wstring_view cmdLine){
    auto parseArg=[&](std::wstring_view prefix,bool appendSaved)->fs::path{
        const auto lower=Lower(std::wstring(cmdLine));
        std::size_t pos=0;
        while((pos=lower.find(prefix,pos))!=std::wstring::npos){
            const bool atStart=pos==0||cmdLine[pos-1]==L' '||cmdLine[pos-1]==L'\t'||cmdLine[pos-1]==L'"';
            if(!atStart){pos+=prefix.size();continue;}
            const bool outerQuoted=pos>0&&cmdLine[pos-1]==L'"';
            std::size_t valStart=pos+prefix.size();
            if(valStart>=cmdLine.size())return {};
            bool valueQuoted=false;
            if(cmdLine[valStart]==L'"'){valueQuoted=true;++valStart;}
            std::size_t valEnd=valStart;
            if(valueQuoted||outerQuoted){
                while(valEnd<cmdLine.size()&&cmdLine[valEnd]!=L'"')++valEnd;
            }else{
                while(valEnd<cmdLine.size()&&cmdLine[valEnd]!=L' '&&cmdLine[valEnd]!=L'\t')++valEnd;
            }
            if(valEnd<=valStart)return {};
            fs::path candidate(std::wstring(cmdLine.substr(valStart,valEnd-valStart)));
            if(!candidate.is_absolute())return {};
            for(const auto& part:candidate)if(part==L"..")return {};
            candidate=candidate.lexically_normal();
            if(appendSaved&&Lower(candidate.filename().wstring())!=L"saved")candidate/=L"Saved";
            return candidate;
        }
        return {};
    };
    if(auto saved=parseArg(L"-saveddir=",false);!saved.empty())return saved;
    return parseArg(L"-userdir=",true);
}
inline fs::path ProcessCommandLineSavedDir(){
    const auto* raw=GetCommandLineW();
    return raw?CommandLineSavedDir(raw):fs::path{};
}
inline fs::path Saved(const fs::path& mod){const auto override=Environment(L"RUNESCHEMA_SERVER_SAVED_DIR");return ResolveSaved(mod,override.empty()?fs::path(ConfiguredSaved(mod)):fs::path(override));}
inline void BindHelpy(const fs::path& root,bool server){
    if(server)Project(root);
    if(!SetEnvironmentVariableW(L"RUNESCHEMA_SERVER_RUNTIME_ROOT",server?root.c_str():nullptr)&&(server||GetLastError()!=ERROR_ENVVAR_NOT_FOUND))throw std::runtime_error("Cannot bind Helpy to its dedicated-server profile");
}
}
