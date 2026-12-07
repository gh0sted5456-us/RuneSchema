#pragma once
#include "Core/ProcessExitFuture.h"

#include "Generator/ToolRequest.h"
#include "Core/HelpySourceCache.h"
#include "Core/HelpyIconPack.h"
#include "Core/HelpyEnvironment.h"
#include "Generator/HelpyIconTrace.h"
#include "Generator/HelpyRuntimePreferences.h"
#include "Runtime/HostServices.h"
#include "Runtime/PluginRuntimeServices.h"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <filesystem>
#include <functional>
#include <fstream>
#include <future>
#include <format>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <imgui.h>
#include <imgui_internal.h>

namespace PS::ItemIconCache {
inline std::function<bool(const std::string&)> RemoteSubmit;
inline std::function<bool(nlohmann::json&)> RemoteRead;
inline std::function<void()> RemoteResetAccounting;
inline std::filesystem::path VaultIconsDirectory;
inline void ConfigureRemote(std::function<bool(const std::string&)> submit,std::function<bool(nlohmann::json&)> read){RemoteSubmit=std::move(submit);RemoteRead=std::move(read);}
inline void ClearRemote();
namespace detail {
    constexpr std::size_t MaxActiveRemote=16;
    constexpr auto PendingTimeout=std::chrono::seconds(15);
    constexpr auto TransientRetryAfter=std::chrono::seconds(8);
    constexpr std::size_t MaxDiskBatch=8;      // cached pictures uploaded per UI frame
    constexpr std::size_t MaxDiskReadBatch=32; // files per disk reader job
    constexpr double DiskWantedSeconds=0.5;    // a disk read stays wanted this long after its icon was last drawn
    constexpr std::size_t MaxQueued=32;
    constexpr std::size_t MaxResidentTextures=128;
    constexpr int ProtectRecentFrames=8;
    struct DiskRead {std::string Icon,Source;std::filesystem::path File;uint64_t Epoch=0;int Width=0,Height=0;std::vector<unsigned char> Pixels;bool Valid=false,Presentation=false;};
    struct CacheState {
        std::unordered_map<std::string,ImTextureData*> Textures;
        std::unordered_map<std::string,std::string> TextureSourceKeys;
        std::unordered_map<std::string,std::string> RequestSourceKeys;
        std::vector<ImTextureData*> RetiredTextures;
        std::vector<std::string> PendingPixelFree;
        std::unordered_set<std::string> Failed,Queued,Pending,DiskChecked,ReadyTraced;
        std::unordered_map<std::string,int> WantedFrame,Attempts;
        std::unordered_map<std::string,std::chrono::steady_clock::time_point> RetryAt,PendingSince,IconCooldown;
        std::deque<std::string> High,Normal;
        std::uint64_t Generation=0;
        int CacheMode=-1;
        std::chrono::steady_clock::time_point NextSubmit{};
        std::deque<DiskRead> DiskQueue,DiskReady;
        // DiskActive: handed to the reader thread, result not yet collected.
        std::unordered_set<std::string> DiskQueued,DiskActive;
        uint64_t DiskEpoch=0;
        // (frame, ImGui time) of recent frames, to keep disk reads wanted for DiskWantedSeconds.
        std::deque<std::pair<int,double>> FrameTimes;
    };
    inline CacheState& State(){static auto* state=new CacheState();return *state;}
    // One persistent reader thread for cached .rsicon files. It never touches ImGui or CacheState;
    // the UI thread hands it batches and collects results under Mutex. Started on first use and
    // stopped by ClearRemote/Shutdown/CleanDiskCache (restarted lazily afterwards).
    struct DiskBatch {std::vector<DiskRead> Reads;std::filesystem::path Cache;std::vector<std::filesystem::path> FallbackCaches;std::filesystem::path VaultIcons;bool Persistent=false,Offline=false;};
    struct DiskReader {
        std::mutex Mutex;std::condition_variable Wake;
        std::deque<DiskBatch> Jobs;std::vector<DiskRead> Done;
        std::thread Worker;bool Stop=false,Busy=false;
        std::unordered_set<std::string> Touched; // reader thread only: files whose LRU stamp was refreshed this session
    };
    inline DiskReader& Reader(){static auto* reader=new DiskReader();return *reader;}
    inline bool BackendSupportsTextures(){return ImGui::GetCurrentContext()!=nullptr;}
    inline std::filesystem::path DiskFile(const std::string& iconPath){const bool liveOnly=HelpyRuntimePreferences::IconCacheLimitMB.load()==0;
        const auto folder=HelpySourceCache::IconDirectory(iconPath,liveOnly);return folder.empty()?std::filesystem::path{}:folder/(HelpySourceCache::Key(iconPath)+".rsicon");}
    inline bool DecodeThumbnail(const char* data,std::size_t size,int& width,int& height,std::vector<unsigned char>& pixels) {
        if(!data||size<16||size>16+256*256*4)return false;
        uint32_t w=0,h=0,bytes=0;
        std::memcpy(&w,data+4,sizeof(w));std::memcpy(&h,data+8,sizeof(h));std::memcpy(&bytes,data+12,sizeof(bytes));
        if(std::memcmp(data,"RSI3",4)!=0||w<1||h<1||w>256||h>256||bytes!=w*h*4||size!=16+static_cast<std::size_t>(bytes))return false;
        pixels.resize(bytes);std::memcpy(pixels.data(),data+16,bytes);
        std::size_t alphaNonZero=0,rgbNonZero=0;
        for(std::size_t i=0;i+3<pixels.size();i+=4){
            if(pixels[i+3]!=0)++alphaNonZero;
            if(pixels[i]!=0||pixels[i+1]!=0||pixels[i+2]!=0)++rgbNonZero;
        }
        if(alphaNonZero==0&&rgbNonZero==0)return false;
        if(alphaNonZero==0&&rgbNonZero>0){
            for(std::size_t i=0;i+3<pixels.size();i+=4)pixels[i+3]=std::max({pixels[i],pixels[i+1],pixels[i+2]});
        }
        width=static_cast<int>(w);height=static_cast<int>(h);return true;
    }
    inline bool ReadThumbnail(const std::filesystem::path& file,int& width,int& height,std::vector<unsigned char>& pixels) {
        std::ifstream input(file,std::ios::binary|std::ios::ate);if(!input)return false;const auto size=input.tellg();
        if(size<16||size>16+256*256*4)return false;
        input.seekg(0);std::vector<char> raw(static_cast<std::size_t>(size));
        input.read(raw.data(),size);if(!input)return false;
        return DecodeThumbnail(raw.data(),raw.size(),width,height,pixels);
    }
    inline void ReapRetired(CacheState& state) {
        for(auto it=state.RetiredTextures.begin();it!=state.RetiredTextures.end();) {
            auto* texture=*it;
            if(!texture){it=state.RetiredTextures.erase(it);continue;}
            if(texture->Status==ImTextureStatus_WantDestroy&&texture->BackendUserData==nullptr)texture->SetStatus(ImTextureStatus_Destroyed);
            if(texture->Status!=ImTextureStatus_Destroyed){++it;continue;}
            ImGui::UnregisterUserTexture(texture);IM_DELETE(texture);it=state.RetiredTextures.erase(it);
        }
    }
    inline bool EvictOne(CacheState& state,const std::string& incoming) {
        if(state.Textures.size()<MaxResidentTextures)return true;
        const int frame=ImGui::GetFrameCount();
        auto victim=state.Textures.end();int oldest=frame+1;
        for(auto it=state.Textures.begin();it!=state.Textures.end();++it) {
            if(!it->second||it->second->Status!=ImTextureStatus_OK)continue;
            const auto wanted=state.WantedFrame.find(it->first);const int last=wanted==state.WantedFrame.end()?-1000000:wanted->second;
            if(frame-last<=ProtectRecentFrames)continue;
            if(last<oldest){oldest=last;victim=it;}
        }
        if(victim==state.Textures.end()) {
            if(HelpyIconTrace::Enabled())HelpyIconTrace::Event("gpu-evict-skip",incoming,"reason='all-recent-or-pending' resident="+std::to_string(state.Textures.size()));return false;
        }
        const auto key=victim->first;auto* texture=victim->second;state.Textures.erase(victim);state.TextureSourceKeys.erase(key);state.ReadyTraced.erase(key);state.DiskChecked.erase(key);
        if(texture){texture->SetStatus(ImTextureStatus_WantDestroy);state.RetiredTextures.push_back(texture);}
        if(HelpyIconTrace::Enabled()){
            HelpyIconTrace::Event("gpu-evict",key,"for='"+incoming+"' resident="+std::to_string(state.Textures.size()));
            HelpyIconTrace::Event("gpu-count",incoming,"resident="+std::to_string(state.Textures.size())+" retired="+std::to_string(state.RetiredTextures.size()));
        }
        return true;
    }
    inline bool InstallPixels(DiskRead& result) {
        const auto& iconPath=result.Icon;const auto& file=result.File;
        if(!result.Presentation&&!HelpySourceCache::Ready())return false;auto& state=State();
        if(const auto existing=state.Textures.find(iconPath);existing!=state.Textures.end()){
            const auto savedKey=state.TextureSourceKeys.find(iconPath);
            // Allow a live-captured / fingerprint-matched icon to upgrade a presentation placeholder
            // (for example when a mod overrides a vanilla item's icon).
            const bool canUpgrade=!result.Presentation&&savedKey!=state.TextureSourceKeys.end()&&savedKey->second=="presentation";
            if(!canUpgrade)return true;
            if(existing->second){existing->second->SetStatus(ImTextureStatus_WantDestroy);state.RetiredTextures.push_back(existing->second);}
            state.Textures.erase(existing);
            state.TextureSourceKeys.erase(iconPath);
            state.ReadyTraced.erase(iconPath);
        }
        const auto expected=DiskFile(iconPath);if(!result.Presentation&&(expected.empty()||file.lexically_normal()!=expected.lexically_normal()))return false;
        if(!result.Valid||result.Epoch!=state.DiskEpoch||(!result.Presentation&&result.Source!=HelpySourceCache::Fingerprint(iconPath)))return false;
        ReapRetired(state);
        if(state.Textures.size()>=MaxResidentTextures&&!EvictOne(state,iconPath)){if(HelpyIconTrace::Enabled())HelpyIconTrace::Event("ui-install-fail",iconPath,"reason='resident-busy'");return false;}
        const auto width=result.Width,height=result.Height;const auto& pixels=result.Pixels;
        if(!BackendSupportsTextures()){if(HelpyIconTrace::Enabled())HelpyIconTrace::Event("ui-install-fail",iconPath,"reason='no-imgui-context'");return false;}
        auto* texture=IM_NEW(ImTextureData)();texture->Create(ImTextureFormat_RGBA32,width,height);std::memcpy(texture->GetPixels(),pixels.data(),pixels.size());
        texture->UseColors=true;texture->RefCount=1;texture->SetStatus(ImTextureStatus_WantCreate);ImGui::RegisterUserTexture(texture);state.Textures.emplace(iconPath,texture);
        state.PendingPixelFree.push_back(iconPath);
        state.TextureSourceKeys[iconPath]=result.Presentation?"presentation":HelpySourceCache::Fingerprint(iconPath);
        state.RequestSourceKeys.erase(iconPath);
        if(HelpyIconTrace::Enabled()){
            HelpyIconTrace::Event("ui-install",iconPath,"file='"+file.string()+"' size="+std::to_string(width)+"x"+std::to_string(height));
            HelpyIconTrace::Event("gpu-count",iconPath,"resident="+std::to_string(state.Textures.size())+" retired="+std::to_string(state.RetiredTextures.size()));
        }
        return true;
    }
    inline bool Install(const std::string& iconPath,const std::filesystem::path& file) {
        auto& state=State();const auto expected=DiskFile(iconPath);
        if(!file.empty()&&(expected.empty()||file.lexically_normal()!=expected.lexically_normal()))return false;
        if(state.Textures.contains(iconPath)||state.DiskQueued.contains(iconPath)||state.DiskActive.contains(iconPath)
            ||std::any_of(state.DiskReady.begin(),state.DiskReady.end(),[&](const auto& row){return row.Icon==iconPath;}))return true;
        if(state.DiskQueue.size()>=128)return false;
        state.DiskQueue.push_back({iconPath,HelpySourceCache::Fingerprint(iconPath),file,state.DiskEpoch});state.DiskQueued.insert(iconPath);return true;
    }
    inline bool TryInstallDisk(const std::string& iconPath) {
        auto& state=State();if(state.Textures.contains(iconPath))return true;
        if(!state.DiskChecked.contains(iconPath))Install(iconPath,DiskFile(iconPath));
        return false;
    }
    // Offline fallback index over previously captured item-icons/*/*/*.rsicon.json sidecars.
    // Runs strictly on the background disk reader thread; never blocks UI rendering.
    inline void ClearFallbackSidecarIndex()noexcept;
    inline std::filesystem::path FallbackSidecarIconFile(const std::filesystem::path& primaryIconsDir,
        const std::vector<std::filesystem::path>& fallbackIconsDirs,const std::string& iconPath,bool clearOnly=false){
        static std::mutex mutex;
        static std::vector<std::filesystem::path> scannedDirs;
        static uint64_t scannedStamp=0;
        static std::chrono::steady_clock::time_point nextRefresh{};
        static std::unordered_map<std::string,std::filesystem::path> exactMap,lowerMap;
        std::lock_guard lock(mutex);
        if(clearOnly){
            std::vector<std::filesystem::path>().swap(scannedDirs);
            scannedStamp=0;nextRefresh={};
            std::unordered_map<std::string,std::filesystem::path>().swap(exactMap);
            std::unordered_map<std::string,std::filesystem::path>().swap(lowerMap);
            return {};
        }
        auto toLower=[](std::string s){for(char& c:s)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return s;};

        std::vector<std::filesystem::path> dirs;
        if(!primaryIconsDir.empty())dirs.push_back(primaryIconsDir);
        for(const auto& d:fallbackIconsDirs)if(!d.empty())dirs.push_back(d);

        const auto now=std::chrono::steady_clock::now();
        bool needScan=(dirs!=scannedDirs);
        if(!needScan&&now>=nextRefresh){
            nextRefresh=now+std::chrono::seconds(120);
            uint64_t stamp=1469598103934665603ull;
            for(const auto& rootDir:dirs){
                std::error_code ec;
                if(!std::filesystem::is_directory(rootDir,ec)||ec)continue;
                stamp^=static_cast<uint64_t>(std::filesystem::last_write_time(rootDir,ec).time_since_epoch().count());
                stamp*=1099511628211ull;
                for(std::filesystem::directory_iterator dit(rootDir,ec),dend;!ec&&dit!=dend;dit.increment(ec)){
                    if(!dit->is_directory(ec)||ec){ec.clear();continue;}
                    stamp^=static_cast<uint64_t>(dit->last_write_time(ec).time_since_epoch().count());
                    stamp*=1099511628211ull;
                }
            }
            if(stamp!=scannedStamp){scannedStamp=stamp;needScan=true;}
        }
        if(needScan){
            scannedDirs=dirs;
            nextRefresh=now+std::chrono::seconds(120);
            if(scannedStamp==0){
                uint64_t stamp=1469598103934665603ull;
                for(const auto& rootDir:dirs){
                    std::error_code ec;
                    if(!std::filesystem::is_directory(rootDir,ec)||ec)continue;
                    stamp^=static_cast<uint64_t>(std::filesystem::last_write_time(rootDir,ec).time_since_epoch().count());
                    stamp*=1099511628211ull;
                }
                scannedStamp=stamp;
            }
            exactMap.clear();
            lowerMap.clear();
            std::unordered_map<std::string,std::filesystem::file_time_type> bestTime;
            std::size_t visited=0;
            for(const auto& rootDir:dirs){
                std::error_code ec;
                if(!std::filesystem::is_directory(rootDir,ec)||ec)continue;
                for(std::filesystem::recursive_directory_iterator it(rootDir,ec),end;!ec&&it!=end;it.increment(ec)){
                    if(++visited>65536)break;
                    const auto attrs=GetFileAttributesW(it->path().c_str());
                    if(attrs==INVALID_FILE_ATTRIBUTES||(attrs&FILE_ATTRIBUTE_REPARSE_POINT)){
                        if(it->is_directory(ec))it.disable_recursion_pending();
                        ec.clear();
                        continue;
                    }
                    if(!it->is_regular_file(ec)||ec){ec.clear();continue;}
                    const auto wname=it->path().filename().wstring();
                    if(wname.size()<=12||!wname.ends_with(L".rsicon.json"))continue;
                    const auto sz=it->file_size(ec);
                    if(ec||sz==0||sz>8192){ec.clear();continue;}
                    auto iconFile=it->path();
                    iconFile.replace_extension(); // strips .json -> .rsicon
                    if(!std::filesystem::is_regular_file(iconFile,ec)||ec){ec.clear();continue;}
                    try{
                        std::ifstream in(it->path(),std::ios::binary);
                        if(!in)continue;
                        const auto doc=nlohmann::json::parse(in,nullptr,false);
                        if(!doc.is_object()||!doc.contains("Icon")||!doc["Icon"].is_string())continue;
                        const auto mapped=doc["Icon"].get<std::string>();
                        if(mapped.empty())continue;
                        const auto mtime=std::filesystem::last_write_time(iconFile,ec);
                        const auto low=toLower(mapped);
                        const auto prev=bestTime.find(low);
                        if(prev==bestTime.end()||(!ec&&mtime>prev->second)){
                            bestTime[low]=ec?std::filesystem::file_time_type{}:mtime;
                            exactMap[mapped]=iconFile;
                            lowerMap[low]=iconFile;
                        }
                    }catch(...){}
                }
            }
        }
        if(const auto it=exactMap.find(iconPath);it!=exactMap.end())return it->second;
        if(const auto it=lowerMap.find(toLower(iconPath));it!=lowerMap.end())return it->second;
        return {};
    }
    inline void ClearFallbackSidecarIndex()noexcept{(void)FallbackSidecarIconFile({},{},{},true);}
    // Runs on the reader thread (or inline if it could not start). No ImGui, no CacheState.
    inline void ReadBatch(DiskReader& reader,DiskBatch& batch){
        for(auto& result:batch.Reads){
            try{if(!result.File.empty()){HelpyIconPack::Safe(result.File);result.Valid=ReadThumbnail(result.File,result.Width,result.Height,result.Pixels);}
                if(result.Valid){
                    // The sidecar index and LRU stamp only need refreshing once per file per session, not on every read.
                    if(reader.Touched.size()>65536)reader.Touched.clear();
                    if(reader.Touched.insert(result.File.string()).second){
                        HelpyIconPack::Index(result.File,result.Icon);
                        std::error_code ec;std::filesystem::last_write_time(result.File,std::filesystem::file_time_type::clock::now(),ec);
                    }
                }
                else if(batch.Persistent){
                    auto file=HelpyPresentationCache::IconFile(batch.Cache,result.Icon);
                    if(file.empty()){
                        for(const auto& fb:batch.FallbackCaches){
                            file=HelpyPresentationCache::IconFile(fb,result.Icon);
                            if(!file.empty())break;
                        }
                    }
                    if(!file.empty()){
                        const auto bytes=HelpyIconPack::Read(file,16+256*256*4);HelpyIconPack::Pixels(bytes);
                        if(HelpyIconPack::Hash(bytes)!=file.stem().string())throw std::runtime_error("[RS-CACHE-004] Cached picture checksum mismatch.");
                        result.File=file;result.Presentation=true;result.Valid=DecodeThumbnail(bytes.data(),bytes.size(),result.Width,result.Height,result.Pixels);
                    }else{
                        // Check persistent Vault Ledger retained icons first (O(1) deterministic hash lookup; works offline & when mods are uninstalled)
                        bool loadedLedger=false;
                        if(!batch.VaultIcons.empty()&&!result.Icon.empty()){
                            try{
                                HelpyIconPack::Sha256 sha;sha.Add(result.Icon);
                                const auto ledgerFile=batch.VaultIcons/(sha.Finish().substr(0,24)+".rsicon");
                                std::error_code ec;
                                if(std::filesystem::is_regular_file(ledgerFile,ec)&&!ec){
                                    HelpyIconPack::Safe(ledgerFile);
                                    if(ReadThumbnail(ledgerFile,result.Width,result.Height,result.Pixels)){
                                        result.File=ledgerFile;result.Presentation=true;result.Valid=true;loadedLedger=true;
                                    }
                                }
                            }catch(...){}
                        }
                        if(!loadedLedger&&batch.Offline){
                            const auto sidecarFile=FallbackSidecarIconFile(batch.Cache,batch.FallbackCaches,result.Icon);
                            if(!sidecarFile.empty()){
                                HelpyIconPack::Safe(sidecarFile);
                                if(ReadThumbnail(sidecarFile,result.Width,result.Height,result.Pixels)){
                                    result.File=sidecarFile;result.Presentation=true;result.Valid=true;
                                }
                            }
                        }
                    }
                }
                else if(!batch.VaultIcons.empty()&&!result.Icon.empty()){
                    try{
                        HelpyIconPack::Sha256 sha;sha.Add(result.Icon);
                        const auto ledgerFile=batch.VaultIcons/(sha.Finish().substr(0,24)+".rsicon");
                        std::error_code ec;
                        if(std::filesystem::is_regular_file(ledgerFile,ec)&&!ec){
                            HelpyIconPack::Safe(ledgerFile);
                            if(ReadThumbnail(ledgerFile,result.Width,result.Height,result.Pixels)){
                                result.File=ledgerFile;result.Presentation=true;result.Valid=true;
                            }
                        }
                    }catch(...){}
                }
            }catch(...){result.Valid=false;}
        }
    }
    inline void ReaderLoop(DiskReader& reader){
        std::unique_lock lock(reader.Mutex);
        for(;;){
            reader.Wake.wait(lock,[&]{return reader.Stop||!reader.Jobs.empty();});
            if(reader.Stop)return;
            auto batch=std::move(reader.Jobs.front());reader.Jobs.pop_front();reader.Busy=true;
            lock.unlock();ReadBatch(reader,batch);lock.lock();
            reader.Busy=false;
            if(!reader.Stop)for(auto& result:batch.Reads)reader.Done.push_back(std::move(result));
            reader.Wake.notify_all();
        }
    }
    // Queue a batch for the reader (moved from only on success), starting it on first use.
    // False when no thread could start.
    inline bool SubmitRead(DiskBatch& batch){
        auto& reader=Reader();
        {std::lock_guard lock(reader.Mutex);
            if(!reader.Worker.joinable()){
                reader.Stop=false;
                try{reader.Worker=std::thread([&reader]{ReaderLoop(reader);});}catch(...){return false;}
            }
            reader.Jobs.push_back(std::move(batch));
        }
        reader.Wake.notify_all();return true;
    }
    // Drop reads not yet started; reads in progress come back stale and are discarded by epoch.
    inline void ResetDisk(CacheState& state){
        ++state.DiskEpoch;state.DiskQueue.clear();state.DiskQueued.clear();state.DiskReady.clear();
        auto& reader=Reader();if(ProcessExitInProgress.load())return;
        std::lock_guard lock(reader.Mutex);
        for(const auto& job:reader.Jobs)for(const auto& read:job.Reads)state.DiskActive.erase(read.Icon);
        for(const auto& read:reader.Done)state.DiskActive.erase(read.Icon);
        reader.Jobs.clear();reader.Done.clear();
    }
    // Stop and join the reader (it restarts lazily). During process exit Windows has already
    // stopped worker threads, so never wait or lock then.
    inline void StopReader(CacheState& state){
        auto& reader=Reader();
        if(ProcessExitInProgress.load()){if(reader.Worker.joinable())reader.Worker.detach();state.DiskActive.clear();return;}
        {std::lock_guard lock(reader.Mutex);reader.Stop=true;reader.Jobs.clear();reader.Done.clear();}
        reader.Wake.notify_all();
        if(reader.Worker.joinable()){if(reader.Worker.get_id()==std::this_thread::get_id())reader.Worker.detach();else reader.Worker.join();}
        {std::lock_guard lock(reader.Mutex);reader.Stop=false;reader.Busy=false;}
        state.DiskActive.clear();
    }
    // Test and shutdown helper: wait until every submitted batch has been read.
    inline bool WaitDiskIdle(std::chrono::milliseconds timeout){
        auto& reader=Reader();std::unique_lock lock(reader.Mutex);
        return reader.Wake.wait_for(lock,timeout,[&]{return reader.Jobs.empty()&&!reader.Busy;});
    }
    inline void PollDisk(CacheState& state){
        {auto& reader=Reader();std::lock_guard lock(reader.Mutex);
            for(auto& result:reader.Done){state.DiskActive.erase(result.Icon);state.DiskReady.push_back(std::move(result));}
            reader.Done.clear();}
        // Remember recent frame times so a read stays wanted for DiskWantedSeconds, not one frame.
        const bool context=ImGui::GetCurrentContext()!=nullptr;const int frame=context?ImGui::GetFrameCount():0;
        if(context){const double now=ImGui::GetTime();
            if(!state.FrameTimes.empty()&&(state.FrameTimes.back().first>frame||state.FrameTimes.back().second>now))state.FrameTimes.clear(); // new ImGui context
            if(state.FrameTimes.empty()||state.FrameTimes.back().first!=frame)state.FrameTimes.emplace_back(frame,now);
            while(state.FrameTimes.size()>1&&(now-state.FrameTimes.front().second>DiskWantedSeconds||state.FrameTimes.size()>4096))state.FrameTimes.pop_front();
        }
        const int recentFrame=context?std::min(frame-1,state.FrameTimes.front().first):0;
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(2);
        for(size_t uploaded=0;uploaded<MaxDiskBatch&&!state.DiskReady.empty();){
            auto result=std::move(state.DiskReady.front());state.DiskReady.pop_front();
            if(result.Epoch==state.DiskEpoch&&(result.Presentation||result.Source==HelpySourceCache::Fingerprint(result.Icon))){
                state.DiskChecked.insert(result.Icon);
                if(result.Valid){++uploaded;if(!InstallPixels(result))state.DiskChecked.erase(result.Icon);}
                const bool upgradedOrOffline=!result.Presentation||!HelpyEnvironment::NativeIconCaptureAvailable
                    ||(PluginRuntimeServices::ExternalDesktop&&!PluginRuntimeServices::GameProcessId.load());
                if(state.Textures.contains(result.Icon)&&upgradedOrOffline){state.Queued.erase(result.Icon);std::erase(state.High,result.Icon);std::erase(state.Normal,result.Icon);}
            }
            if(std::chrono::steady_clock::now()>=deadline)break;
        }
        // Keep the reader fed while earlier results upload; bound what waits in memory.
        if(state.DiskQueue.empty()||state.DiskActive.size()>=2*MaxDiskReadBatch||state.DiskReady.size()>=2*MaxDiskReadBatch)return;
        DiskBatch batch;
        while(batch.Reads.size()<MaxDiskReadBatch&&!state.DiskQueue.empty()){
            auto request=std::move(state.DiskQueue.front());state.DiskQueue.pop_front();state.DiskQueued.erase(request.Icon);
            const auto wanted=state.WantedFrame.find(request.Icon);
            if(request.Epoch!=state.DiskEpoch||(context&&(wanted==state.WantedFrame.end()||wanted->second<recentFrame)))continue;
            state.DiskActive.insert(request.Icon);batch.Reads.push_back(std::move(request));
        }
        if(batch.Reads.empty())return;
        batch.Cache=HelpySourceCache::Directory(false);batch.Persistent=HelpyRuntimePreferences::IconCacheLimitMB.load()>0;
        batch.Offline=(PluginRuntimeServices::ExternalDesktop&&!PluginRuntimeServices::GameProcessId.load())||!HelpyEnvironment::NativeIconCaptureAvailable;
        if(!VaultIconsDirectory.empty()){
            batch.VaultIcons=VaultIconsDirectory;
        }else{
            try{batch.VaultIcons=RuneSchemaData::Directory()/"RSSaves"/"vault-icons";}catch(...){}
        }
        {
            const auto normPrimary=batch.Cache.empty()?std::filesystem::path{}:batch.Cache.lexically_normal();
            for(const char* plat:{"steam","gamepass"}){
                try{
                    const auto cand=(RuneSchemaData::PlatformDirectory(plat)/"cache"/"item-icons").lexically_normal();
                    if(!cand.empty()&&cand!=normPrimary)batch.FallbackCaches.push_back(cand);
                }catch(...){}
            }
        }
        if(!SubmitRead(batch)){
            // No reader thread available: read inline so cached pictures still appear.
            ReadBatch(Reader(),batch);
            for(auto& result:batch.Reads){state.DiskActive.erase(result.Icon);state.DiskReady.push_back(std::move(result));}
        }
    }
    inline void DropStaleQueued(CacheState& state) {
        if(!ImGui::GetCurrentContext())return;
        const int frame=ImGui::GetFrameCount();
        const auto stale=[&](const std::string& icon){const auto it=state.WantedFrame.find(icon);return it==state.WantedFrame.end()||it->second!=frame;};
        auto prune=[&](std::deque<std::string>& queue){for(auto it=queue.begin();it!=queue.end();){if(stale(*it)){state.Queued.erase(*it);it=queue.erase(it);}else ++it;}};
        prune(state.High);prune(state.Normal);
        if(state.WantedFrame.size()>1024)for(auto it=state.WantedFrame.begin();it!=state.WantedFrame.end();){
            if(frame-it->second>360&&!state.Textures.contains(it->first)&&!state.Failed.contains(it->first)&&!state.Pending.contains(it->first))it=state.WantedFrame.erase(it);else ++it;
        }
    }
    inline std::string PopNext(CacheState& state,bool& fromHigh) {
        DropStaleQueued(state);std::string value;fromHigh=false;
        if(!state.High.empty()){fromHigh=true;value=std::move(state.High.front());state.High.pop_front();}
        else if(!state.Normal.empty()){value=std::move(state.Normal.front());state.Normal.pop_front();}
        if(!value.empty())state.Queued.erase(value);
        return value;
    }
    inline std::string PopNext(CacheState& state) {bool ignored=false;return PopNext(state,ignored);}
    inline void ApplyResult(CacheState& state,nlohmann::json result) {
        const auto icon=result.value("Icon",std::string{});if(icon.empty())return;const auto status=result.value("Status",std::string{});
        if(status.starts_with("World changed")){state.Pending.clear();state.PendingSince.clear();state.IconCooldown.clear();state.High.clear();state.Normal.clear();state.Queued.clear();state.Failed.clear();state.Attempts.clear();state.RetryAt.clear();return;}
        if(status=="Ready") {
            if(result.contains("SourceKey")&&result.value("SourceKey",std::string{})!=HelpySourceCache::Fingerprint(icon)){state.Pending.erase(icon);state.PendingSince.erase(icon);if(state.Queued.insert(icon).second)state.High.push_back(icon);state.NextSubmit=std::chrono::steady_clock::now()+std::chrono::milliseconds(500);return;}
            state.Pending.erase(icon);state.PendingSince.erase(icon);state.IconCooldown.erase(icon);state.Attempts.erase(icon);state.RetryAt.erase(icon);const auto file=result.value("File",std::string{});
            if(HelpyIconTrace::Enabled())HelpyIconTrace::Event("plugin-result",icon,"status='Ready' file='"+file+"' cacheHit="+(result.value("CacheHit",false)?std::string("true"):std::string("false")));
            state.DiskChecked.erase(icon);if(file.empty()||!Install(icon,std::filesystem::path(file)))state.Failed.insert(icon);
        }
        else if(status=="Error") {
            const auto now=std::chrono::steady_clock::now();
            state.Pending.erase(icon);state.PendingSince.erase(icon);const int attempt=++state.Attempts[icon];const auto error=result.value("Error",std::string{});
            const bool blank=error.find("blank item icon")!=std::string::npos||error.find("blank-payload")!=std::string::npos;
            const bool transient=!blank&&(result.value("Retryable",false)||error.find("timed out")!=std::string::npos||error.find("not accepted")!=std::string::npos||error.find("expired")!=std::string::npos);
            const int maxAttempts=transient?5:3;
            if(HelpyIconTrace::Enabled())HelpyIconTrace::Event("plugin-result-error",icon,"attempt="+std::to_string(attempt)+" error='"+error+"'");
            if(attempt>=maxAttempts){
                state.Failed.insert(icon);state.IconCooldown.erase(icon);
                if(transient)state.RetryAt[icon]=now+TransientRetryAfter;
            }
            else {
                const int delayMs=blank?(60*attempt*attempt):(120*attempt);
                if(blank&&HelpyIconTrace::Enabled())HelpyIconTrace::Event("defer-warm",icon,"attempt="+std::to_string(attempt)+" delayMs="+std::to_string(delayMs));
                if(state.Queued.insert(icon).second)state.High.push_back(icon);
                if(blank)state.NextSubmit=now+std::chrono::milliseconds(delayMs);
                else state.IconCooldown[icon]=now+std::chrono::milliseconds(delayMs);
            }
        }
    }
}

inline void InvalidateIcons(const std::vector<std::string>& icons){
    auto& state=detail::State();
    detail::ResetDisk(state);
    for(const auto& icon:icons){
        const auto found=state.Textures.find(icon);
        if(found!=state.Textures.end()){
            if(found->second){found->second->SetStatus(ImTextureStatus_WantDestroy);state.RetiredTextures.push_back(found->second);}
            state.Textures.erase(found);
        }
        state.TextureSourceKeys.erase(icon);state.ReadyTraced.erase(icon);
        state.DiskChecked.erase(icon);state.Failed.erase(icon);state.Attempts.erase(icon);state.RetryAt.erase(icon);state.IconCooldown.erase(icon);
    }
}
inline void InvalidateSource(bool preserveUnchanged=false){
    auto& state=detail::State();
    detail::ResetDisk(state);
    for(auto it=state.Textures.begin();it!=state.Textures.end();){
        const auto fingerprint=HelpySourceCache::Fingerprint(it->first);
        const auto saved=state.TextureSourceKeys.find(it->first);
        if(preserveUnchanged&&saved!=state.TextureSourceKeys.end()&&((saved->second=="presentation"&&fingerprint.empty())||(!fingerprint.empty()&&saved->second==fingerprint))){++it;continue;}
        if(auto* texture=it->second){texture->SetStatus(ImTextureStatus_WantDestroy);state.RetiredTextures.push_back(texture);}
        state.TextureSourceKeys.erase(it->first);state.ReadyTraced.erase(it->first);it=state.Textures.erase(it);
    }
    if(preserveUnchanged){
        const auto keep=[&](const std::string& icon){
            const auto fingerprint=HelpySourceCache::Fingerprint(icon);
            const auto request=state.RequestSourceKeys.find(icon),texture=state.TextureSourceKeys.find(icon);
            return !fingerprint.empty()&&((request!=state.RequestSourceKeys.end()&&request->second==fingerprint)
                ||(texture!=state.TextureSourceKeys.end()&&texture->second==fingerprint));
        };
        std::erase_if(state.DiskChecked,[&](const auto& icon){return !keep(icon);});
        std::erase_if(state.Pending,[&](const auto& icon){return !keep(icon);});
        std::erase_if(state.PendingSince,[&](const auto& value){return !keep(value.first);});
        std::erase_if(state.IconCooldown,[&](const auto& value){return !keep(value.first);});
        std::erase_if(state.Failed,[&](const auto& icon){return !keep(icon);});
        std::erase_if(state.Queued,[&](const auto& icon){return !keep(icon);});
        std::erase_if(state.High,[&](const auto& icon){return !keep(icon);});
        std::erase_if(state.Normal,[&](const auto& icon){return !keep(icon);});
        std::erase_if(state.Attempts,[&](const auto& value){return !keep(value.first);});
        std::erase_if(state.RetryAt,[&](const auto& value){return !keep(value.first);});
        std::erase_if(state.RequestSourceKeys,[&](const auto& value){return !keep(value.first);});
    }else{
        state.DiskChecked.clear();state.Pending.clear();state.PendingSince.clear();state.IconCooldown.clear();state.Failed.clear();state.Queued.clear();state.High.clear();state.Normal.clear();state.Attempts.clear();state.RetryAt.clear();state.RequestSourceKeys.clear();
    }
}
inline void Update() {
    auto& state=detail::State();detail::ReapRetired(state);
    const int cacheMode=HelpyRuntimePreferences::IconCacheLimitMB.load()==0?0:1;
    if(state.CacheMode!=cacheMode){state.CacheMode=cacheMode;state.DiskChecked.clear();detail::ResetDisk(state);if(HelpyIconTrace::Enabled())HelpyIconTrace::Event("cache-mode","",std::string("persistent=")+(cacheMode?"true":"false"));}
    const auto generation=SpawnToolRequests::CurrentGeneration();
    if(state.Generation!=generation) {
        state.Generation=generation;state.Pending.clear();state.PendingSince.clear();state.IconCooldown.clear();state.High.clear();state.Normal.clear();state.Queued.clear();state.Failed.clear();state.WantedFrame.clear();state.Attempts.clear();state.RetryAt.clear();state.RequestSourceKeys.clear();state.NextSubmit={};
    }
    detail::PollDisk(state); // Bounded uploads; the disk reader thread never touches ImGui.
    for(auto it=state.PendingPixelFree.begin();it!=state.PendingPixelFree.end();){
        const auto found=state.Textures.find(*it);
        if(found==state.Textures.end()||!found->second||found->second->Status==ImTextureStatus_Destroyed){it=state.PendingPixelFree.erase(it);continue;}
        if(found->second->Status==ImTextureStatus_OK){
            if(HelpyIconTrace::Enabled()&&state.ReadyTraced.insert(*it).second)HelpyIconTrace::Event("texture-ready",*it);
            if(found->second->Pixels)found->second->DestroyPixels();
            it=state.PendingPixelFree.erase(it);
            continue;
        }
        ++it;
    }
    if(RemoteRead) {
        for(int i=0;i<64;++i){nlohmann::json result;if(!RemoteRead(result))break;detail::ApplyResult(state,std::move(result));}
    } else if(!state.Pending.empty()) {
        auto result=ItemIconRequests::Read();const auto icon=result.value("Icon",std::string{});if(state.Pending.contains(icon))detail::ApplyResult(state,std::move(result));
    }
    const auto now=std::chrono::steady_clock::now();
    for(auto it=state.PendingSince.begin();it!=state.PendingSince.end();){
        if(!state.Pending.contains(it->first)){it=state.PendingSince.erase(it);continue;}
        if(now-it->second<detail::PendingTimeout){++it;continue;}
        const auto icon=it->first;it=state.PendingSince.erase(it);state.Pending.erase(icon);
        const int attempt=++state.Attempts[icon];
        if(HelpyIconTrace::Enabled())HelpyIconTrace::Event("pending-timeout",icon,"attempt="+std::to_string(attempt));
        if(attempt>=5){state.Failed.insert(icon);state.IconCooldown.erase(icon);state.RetryAt[icon]=now+detail::TransientRetryAfter;}
        else {
            state.IconCooldown[icon]=now+std::chrono::milliseconds(200);
            if(state.Queued.insert(icon).second)state.High.push_back(icon);
        }
    }
    for(auto it=state.RetryAt.begin();it!=state.RetryAt.end();){
        if(now>=it->second){state.Failed.erase(it->first);state.Attempts.erase(it->first);state.DiskChecked.erase(it->first);state.IconCooldown.erase(it->first);it=state.RetryAt.erase(it);}else ++it;
    }
    // Only current-frame visible demand may start a capture. Cache misses wait
    // for source identity; an already accepted capture may finish after hiding.
    if(!HelpySourceCache::Ready()||now<state.NextSubmit)return;
    const std::size_t maxActive=RemoteSubmit?detail::MaxActiveRemote:1;
    std::vector<std::pair<std::string,bool>> deferred;
    while(state.Pending.size()<maxActive) {
        bool fromHigh=false;
        auto next=detail::PopNext(state,fromHigh);if(next.empty())break;
        const auto savedKey=state.TextureSourceKeys.find(next);
        const bool isPresentationPlaceholder=savedKey!=state.TextureSourceKeys.end()&&savedKey->second=="presentation";
        if((state.Textures.contains(next)&&!isPresentationPlaceholder)||state.Failed.contains(next)||state.Pending.contains(next))continue;
        if(const auto cool=state.IconCooldown.find(next);cool!=state.IconCooldown.end()){
            if(now<cool->second){deferred.emplace_back(std::move(next),fromHigh);continue;}
            state.IconCooldown.erase(cool);
        }
        // Newly observed cross-source icons wait for the core's copied source
        // manifest; do not burn their capture retries while it is being built.
        if(HelpySourceCache::Fingerprint(next).empty()){
            deferred.emplace_back(std::move(next),fromHigh);
            state.NextSubmit=now+std::chrono::milliseconds(250);break;
        }
        // An automatic/manual pack import may finish after the first disk
        // miss. Recheck at dispatch so cached pixels win over a new capture.
        if(!isPresentationPlaceholder&&detail::TryInstallDisk(next))continue;
        if(state.DiskQueued.contains(next)||state.DiskActive.contains(next)
            ||std::any_of(state.DiskReady.begin(),state.DiskReady.end(),[&](const auto& row){return row.Icon==next;})){
            deferred.emplace_back(std::move(next),fromHigh);continue;
        }
        if(HelpySourceCache::Current.Provisional){deferred.emplace_back(std::move(next),fromHigh);state.NextSubmit=now+std::chrono::milliseconds(250);break;}
        state.RequestSourceKeys[next]=HelpySourceCache::Fingerprint(next);
        const bool accepted=RemoteSubmit?RemoteSubmit(next):ItemIconRequests::TrySubmit({{"Icon",next}});
        if(!accepted){if(HelpyIconTrace::Enabled())HelpyIconTrace::Event("submit-rejected",next);deferred.emplace_back(std::move(next),fromHigh);state.NextSubmit=now+std::chrono::milliseconds(16);break;}
        if(HelpyIconTrace::Enabled())HelpyIconTrace::Event("submit",next,"accepted=true");
        state.PendingSince[next]=now;state.Pending.insert(std::move(next));
    }
    for(auto it=deferred.rbegin();it!=deferred.rend();++it){
        if(state.Queued.insert(it->first).second)(it->second?state.High:state.Normal).push_front(std::move(it->first));
    }
}
// Also stops the disk reader thread; the plugin and the standalone window call this before unloading.
inline void ClearRemote(){auto& state=detail::State();detail::ResetDisk(state);detail::StopReader(state);RemoteSubmit={};RemoteRead={};}
inline void Shutdown(){ClearRemote();InvalidateSource();}
// After renderer shutdown, while its ImGui context can still unregister user textures.
inline void ReleaseTextures(){
    if(!ImGui::GetCurrentContext())return;
    auto& state=detail::State();
    for(auto* texture:state.RetiredTextures)if(texture&&!texture->BackendUserData)texture->SetStatus(ImTextureStatus_Destroyed);
    detail::ReapRetired(state);
    if(state.RetiredTextures.empty()){const auto epoch=state.DiskEpoch;state=detail::CacheState{};state.DiskEpoch=epoch;}
}
inline ImTextureData* Get(const std::string& iconPath){const auto& textures=detail::State().Textures;const auto found=textures.find(iconPath);return found==textures.end()?nullptr:found->second;}
inline bool Failed(const std::string& iconPath){return detail::State().Failed.contains(iconPath);}
inline void RetryFailed(){auto& state=detail::State();for(const auto& icon:state.Failed){state.DiskChecked.erase(icon);state.Attempts.erase(icon);state.IconCooldown.erase(icon);}state.Failed.clear();state.RetryAt.clear();}
inline bool PromoteQueued(detail::CacheState& state,const std::string& iconPath) {
    if(!state.Queued.contains(iconPath))return false;
    const auto highIt=std::find(state.High.begin(),state.High.end(),iconPath);
    if(highIt!=state.High.end())return true;
    const auto normalIt=std::find(state.Normal.begin(),state.Normal.end(),iconPath);
    if(normalIt!=state.Normal.end())state.Normal.erase(normalIt);
    state.High.push_front(iconPath);
    if(HelpyIconTrace::Enabled())HelpyIconTrace::Event("queue-promote",iconPath,"priority='high'");
    return true;
}
inline bool MakeRoomForVisible(detail::CacheState& state,const std::string& iconPath) {
    if(state.Queued.size()<detail::MaxQueued)return true;
    while(!state.Normal.empty()) {
        auto victim=std::move(state.Normal.back());state.Normal.pop_back();
        if(!state.Queued.erase(victim))continue;
        if(HelpyIconTrace::Enabled())HelpyIconTrace::Event("queue-evict-prefetch",victim,"for='"+iconPath+"'");
        return true;
    }
    return false;
}
inline void Queue(const std::string& iconPath,bool highPriority=false) {
    if(iconPath.empty()||!detail::BackendSupportsTextures())return;
    auto& state=detail::State();state.WantedFrame[iconPath]=ImGui::GetFrameCount();
    const bool trace=HelpyIconTrace::Enabled();
    if(trace)HelpyIconTrace::Event("icon-demand",iconPath,std::string("priority='")+(highPriority?"high":"normal")+"' resident="+std::to_string(state.Textures.size()));
    const auto savedKey=state.TextureSourceKeys.find(iconPath);
    const bool isPresentationPlaceholder=savedKey!=state.TextureSourceKeys.end()&&savedKey->second=="presentation";
    const bool canUpgradePresentation=isPresentationPlaceholder&&HelpyEnvironment::NativeIconCaptureAvailable
        &&HelpySourceCache::Ready()&&!HelpySourceCache::Current.Provisional&&!HelpySourceCache::Fingerprint(iconPath).empty();
    if(state.Textures.contains(iconPath)&&!canUpgradePresentation){if(trace)HelpyIconTrace::Event("icon-gate",iconPath,"reason='resident'");return;}
    if(!isPresentationPlaceholder&&detail::TryInstallDisk(iconPath))return;
    if(!HelpyEnvironment::NativeIconCaptureAvailable)return;
    state.RequestSourceKeys[iconPath]=HelpySourceCache::Fingerprint(iconPath);
    if(state.Failed.contains(iconPath)){if(trace)HelpyIconTrace::Event("icon-gate",iconPath,"reason='failed'");return;}
    if(state.Pending.contains(iconPath)){if(trace)HelpyIconTrace::Event("icon-gate",iconPath,"reason='pending'");return;}
    if(state.Queued.contains(iconPath)){if(highPriority)PromoteQueued(state,iconPath);return;}
    if(state.Queued.size()>=detail::MaxQueued&&(!highPriority||!MakeRoomForVisible(state,iconPath))){if(trace)HelpyIconTrace::Event("queue-drop",iconPath,std::string("reason='queue-cap' priority='")+(highPriority?"high":"normal")+"'");return;}
    if(trace)HelpyIconTrace::Event("queue",iconPath,std::string("priority='")+(highPriority?"high":"normal")+"'");
    state.Queued.insert(iconPath);(highPriority?state.High:state.Normal).push_back(iconPath);
}
inline bool ExportPixels(const std::string& iconPath,int& width,int& height,std::vector<unsigned char>& pixels){
    if(iconPath.empty())return false;
    const auto& state=detail::State();
    const auto it=state.Textures.find(iconPath);
    if(it!=state.Textures.end()&&it->second){
        const auto* tex=it->second;
        if(tex->Pixels&&tex->Width>=1&&tex->Height>=1&&tex->Width<=256&&tex->Height<=256&&tex->BytesPerPixel==4){
            const std::size_t total=static_cast<std::size_t>(tex->Width)*static_cast<std::size_t>(tex->Height)*4u;
            width=tex->Width;height=tex->Height;
            pixels.resize(total);
            std::memcpy(pixels.data(),tex->Pixels,total);
            return true;
        }
    }
    try{
        auto file=detail::DiskFile(iconPath);
        std::error_code ec;
        if(!file.empty()&&std::filesystem::is_regular_file(file,ec)&&!ec){
            HelpyIconPack::Safe(file);
            if(detail::ReadThumbnail(file,width,height,pixels))return true;
        }
        const auto primary=HelpySourceCache::Directory(false);
        if(!primary.empty()){
            file=HelpyPresentationCache::IconFile(primary,iconPath);
            if(!file.empty()&&detail::ReadThumbnail(file,width,height,pixels))return true;
        }
        for(const char* plat:{"steam","gamepass"}){
            const auto cand=RuneSchemaData::PlatformDirectory(plat)/"cache"/"item-icons";
            file=HelpyPresentationCache::IconFile(cand,iconPath);
            if(!file.empty()&&detail::ReadThumbnail(file,width,height,pixels))return true;
        }
    }catch(...){}
    return false;
}
inline bool Draw(const std::string& iconPath,const ImVec2& minimum,const ImVec2& maximum,bool highPriority=false) {
    if(!ImGui::IsRectVisible(minimum,maximum))return false;
    const bool trace=HelpyIconTrace::Enabled();
    if(trace&&!iconPath.empty())HelpyIconTrace::Event("visible-request",iconPath,std::string("priority='")+(highPriority?"high":"normal")+"'");
    if(auto* texture=Get(iconPath)){
        auto& state=detail::State();state.WantedFrame[iconPath]=ImGui::GetFrameCount();
        if(texture->Status==ImTextureStatus_OK){
            if(trace&&state.ReadyTraced.insert(iconPath).second)HelpyIconTrace::Event("texture-ready",iconPath);
            ImGui::GetWindowDrawList()->AddImage(texture->GetTexRef(),minimum,maximum);return true;
        }
        if(trace)HelpyIconTrace::Event("texture-wait",iconPath,"status="+std::to_string(static_cast<int>(texture->Status)));
        return false;
    }
    Queue(iconPath,highPriority);return false;
}

struct DiskStats {std::uintmax_t Bytes=0;std::size_t Files=0;};
inline std::filesystem::path ActiveDiskFolder(){return HostServices::CacheDirectory()/(HelpyRuntimePreferences::IconCacheLimitMB.load()==0?"item-icons-live":"item-icons");}
inline DiskStats ScanDiskStats(const std::filesystem::path& folder){DiskStats stats;std::error_code ec;if(!std::filesystem::is_directory(folder,ec)||ec)return stats;
    for(std::filesystem::recursive_directory_iterator it(folder,ec),end;!ec&&it!=end;it.increment(ec)){
        const auto attributes=GetFileAttributesW(it->path().c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&FILE_ATTRIBUTE_REPARSE_POINT)){it.disable_recursion_pending();continue;}
        if(!it->is_regular_file(ec)||ec){ec.clear();continue;}if(it->path().extension()!=L".rsicon")continue;const auto size=it->file_size(ec);if(ec){ec.clear();continue;}stats.Bytes+=size;++stats.Files;}return stats;}
