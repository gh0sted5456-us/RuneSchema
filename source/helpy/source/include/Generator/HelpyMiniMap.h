#pragma once
#include "Generator/HelpyFeatureSettings.h"
#include "Generator/HelpyCoordinates.h"
#include "Generator/HelpyImGuiTheme.h"
#include "Generator/MapPanel.h"
#include "Core/MapPresentationCache.h"
#include "Core/ProcessExitFuture.h"
#include <cstring>

namespace PS::HelpyMiniMap {
using Json=nlohmann::json;using Clock=std::chrono::steady_clock;
struct Loaded {Json Reference;std::string Pixels,Error;uint64_t Revision=0;};
inline ProcessExitFuture<Loaded> Worker;inline uint64_t LoadedRevision=~uint64_t{};inline ImTextureData* Texture=nullptr;inline std::vector<ImTextureData*> Retired;
inline MapProjection::Projection Projection;inline std::string Status;
inline void Retire(){if(Texture){Texture->SetStatus(ImTextureStatus_WantDestroy);Retired.push_back(Texture);Texture=nullptr;}}
inline void Reap(){for(auto it=Retired.begin();it!=Retired.end();){auto* texture=*it;if(!texture){it=Retired.erase(it);continue;}if(texture->Status==ImTextureStatus_WantDestroy&&texture->BackendUserData==nullptr)texture->SetStatus(ImTextureStatus_Destroyed);if(texture->Status!=ImTextureStatus_Destroyed){++it;continue;}ImGui::UnregisterUserTexture(texture);IM_DELETE(texture);it=Retired.erase(it);}}
inline void Poll(bool enabled){
    Reap();
    if(Texture&&Texture->Status==ImTextureStatus_OK&&Texture->Pixels)Texture->DestroyPixels();
    if(Worker.valid()&&Worker.wait_for(std::chrono::seconds(0))==std::future_status::ready){auto result=Worker.get();Status=result.Error;
        if(enabled&&result.Revision==MapPresentationCache::Revision.load()&&!result.Pixels.empty()){uint32_t width{},height{};std::memcpy(&width,result.Pixels.data()+4,4);std::memcpy(&height,result.Pixels.data()+8,4);Retire();Texture=IM_NEW(ImTextureData)();Texture->Create(ImTextureFormat_RGBA32,width,height);std::memcpy(Texture->GetPixels(),result.Pixels.data()+16,result.Pixels.size()-16);Texture->UseColors=true;Texture->RefCount=1;Texture->SetStatus(ImTextureStatus_WantCreate);ImGui::RegisterUserTexture(Texture);Projection=MapProjection::Projection::From(result.Reference.at("Projection"));}
    }
    if(!enabled){Retire();LoadedRevision=~uint64_t{};return;}
    MapPanel::SyncRegistered();
    const auto revision=MapPresentationCache::Revision.load();if(!Worker.valid()&&LoadedRevision!=revision){LoadedRevision=revision;const auto cache=HostServices::CacheDirectory()/"item-icons";
        Worker=std::async(std::launch::async,[cache,revision]{SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);Loaded result;result.Revision=revision;try{result.Reference=MapPresentationCache::Reference(cache);if(result.Reference.empty())result.Error="Download or import the world-map cache to enable the minimap.";else result.Pixels=MapPresentationCache::Bytes(cache,result.Reference);}catch(const std::exception& error){result.Error=error.what();}return result;});
    }
}
inline bool IncludeArea(const MapAreas::Area& area,bool follow,MapProjection::Point player){
    return MapAreas::SameWorld(area.World,MapAreas::DefaultWorld)
        && (area.Overview||(follow&&area.Contains(player)));
}
inline void Draw(const HelpyImGuiTheme::Theme& theme,ImVec2 viewport,ImVec2 origin={}){
    if(!HelpyFeatureSettings::Hud.Minimap||!HelpyCoordinates::HasPosition)return;
    const auto box=HelpyHudLayout::Map(viewport.x,viewport.y,HelpyFeatureSettings::Hud);const ImVec2 a{box.X-origin.x,box.Y-origin.y},b{a.x+box.W,a.y+box.H};auto* draw=ImGui::GetForegroundDrawList();auto background=theme.panelAlt;background.w=.94f;draw->AddRectFilled(a,b,ImGui::GetColorU32(background),theme.X(6));
    if(Texture&&Texture->Status==ImTextureStatus_OK&&Projection.Valid()){
        const auto position=HelpyCoordinates::Motion.At(HelpyCoordinates::Seconds());const auto center=Projection.ToUV({position.X,position.Y});const auto& settings=HelpyFeatureSettings::Hud;
        const double focusX=settings.FollowPlayer?center.X:settings.MapFocus.X,focusY=settings.FollowPlayer?center.Y:settings.MapFocus.Y;
        double minUvX=0.0,minUvY=0.0,maxUvX=1.0,maxUvY=1.0;
        for(const auto& area:MapAtlas::Registered){
            if(!IncludeArea(area,settings.FollowPlayer,{position.X,position.Y}))continue;
            const auto ib=MapAtlas::ImageBounds(area);
            const auto uv0=Projection.ToUV({ib.Min.X,ib.Max.Y});
            const auto uv1=Projection.ToUV({ib.Max.X,ib.Min.Y});
            minUvX=std::min({minUvX,uv0.X,uv1.X});minUvY=std::min({minUvY,uv0.Y,uv1.Y});
            maxUvX=std::max({maxUvX,uv0.X,uv1.X});maxUvY=std::max({maxUvY,uv0.Y,uv1.Y});
        }
        const double half=.5/settings.MapZoom;
        const double span=2.0*half;
        const double u=(maxUvX-minUvX<=span)?((minUvX+maxUvX-span)*.5):std::clamp(focusX-half,minUvX,maxUvX-span);
        const double v=(maxUvY-minUvY<=span)?((minUvY+maxUvY-span)*.5):std::clamp(focusY-half,minUvY,maxUvY-span);
        const auto uvToMinimap=[&](double ux,double uy)->ImVec2{
            return {a.x+float((ux-u)/span)*box.W,a.y+float((uy-v)/span)*box.H};
        };
        draw->PushClipRect(a,b,true);
        draw->AddImage(Texture->GetTexRef(),uvToMinimap(0.0,0.0),uvToMinimap(1.0,1.0),{0.f,0.f},{1.f,1.f});
        std::vector<size_t> order;
        order.reserve(MapAtlas::Registered.size());
        for(size_t i=0;i<MapAtlas::Registered.size();++i){
            if(IncludeArea(MapAtlas::Registered[i],settings.FollowPlayer,{position.X,position.Y}))
                order.push_back(i);
        }
        std::sort(order.begin(),order.end(),[](size_t lhs,size_t rhs){
            const auto& la=MapAtlas::Registered[lhs];
            const auto& ra=MapAtlas::Registered[rhs];
            const int32_t oa=la.ActiveLayer()?la.ActiveLayer()->Order:0;
            const int32_t ob=ra.ActiveLayer()?ra.ActiveLayer()->Order:0;
            return oa!=ob?oa<ob:la.Key()<ra.Key();
        });
        for(const size_t idx:order){
            const auto& area=MapAtlas::Registered[idx];
            const auto file=MapPanel::CookedLayerFile(area);
            auto img=MapPanel::LiveLayerImage(file);
            if(!img.GetTexID())img=MapPanel::AreaImage(area);
            if(!img.GetTexID())continue;
            const auto ib=MapAtlas::ImageBounds(area);
            const auto uvtl=Projection.ToUV(ib.Min);
            const auto uvbr=Projection.ToUV(ib.Max);
            draw->AddImage(img,uvToMinimap(uvtl.X,uvtl.Y),uvToMinimap(uvbr.X,uvbr.Y),{0.f,0.f},{1.f,1.f});
        }
        if(center.X>=u&&center.X<=u+2*half&&center.Y>=v&&center.Y<=v+2*half){const ImVec2 at{a.x+float((center.X-u)/(2*half))*box.W,a.y+float((center.Y-v)/(2*half))*box.H};const double yaw=position.Yaw*3.141592653589793/180;const float dx=float(std::cos(yaw)*Projection.Right.X+std::sin(yaw)*Projection.Right.Y),dy=-float(std::cos(yaw)*Projection.Up.X+std::sin(yaw)*Projection.Up.Y);draw->AddCircleFilled(at,theme.X(7),IM_COL32(0,0,0,230));draw->AddTriangleFilled({at.x+dx*theme.X(11),at.y+dy*theme.Y(11)},{at.x-dx*theme.X(6)-dy*theme.X(5),at.y-dy*theme.Y(6)+dx*theme.Y(5)},{at.x-dx*theme.X(6)+dy*theme.X(5),at.y-dy*theme.Y(6)-dx*theme.Y(5)},ImGui::GetColorU32(theme.accent));}
        draw->AddText({a.x+8,a.y+6},IM_COL32(255,255,255,255),"N");draw->PopClipRect();
    }else {draw->PushClipRect(a,b,true);draw->AddText({a.x+12,a.y+12},ImGui::GetColorU32(theme.text),"Preparing minimap...");draw->PopClipRect();}
    draw->AddRect(a,b,ImGui::GetColorU32(theme.accent),theme.X(6),0,theme.X(1.5f));
}
inline void Shutdown(){if(Worker.valid())try{Worker.get();}catch(...){}if(Texture){ImGui::UnregisterUserTexture(Texture);IM_DELETE(Texture);Texture=nullptr;}for(auto* texture:Retired){ImGui::UnregisterUserTexture(texture);IM_DELETE(texture);}Retired.clear();LoadedRevision=~uint64_t{};}
}
