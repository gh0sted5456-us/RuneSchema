#pragma once
#include "Core/ProcessExitFuture.h"
#include "Core/BackgroundPolicy.h"
#include "Core/HelpyUiAssets.h"
#include "Core/HelpySplash.h"
#include "Generator/HelpyImGuiTheme.h"
#include "Runtime/HelpyPaths.h"
#include "Core/HelpyPreviewHooks.h"
#include <d3d11.h>
#include <windows.h>
#include <shellapi.h>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <set>
#include <vector>
namespace PS::HelpyBackgrounds {
struct Pixels {unsigned Width=0,Height=0;std::vector<unsigned char> Data;std::string Error;};
struct Image {ID3D11ShaderResourceView* Texture=nullptr;unsigned Width=0,Height=0;ImVec2 UV0{0,0},UV1{1,1};};
inline std::set<std::string> Auxiliary;
inline void RequestImage(const std::string& name){if(HelpyUiAssets::Known(name))Auxiliary.insert(name);}
inline std::function<Pixels(const std::filesystem::path&)> Decode;
inline std::function<ID3D11ShaderResourceView*(const Pixels&)> Upload;
inline PS::ProcessExitFuture<Pixels> Worker;
inline std::string Pending,Selection,Error;
inline std::map<std::string,Image> Images;
inline std::set<std::string> Failed;
inline std::vector<std::string> Files;
inline std::vector<ID3D11ShaderResourceView*> Retired;
inline bool Listed=false,DraftReady=false,Preview=false,SettingsVisible=false;
inline float DraftStrength=.12f;
inline size_t Uploads=0;
inline std::filesystem::path Folder(){return HelpyPaths::BackgroundsFolder();}
inline std::filesystem::path Resolve(const std::string& name){
    const auto custom=Folder()/std::filesystem::u8path(name);std::error_code error;if(std::filesystem::is_regular_file(custom,error))return custom;
    if(name=="RuneSchema.png")return HelpyPaths::Asset("RuneSchema.png");
    if(name=="Dragonwilds.png"||name=="dragonwilds.png")return HelpyPaths::Asset("dragonwilds.png");
    if(HelpyUiAssets::Known(name))return HelpyPaths::Asset(name.c_str());
    return custom;
}
inline const std::string& Effective(){return Preview?Selection:HelpyImGuiTheme::Current.backgroundFile;}
inline bool Opaque(){return BackgroundPolicy::Filename(Effective());}
inline void Refresh(){
    Files.clear();Error.clear();Failed.clear();Listed=true;
    try{const auto folder=Folder();
        for(const auto* builtin:{"RuneSchema.png","Dragonwilds.png"})if(std::filesystem::is_regular_file(Resolve(builtin)))Files.push_back(builtin);
        if(!std::filesystem::is_directory(folder))return;
        if(GetFileAttributesW(folder.c_str())&FILE_ATTRIBUTE_REPARSE_POINT)throw std::runtime_error("Background folder links are not supported.");
        size_t inspected=0;for(const auto& file:std::filesystem::directory_iterator(folder)){
            if(++inspected>512){Error="Folder listing limited to 512 entries.";break;}
            const auto utf8=file.path().filename().u8string();const std::string name(utf8.begin(),utf8.end());
            if(!BackgroundPolicy::Filename(name)||!file.is_regular_file()||(GetFileAttributesW(file.path().c_str())&FILE_ATTRIBUTE_REPARSE_POINT))continue;
            if(file.file_size()>20*1024*1024)continue;Files.push_back(name);if(Files.size()==128){Error="Showing the first 128 background images.";break;}
        }std::sort(Files.begin(),Files.end());Files.erase(std::unique(Files.begin(),Files.end()),Files.end());
        for(const auto& [name,image]:Images)if(image.Texture)Retired.push_back(image.Texture);Images.clear();
    }catch(const std::exception& e){Error=e.what();}
}
inline void Pump(){
    HelpyImGuiTheme::PictureBackingActive=Opaque();
    for(auto* texture:Retired)texture->Release();Retired.clear();
    if(Worker.valid()&&Worker.wait_for(std::chrono::seconds(0))==std::future_status::ready){
        auto pixels=Worker.get();
        if(pixels.Error.empty()&&Upload){if(auto* texture=Upload(pixels)){Image image{texture,pixels.Width,pixels.Height};
            if(Pending.starts_with("scale-")){unsigned left=pixels.Width,top=pixels.Height,right=0,bottom=0;for(unsigned y=0;y<pixels.Height;++y)for(unsigned x=0;x<pixels.Width;++x)if(pixels.Data[(size_t(y)*pixels.Width+x)*4+3]>32){left=std::min(left,x);top=std::min(top,y);right=std::max(right,x+1);bottom=std::max(bottom,y+1);}if(right>left&&bottom>top){image.UV0={float(left)/pixels.Width,float(top)/pixels.Height};image.UV1={float(right)/pixels.Width,float(bottom)/pixels.Height};}}
            Images[Pending]=image;++Uploads;}else pixels.Error="Could not upload background texture.";}
        if(!pixels.Error.empty()){Failed.insert(Pending);Error=pixels.Error;}Pending.clear();
    }
    const auto active=Effective();auto wanted=std::move(Auxiliary);Auxiliary.clear();if(!active.empty())wanted.insert(active);if(SettingsVisible&&!Selection.empty())wanted.insert(Selection);
    for(auto it=Images.begin();it!=Images.end();){
        if(!wanted.contains(it->first)){
            if(it->second.Texture)it->second.Texture->Release();
            it=Images.erase(it);
        }else ++it;
    }
    if(!Worker.valid()&&Decode){for(const auto& name:wanted){
        if(!BackgroundPolicy::Filename(name)||Images.contains(name)||Failed.contains(name))continue;
        Pending=name;const auto file=Resolve(name);const auto decoder=Decode;
        Worker=std::async(std::launch::async,[file,decoder]{try{return decoder(file);}catch(const std::exception& e){return Pixels{0,0,{},e.what()};}catch(...){return Pixels{0,0,{},"Could not decode background."};}});break;
    }}SettingsVisible=false;
}
inline const Image* Find(const std::string& name){const auto found=Images.find(name);return found==Images.end()?nullptr:&found->second;}
inline void DrawWindow(float opacity=1.f){
    if(!Opaque())return;const auto* image=Find(Effective());
    const auto strength=BackgroundPolicy::Strength(Preview?DraftStrength:HelpyImGuiTheme::Current.backgroundStrength);
    const auto a=ImGui::GetWindowPos(),size=ImGui::GetWindowSize();
    auto* draw=ImGui::GetWindowDrawList();draw->PushClipRect(a,{a.x+size.x,a.y+size.y},true);
    const auto base=HelpyImGuiTheme::Current.window;
    const auto layers=BackgroundPolicy::TintLayers(opacity,image&&image->Texture?strength:0.f);
    draw->AddRectFilled(a,{a.x+size.x,a.y+size.y},ImGui::GetColorU32(ImVec4(base.x,base.y,base.z,layers.Base)));
    if(image&&image->Texture){
        const auto crop=BackgroundPolicy::Cover(float(image->Width),float(image->Height),size.x,size.y);
        draw->AddImage(ImTextureRef(image->Texture),a,{a.x+size.x,a.y+size.y},{crop.Left,crop.Top},{crop.Right,crop.Bottom},ImGui::GetColorU32(ImVec4(1,1,1,layers.Image)));
    }draw->PopClipRect();
#if defined(HELPY_PREVIEW)
    ++HelpyPreviewHooks::BackgroundDraws;
#endif
}
inline void DrawSplash(double elapsed,bool animate,float opacity){
    static const std::array<std::string,2> names{"source-base-game.png","source-scorched-wilderness.png"};
    for(const auto& name:names)RequestImage(name);
    const auto rotation=HelpySplash::Cycle(animate?elapsed:0,names.size(),HelpyImGuiTheme::Current.splashLogoSeconds*2.f);
    const auto* first=Find(names[rotation.First]);
    const auto* next=Find(names[rotation.Next]);
    if(!first&&!next)return;
    const auto a=ImGui::GetWindowPos(),size=ImGui::GetWindowSize();
    auto* draw=ImGui::GetWindowDrawList();
    const auto paint=[&](const Image* image,float alpha){
        if(!image||alpha<=0)return;
        const auto crop=BackgroundPolicy::Cover(float(image->Width),float(image->Height),size.x,size.y);
        draw->AddImage(ImTextureRef(image->Texture),a,{a.x+size.x,a.y+size.y},{crop.Left,crop.Top},{crop.Right,crop.Bottom},ImGui::GetColorU32(ImVec4(1,1,1,alpha)));
    };
    const float strength=.22f*opacity;
    if(!first||!next||first==next){paint(first?first:next,strength);return;}
    const float incoming=strength*rotation.Fade;
    paint(first,strength*(1-rotation.Fade)/(1-incoming));
    paint(next,incoming);
}
inline void Render(){
    SettingsVisible=true;auto& theme=HelpyImGuiTheme::Current;
    if(!DraftReady){DraftReady=true;Selection=theme.backgroundFile;DraftStrength=theme.backgroundStrength;}
    if(!Listed)Refresh();
    ImGui::TextWrapped("Pictures sit behind Helpy's dark tint and block windows underneath. Choose Clear glass to restore RuneSchema's transparent style. Your own artwork stays local.");
    ImGui::SetNextItemWidth(std::min(theme.X(360),ImGui::GetContentRegionAvail().x));
    if(ImGui::BeginCombo("Picture",Selection.empty()?"Clear glass (RuneSchema default)":Selection.c_str())){
        if(ImGui::Selectable("Clear glass (RuneSchema default)",Selection.empty()))Selection.clear();
        for(const auto& name:Files)if(ImGui::Selectable(name.c_str(),Selection==name)){Selection=name;Error.clear();}
        ImGui::EndCombo();
    }
    if(const auto* image=Find(Selection)){
        const auto width=std::min(theme.X(440),ImGui::GetContentRegionAvail().x),height=theme.Y(200);
        const auto scale=std::min(width/image->Width,height/image->Height);
        ImGui::Image(ImTextureRef(image->Texture),{image->Width*scale,image->Height*scale});
#if defined(HELPY_PREVIEW)
        HelpyPreviewHooks::BackgroundPicture=HelpyPreviewHooks::LastRect();
#endif
    }else if(!Selection.empty())ImGui::TextDisabled(Failed.contains(Selection)?"Preview unavailable":"Loading picture preview...");
    ImGui::SliderFloat("Image strength",&DraftStrength,0,.3f,"%.2f");
    ImGui::Checkbox("Preview in Helpy (not saved)",&Preview);
    if(HelpyImGuiTheme::SoftButton("Apply background")){theme.backgroundFile=Selection;theme.backgroundStrength=BackgroundPolicy::Strength(DraftStrength);Preview=false;HelpyImGuiTheme::SaveCurrent();}
    ImGui::SameLine();if(HelpyImGuiTheme::SoftButton("Cancel preview")){Preview=false;Selection=theme.backgroundFile;DraftStrength=theme.backgroundStrength;}
    if(HelpyImGuiTheme::SoftButton("Open backgrounds folder")){std::error_code ec;std::filesystem::create_directories(Folder(),ec);if(ec)Error=ec.message();else ShellExecuteW(nullptr,L"open",Folder().c_str(),nullptr,nullptr,SW_SHOWNORMAL);}
    ImGui::SameLine();if(HelpyImGuiTheme::SoftButton("Refresh pictures"))Refresh();
    if(!Error.empty())ImGui::TextWrapped("%s",Error.c_str());
    ImGui::TextDisabled("Local only. Up to 128 images, 20 MiB each; maximum decoded size 4096 x 4096.");
    ImGui::SeparatorText("Welcome splash");
    bool changed=HelpyImGuiTheme::Toggle("Include Dragonwilds logo",&theme.splashGameLogo);
    changed|=HelpyImGuiTheme::Toggle("Include platform logo",&theme.splashRuntimeLogo);
    changed|=HelpyImGuiTheme::Toggle("Rotate splash artwork",&theme.splashBackgrounds);
    ImGui::SetNextItemWidth(std::min(theme.X(260),ImGui::GetContentRegionAvail().x));
    ImGui::SliderFloat("Seconds per logo",&theme.splashLogoSeconds,2.f,30.f,"%.0f s");
    if(changed||ImGui::IsItemDeactivatedAfterEdit())HelpyImGuiTheme::SaveCurrent();
}
inline void TrimMemory(bool hidden)noexcept{
    for(auto* texture:Retired)texture->Release();
    std::vector<ID3D11ShaderResourceView*>().swap(Retired);
    std::set<std::string>().swap(Auxiliary);
    if(hidden&&!Worker.valid()){
        for(auto& [name,image]:Images)if(image.Texture)image.Texture->Release();
        std::map<std::string,Image>().swap(Images);
        std::vector<std::string>().swap(Files);
        Listed=false;
        return;
    }
    const auto active=Effective();
    for(auto it=Images.begin();it!=Images.end();){
        if(it->first!=active&&(!SettingsVisible||it->first!=Selection)){
            if(it->second.Texture)it->second.Texture->Release();
            it=Images.erase(it);
        }else ++it;
    }
}
inline void Shutdown(){
    HelpyImGuiTheme::PictureBackingActive=false;
    if(Worker.valid())Worker.get();
    for(auto& [name,image]:Images)if(image.Texture)image.Texture->Release();Images.clear();
    for(auto* texture:Retired)texture->Release();Retired.clear();Decode={};Upload={};Pending.clear();Failed.clear();
}
}
