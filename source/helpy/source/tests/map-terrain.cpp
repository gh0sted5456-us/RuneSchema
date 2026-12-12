#include "Core/MapTerrain.h"
#include <cassert>
#include <limits>
int main(){
    using namespace PS::MapTerrain;using PS::MapProjection::Point;
    const PS::MapProjection::Projection map{{1000,2000},{1,0},{0,-1},3200,3200,-5000,5000};
    Grid grid;grid.Reset(map);size_t calls=0;
    for(int i=0;i<4;++i)assert(grid.Sample([&](Point point,double top,double bottom)->std::optional<double>{++calls;assert(map.Contains(point)&&top==5000&&bottom==-5000);return calls==2?std::nullopt:std::optional<double>(point.X*.1);}));
    assert(calls==4&&grid.Cursor==4&&!grid.Complete()&&grid.Color(1)[3]==0&&grid.Color(0)[3]==255);
    assert(grid.Covers(map));auto moved=map;moved.Center.X+=100;assert(grid.Covers(moved));moved.Center.X+=2000;assert(!grid.Covers(moved));
    moved=map;moved.HalfWidth*=2;assert(!grid.Covers(moved));moved=map;moved.MinZ-=1;assert(!grid.Covers(moved));
    auto copy=Grid::From(grid.ToJson());assert(copy.ToJson()==grid.ToJson());
    while(grid.Sample([](Point,double,double)->std::optional<double>{return 100;})){}
    assert(grid.Complete()&&grid.Cursor==Count&&!grid.Sample([](Point,double,double)->std::optional<double>{assert(false);return 0;}));
    auto reject=[](auto fn){bool bad=false;try{fn();}catch(...){bad=true;}assert(bad);};
    auto invalid=map;invalid.Center.X=1e99;reject([&]{Grid bad;bad.Reset(invalid);});
    auto data=copy.ToJson();data["Heights"][0]=1e99;reject([&]{Grid::From(data);});
    data=copy.ToJson();data["Heights"][Count-1]=0;reject([&]{Grid::From(data);});
    data=copy.ToJson();data["Sampled"]=-1;reject([&]{Grid::From(data);});
    data=copy.ToJson();data["Side"]=100000;reject([&]{Grid::From(data);});
    grid.Reset(map);reject([&]{grid.Sample([](Point,double,double)->std::optional<double>{return std::numeric_limits<double>::quiet_NaN();});});assert(grid.Cursor==0);
    grid.Error="Native trace contract changed";assert(!grid.Sample([](Point,double,double)->std::optional<double>{assert(false);return 0;}));
    assert(!Grid::From(Json::object()).Ready());
}