inline DiskStats CurrentDiskStats(){return ScanDiskStats(ActiveDiskFolder());}
inline bool RemoveDiskFolder(const std::filesystem::path& folder){
    const auto base=std::filesystem::absolute(HostServices::CacheDirectory()).lexically_normal();
    const auto target=std::filesystem::absolute(folder).lexically_normal();
    if(target.parent_path()!=base||(target.filename()!=L"item-icons"&&target.filename()!=L"item-icons-live"))return false;
    std::error_code ec;if(!std::filesystem::exists(target,ec))return !ec;
    // Never follow a redirected cache or a nested junction during cleanup.
    for(auto check=target;check!=base.parent_path();check=check.parent_path()){
        const auto attrs=GetFileAttributesW(check.c_str());if(attrs==INVALID_FILE_ATTRIBUTES||(attrs&FILE_ATTRIBUTE_REPARSE_POINT))return false;
    }
    std::size_t entries=0;for(std::filesystem::recursive_directory_iterator it(target,ec),end;!ec&&it!=end;it.increment(ec)){
        const auto attrs=GetFileAttributesW(it->path().c_str());if(attrs==INVALID_FILE_ATTRIBUTES||(attrs&FILE_ATTRIBUTE_REPARSE_POINT)||++entries>1000000)return false;
    }
    if(ec)return false;std::filesystem::remove_all(target,ec);return !ec;
}
inline bool CleanDiskCache(){auto& state=detail::State();detail::ResetDisk(state);detail::StopReader(state);detail::ClearFallbackSidecarIndex();const bool persistent=RemoveDiskFolder(HostServices::CacheDirectory()/"item-icons");const bool live=RemoveDiskFolder(HostServices::CacheDirectory()/"item-icons-live");
    InvalidateSource();HelpyRuntimePreferences::IconCacheEpoch.fetch_add(1);if(RemoteResetAccounting)RemoteResetAccounting();return persistent&&live;}
