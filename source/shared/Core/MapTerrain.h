#pragma once
#include "Core/MapProjection.h"
#include <optional>
#include <vector>
#include <array>
#include <algorithm>
#include <string>

namespace PS::MapTerrain {
using Json=nlohmann::json;
inline constexpr size_t Side=64,Count=Side*Side;
inline bool Valid(const MapProjection::Projection& map){
    return map.Valid()&&std::abs(map.Center.X)<=1e8&&std::abs(map.Center.Y)<=1e8
        &&map.HalfWidth<=1e6&&map.HalfHeight<=1e6&&map.MinZ>=-1e6&&map.MaxZ<=1e6;
}
struct Grid {
    MapProjection::Projection Map;
    std::vector<std::optional<double>> Heights;
    size_t Cursor=0;
    std::string Error;
    void Reset(const MapProjection::Projection& map){
        if(!Valid(map))throw std::runtime_error("Terrain view bounds are invalid");
        Map=map;Heights.assign(Count,{});Cursor=0;Error.clear();
    }
    bool Ready()const{return Valid(Map)&&Heights.size()==Count;}
    bool Complete()const{return Ready()&&Cursor==Count;}
    bool Covers(const MapProjection::Projection& other)const{
        if(!Ready()||!Valid(other)||Map.Right.X!=other.Right.X||Map.Right.Y!=other.Right.Y||Map.Up.X!=other.Up.X||Map.Up.Y!=other.Up.Y||Map.MinZ!=other.MinZ||Map.MaxZ!=other.MaxZ||std::abs(Map.HalfWidth-other.HalfWidth)>Map.HalfWidth*.01||std::abs(Map.HalfHeight-other.HalfHeight)>Map.HalfHeight*.01)return false;
        const auto uv=Map.ToUV(other.Center);return std::abs(uv.X-.5)<=.125&&std::abs(uv.Y-.5)<=.125;
    }
    template<class Query> bool Sample(Query&& query){
        if(!Ready()||Complete()||!Error.empty())return false;
        const auto index=Cursor;const auto point=Map.ToWorld({(index%Side+.5)/Side,(index/Side+.5)/Side});
        const auto z=query(point,Map.MaxZ,Map.MinZ);
        if(z&&(!std::isfinite(*z)||*z<Map.MinZ||*z>Map.MaxZ))throw std::runtime_error("Terrain sample is outside its survey column");
        Heights[index]=z;++Cursor;return true;
    }
    Json ToJson()const{
        if(!Ready())return Json::object();auto values=Json::array();
        for(const auto& z:Heights)values.push_back(z?Json(*z):Json(nullptr));
        return {{"Projection",Map.ToJson()},{"Side",Side},{"Sampled",Cursor},{"Heights",std::move(values)},{"Error",Error}};
    }
    static Grid From(const Json& value){
        Grid out;if(value.is_null()||(value.is_object()&&value.empty()))return out;
        if(!value.is_object()||value.value("Side",0)!=Side||!value.contains("Heights")||!value["Heights"].is_array()||value["Heights"].size()!=Count)
            throw std::runtime_error("Terrain survey data is invalid");
        out.Reset(MapProjection::Projection::From(value.value("Projection",Json::object())));
        const auto sampled=value.at("Sampled");if(!sampled.is_number_integer()||sampled.get<double>()<0||sampled.get<double>()>Count)throw std::runtime_error("Terrain sample count is invalid");out.Cursor=sampled.get<size_t>();
        out.Error=value.value("Error",std::string{});if(out.Error.size()>512)throw std::runtime_error("Terrain error is too long");
        for(size_t i=0;i<Count;++i){const auto& z=value["Heights"][i];if(z.is_null())continue;
            if(i>=out.Cursor||!z.is_number()||!std::isfinite(z.get<double>())||z.get<double>()<out.Map.MinZ||z.get<double>()>out.Map.MaxZ)throw std::runtime_error("Terrain height is invalid");out.Heights[i]=z.get<double>();}
        return out;
    }
    std::array<unsigned char,4> Color(size_t i)const{
        if(!Ready()||i>=Count||!Heights[i])return {0,0,0,0};
        const auto z=*Heights[i];const auto height=[&](size_t at){return Heights[at].value_or(z);};
        const double dx=(height(i%Side+1<Side?i+1:i)-height(i%Side?i-1:i))/(4*Map.HalfWidth/Side);
        const double dy=(height(i+Side<Count?i+Side:i)-height(i>=Side?i-Side:i))/(4*Map.HalfHeight/Side);
        const double shade=std::clamp((1+dx*.45-dy*.55)/std::sqrt(1+dx*dx+dy*dy),.25,1.15);
        const double elevation=std::clamp((z+10000)/40000,0.0,1.0);
        const auto channel=[&](double low,double high){return static_cast<unsigned char>(std::clamp((low+(high-low)*elevation)*shade,0.0,255.0));};
        return {channel(48,210),channel(92,205),channel(65,185),255};
    }
};
}
