#pragma once
#include "Core/ProcessExitFuture.h"
#include "Core/AlphabeticalItemCatalog.h"
#include "Core/ItemCatalogFilter.h"
#include "Core/CacheBundleIO.h"
#include <filesystem>
#include <fstream>
#include <future>
#include <chrono>
#include <cstring>
#include <optional>
#include <windows.h>
// Presentation-only sorted disk pages. Every gameplay action still resolves a
// live asset. No Unreal, UI or mutable source state is accessed by the worker.
namespace PS::PagedItemCatalog {
using Json=nlohmann::json;namespace fs=std::filesystem;
inline constexpr uint64_t MaxBytes=64*1024*1024;
inline fs::path File(fs::path manifest){manifest+=L".pages";return manifest;}
inline bool Current(const fs::path& file){std::error_code error;if(!fs::is_regular_file(file,error))return false;auto manifest=file;manifest.replace_extension();if(!fs::exists(manifest,error))return !error;const auto original=fs::last_write_time(manifest,error);if(error)return false;const auto index=fs::last_write_time(file,error);return !error&&index>=original;}
inline std::string CompactScope(const std::string& scope){
    auto value=Json::parse(scope,nullptr,false);if(value.is_discarded())return scope;
    if(value.is_array()&&value.size()==4&&value[0]=="item-browse-v2"&&value[2].is_array())value[2]=CacheBundleIO::Hash(value[2].dump());
    return value.dump();
}
inline uint64_t Hash(std::string_view text){uint64_t hash=14695981039346656037ull;for(unsigned char c:text){hash^=c;hash*=1099511628211ull;}return hash;}
template<class T> inline T ReadNumber(std::istream& input){T value{};input.read(reinterpret_cast<char*>(&value),sizeof(value));if(!input)throw std::runtime_error("Truncated item page index");return value;}
template<class T> inline void WriteNumber(std::ostream& out,T value){out.write(reinterpret_cast<const char*>(&value),sizeof(value));}
inline size_t Offset(const std::string& cursor,uint64_t ticket){
    if(cursor.empty())return 0;const auto split=cursor.find(':',2);
    if(!cursor.starts_with("P:")||split==cursor.npos)throw AlphabeticalItemCatalog::Expired("Item page index changed");
    uint64_t identity=0;size_t offset=0;const auto parse=[](auto& value,std::string_view text){auto [end,error]=std::from_chars(text.data(),text.data()+text.size(),value);return !text.empty()&&error==std::errc{}&&end==text.data()+text.size();};
    if(!parse(identity,std::string_view(cursor).substr(2,split-2))||identity!=ticket||!parse(offset,std::string_view(cursor).substr(split+1)))
        throw AlphabeticalItemCatalog::Expired("Item page index changed");return offset;
}
inline void Save(const fs::path& manifest,const std::string& scope,const std::vector<std::shared_ptr<const Json>>& rows){
    const auto file=File(manifest);auto temp=file;temp+=L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
    try{
        const auto compact=CompactScope(scope);
        if(rows.size()>AlphabeticalItemCatalog::Cache::MaxRows||compact.size()>16384)throw std::runtime_error("Item page index exceeds bounds");
        std::vector<std::string> records;records.reserve(rows.size());uint64_t bytes=0;
        for(const auto& row:rows){auto data=row->dump();if(data.size()>32768||bytes+data.size()>MaxBytes)throw std::runtime_error("Item page data exceeds bounds");bytes+=data.size();records.push_back(std::move(data));}
        const auto header=Json{{"Version",2},{"Scope",compact},{"Count",records.size()},{"Bytes",bytes}}.dump();
        if(header.size()>32768)throw std::runtime_error("Item page header exceeds bounds");
        fs::create_directories(file.parent_path());std::ofstream out(temp,std::ios::binary|std::ios::trunc);
        out.write("RSCAT002",8);WriteNumber(out,uint32_t(header.size()));out.write(header.data(),header.size());
        uint64_t offset=0;for(const auto& data:records){WriteNumber(out,offset);WriteNumber(out,uint32_t(data.size()));offset+=data.size();}
        for(const auto& data:records)out.write(data.data(),data.size());out.close();if(!out)throw std::runtime_error("Item pages write failed");
        if(!MoveFileExW(temp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Item pages commit failed");
    }catch(...){std::error_code ec;fs::remove(temp,ec);throw;}
}
inline void ValidateRow(const Json& row){
    if(!row.is_object())throw std::runtime_error("Invalid item manifest row");
    const auto pathIt=row.find("Path"),nameIt=row.find("Name");
    if(pathIt==row.end()||!pathIt->is_string()||nameIt==row.end()||!nameIt->is_string())throw std::runtime_error("Invalid item manifest row");
    const auto& path=pathIt->get_ref<const std::string&>();const auto& name=nameIt->get_ref<const std::string&>();
    if(path.empty()||path.front()!='/'||path.size()>1024||path.find("..")!=path.npos||name.size()>4096)
        throw std::runtime_error("Invalid item manifest path");
}
inline Json ReadSlices(const fs::path& file,const std::string& scope,const std::string& query,const std::string& cursor,size_t limit,bool preview=false,const std::string& locale={},const std::set<std::string>& nativeProviders={},int maxSlices=1){
    if(!limit||limit>128)throw std::runtime_error("Item page limit must be 1..128");
    if(!Current(file))throw std::runtime_error("Item page index is older than its native catalogue");
    const auto stamp=fs::last_write_time(file);const auto size=fs::file_size(file);
    if(size<12||size>MaxBytes+1024*1024)throw std::runtime_error("Invalid item page file size");
    std::ifstream input(file,std::ios::binary);char magic[8]{};input.read(magic,8);
    if(std::string_view(magic,8)!="RSCAT002")throw std::runtime_error("Invalid item page format");
    const auto headerBytes=ReadNumber<uint32_t>(input);if(headerBytes>32768||headerBytes>size-12)throw std::runtime_error("Invalid item page header size");
    std::string text(headerBytes,'\0');input.read(text.data(),text.size());if(!input)throw std::runtime_error("Incomplete item page header");
    const auto header=Json::parse(text);if(header.at("Version")!=2)throw std::runtime_error("Item page format changed");
    const auto savedScope=header.at("Scope").get<std::string>();
    if(preview){const auto identity=Json::parse(savedScope);
        if(!identity.is_array()||identity.size()!=4||identity[0]!="item-browse-v2"||identity[3]!=locale)throw std::runtime_error("Cached preview locale or policy changed");
    }else if(CompactScope(savedScope)!=CompactScope(scope))throw std::runtime_error("Item page source scope changed");
    const auto count=header.at("Count").get<uint64_t>(),bytes=header.at("Bytes").get<uint64_t>();
    if(count>AlphabeticalItemCatalog::Cache::MaxRows||bytes>MaxBytes||12+headerBytes+count*12+bytes!=size)throw std::runtime_error("Invalid item page bounds");
    const auto ticket=Hash(savedScope+"|"+std::to_string(stamp.time_since_epoch().count())+"|"+std::to_string(size));
    bool reset=false;size_t at=0;try{at=Offset(cursor,ticket);}catch(const AlphabeticalItemCatalog::Expired&){reset=true;}
    if(at>count)throw std::runtime_error("Item page offset exceeds count");
    std::vector<std::pair<uint64_t,uint32_t>> index;index.reserve(static_cast<size_t>(count));uint64_t expected=0;
    if(count){
        std::vector<char> rawIndex(static_cast<size_t>(count)*12);
        input.read(rawIndex.data(),static_cast<std::streamsize>(rawIndex.size()));
        if(!input)throw std::runtime_error("Truncated item page index");
        for(uint64_t i=0;i<count;++i){
            uint64_t offset=0;uint32_t length=0;
            std::memcpy(&offset,rawIndex.data()+i*12,sizeof(offset));
            std::memcpy(&length,rawIndex.data()+i*12+sizeof(offset),sizeof(length));
            if(offset!=expected||!length||length>32768||length>bytes-offset)throw std::runtime_error("Invalid item page record bounds");
            index.emplace_back(offset,length);expected+=length;
        }
    }
    if(expected!=bytes)throw std::runtime_error("Incomplete item page index");
    const uint64_t start=12+headerBytes+count*12;const ItemCatalogFilter::Query match(query);Json rows=Json::array();size_t scanned=0;uint64_t readBytes=start;
    std::string recordBuf;
    const auto readRow=[&](size_t position){
        const auto [offset,length]=index[position];
        input.seekg(static_cast<std::streamoff>(start+offset));
        recordBuf.resize(length);input.read(recordBuf.data(),length);
        if(!input)throw std::runtime_error("Incomplete item page record");
        readBytes+=length;return Json::parse(recordBuf);
    };
    auto prefix=match.Family.empty()?(match.Words.empty()?std::string{}:match.Words.front()):match.Family.substr(0,match.Family.find('_'));
    size_t origin=0;
    if(prefix.size()>=3&&count){
        size_t first=0,last=static_cast<size_t>(count);while(first<last){const auto middle=first+(last-first)/2;
            if(HelpyCacheSources::Lower(readRow(middle).value("Name",std::string{}))<prefix)first=middle+1;else last=middle;}
        if(first<count)origin=first;
    }
    // Visit likely names first, then wrap through every remaining row so aliases are retained.
    const size_t scanLimit=static_cast<size_t>((std::max)(1,maxSlices))*2048;
    for(;at<count&&rows.size()<limit&&scanned<scanLimit;++at,++scanned){
        if(maxSlices>1&&scanned>0&&(scanned%2048)==0&&(!rows.empty()||query.empty()))break;
        auto row=readRow((origin+at)%count);
        ItemName::Repair(row);ValidateRow(row);
        if(!row.value("RuntimeClone",false)&&(row.contains("SourceKind")||!nativeProviders.empty())){
            const auto info=ItemSource::Reattribute(row,{},nativeProviders);
            if(info.Group==ItemSource::Kind::Vanilla||info.Group==ItemSource::Kind::Expansion)row.update(ItemSource::Fields(info));
        }
        ItemCategory::Repair(row);if(match(row))rows.push_back(std::move(row));
    }
    if(fs::file_size(file)!=size||fs::last_write_time(file)!=stamp)throw std::runtime_error("Item pages changed while reading");
    const bool filtering=at<count&&scanned>=2048&&rows.size()<limit;
    Json result={{"Rows",std::move(rows)},{"HasMore",at<count},{"NextCursor","P:"+std::to_string(ticket)+":"+std::to_string(at)},
        {"AlphabeticalReady",true},{"IndexedItems",count},{"Scanned",at},{"CacheHit",true},{"PopulationStage",filtering?"filtering-cache":"cached-items"},
        {"PopulationDone",at},{"PopulationTotal",count},{"ReadRecords",scanned},{"ReadBytes",readBytes},{"Coverage","Source-verified paged item cache; live assets checked on use"}};
    if(reset){result["Reset"]=true;result["CursorRecovered"]=true;}return result;
}
inline Json Read(const fs::path& file,const std::string& scope,const std::string& query,const std::string& cursor,size_t limit,bool preview=false,const std::string& locale={},const std::set<std::string>& nativeProviders={}){
    return ReadSlices(file,scope,query,cursor,limit,preview,locale,nativeProviders,1);
}
class Store {
    struct Result {std::string Key,Scope;Json Window;std::string Error;};PS::ProcessExitFuture<Result> m_read;std::string m_scope,m_key,m_failed;Json m_window;
    fs::file_time_type m_failedStamp{};
public:
    std::string Failure;
    std::optional<Json> Lookup(const fs::path& manifest,const std::string& scope,const std::string& query,const std::string& cursor,size_t limit,bool preview=false,const std::string& locale={},const std::set<std::string>& nativeProviders={}){
        if(m_scope!=scope){m_scope=scope;m_key.clear();m_failed.clear();m_window=Json{};Failure.clear();}
        if(m_read.valid()&&m_read.wait_for(std::chrono::seconds(0))==std::future_status::ready){auto result=m_read.get();
            if(result.Scope==scope){m_key=result.Key;m_window=std::move(result.Window);Failure=std::move(result.Error);if(m_window.is_null()){m_failed=scope;std::error_code error;m_failedStamp=fs::last_write_time(File(manifest),error);}}}
        if(m_failed==scope){std::error_code error;const auto stamp=fs::last_write_time(File(manifest),error);if(error||stamp==m_failedStamp)return {};m_failed.clear();m_key.clear();}
        const auto key=Json::array({scope,query,cursor,limit,preview,locale,nativeProviders}).dump();if(m_key==key&&!m_window.is_null())return m_window;
        if(!m_read.valid())m_read=std::async(std::launch::async,[manifest,scope,query,cursor,limit,key,preview,locale,nativeProviders]{
            try{
                // A filtered query need not bounce across the host/UI boundary or reopen the
                // index file for every empty 2048-record disk slice.
                auto page=ReadSlices(File(manifest),scope,query,cursor,limit,preview,locale,nativeProviders,query.empty()?1:8);
                if(preview){page["CachePreview"]=true;page["CheckingChanges"]=true;page["PopulationStage"]="cached-items-verifying";page["Coverage"]="Saved presentation cache; mounted content verification is still pending. Gameplay actions always resolve live assets.";
                    if(page["Rows"].empty()&&!page.value("HasMore",false)){page["HasMore"]=true;page["AlphabeticalReady"]=false;}
                }
                return Result{key,scope,std::move(page)};
            }catch(const std::exception& error){return Result{key,scope,Json{},error.what()};}catch(...){return Result{key,scope,Json{},"Saved item pages could not be read"};}});
        return Json{{"Rows",Json::array()},{"HasMore",true},{"NextCursor",cursor},{"AlphabeticalReady",false},{"PopulationStage",query.empty()?"reading-catalogue":"filtering-cache"},{"Coverage",query.empty()?"Reading source-verified item cache":"Searching the verified local item catalogue on a file worker"}};
    }
    std::optional<Json> Preview(const fs::path& manifest,const std::string& locale,const std::string& query,const std::string& cursor,size_t limit,const std::set<std::string>& nativeProviders={}){return Lookup(manifest,"preview:"+locale,query,cursor,limit,true,locale,nativeProviders);}
    void Shutdown()noexcept{if(m_read.valid())try{(void)m_read.get();}catch(...){}m_scope.clear();m_key.clear();m_failed.clear();m_window=Json{};}
};
}