inline void TrimMemory(bool releaseAllTextures)noexcept{
    auto& state=detail::State();
    detail::ClearFallbackSidecarIndex();
    if(releaseAllTextures){
        detail::ResetDisk(state);
        detail::StopReader(state);
        {auto& reader=detail::Reader();std::lock_guard lock(reader.Mutex);std::unordered_set<std::string>().swap(reader.Touched);std::deque<detail::DiskBatch>().swap(reader.Jobs);std::vector<detail::DiskRead>().swap(reader.Done);}
        for(auto& [key,texture]:state.Textures){
            if(texture){texture->SetStatus(ImTextureStatus_WantDestroy);state.RetiredTextures.push_back(texture);}
        }
        std::unordered_map<std::string,ImTextureData*>().swap(state.Textures);
        std::unordered_map<std::string,std::string>().swap(state.TextureSourceKeys);
        std::unordered_map<std::string,std::string>().swap(state.RequestSourceKeys);
        std::vector<std::string>().swap(state.PendingPixelFree);
        std::unordered_set<std::string>().swap(state.Failed);
        std::unordered_set<std::string>().swap(state.Queued);
        std::unordered_set<std::string>().swap(state.DiskChecked);
        std::unordered_set<std::string>().swap(state.ReadyTraced);
        std::unordered_set<std::string>().swap(state.DiskQueued);
        std::unordered_map<std::string,int>().swap(state.WantedFrame);
        std::unordered_map<std::string,int>().swap(state.Attempts);
        std::unordered_map<std::string,std::chrono::steady_clock::time_point>().swap(state.RetryAt);
        std::unordered_map<std::string,std::chrono::steady_clock::time_point>().swap(state.IconCooldown);
        std::deque<std::string>().swap(state.High);
        std::deque<std::string>().swap(state.Normal);
        std::deque<detail::DiskRead>().swap(state.DiskQueue);
        std::deque<detail::DiskRead>().swap(state.DiskReady);
        std::deque<std::pair<int,double>>().swap(state.FrameTimes);
        HelpyPresentationCache::TrimIconFileCache();
        detail::ReapRetired(state);
        return;
    }
    const int frame=ImGui::GetFrameCount();
    for(auto it=state.Textures.begin();it!=state.Textures.end();){
        auto* texture=it->second;
        const auto wanted=state.WantedFrame.find(it->first);
        const int last=wanted==state.WantedFrame.end()?-1000000:wanted->second;
        if(texture&&texture->Status==ImTextureStatus_OK&&frame-last>30){
            const auto key=it->first;
            it=state.Textures.erase(it);
            state.TextureSourceKeys.erase(key);
            state.ReadyTraced.erase(key);
            state.DiskChecked.erase(key);
            state.WantedFrame.erase(key);
            texture->SetStatus(ImTextureStatus_WantDestroy);
            state.RetiredTextures.push_back(texture);
        }else ++it;
    }
    if(state.DiskChecked.size()>8192)std::unordered_set<std::string>().swap(state.DiskChecked);
    if(state.WantedFrame.size()>4096)std::unordered_map<std::string,int>().swap(state.WantedFrame);
    detail::ReapRetired(state);
}
}
