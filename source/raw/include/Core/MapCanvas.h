#pragma once
#include "Core/MapProjection.h"
#include <algorithm>
#include <cmath>
#include <optional>

namespace RuneSchema::RegionBridge::MapCanvas {
using PS::MapProjection::Point;

// Native dragging clamps the view center in world centimetres before the
// canvas projects it. Include off-screen islands so they remain reachable.
struct PanBounds {
    Point Min,Max;
    bool Valid() const {
        return std::isfinite(Min.X) && std::isfinite(Min.Y) &&
               std::isfinite(Max.X) && std::isfinite(Max.Y) &&
               Min.X<Max.X && Min.Y<Max.Y;
    }
    void Include(PanBounds layer) {
        if(!layer.Valid())return;
        Min.X=std::min(Min.X,layer.Min.X);
        Min.Y=std::min(Min.Y,layer.Min.Y);
        Max.X=std::max(Max.X,layer.Max.X);
        Max.Y=std::max(Max.Y,layer.Max.Y);
    }
    bool operator==(const PanBounds& b) const {
        return Min.X==b.Min.X && Min.Y==b.Min.Y && Max.X==b.Max.X && Max.Y==b.Max.Y;
    }
    // Preserve changes another widget owner made while our panel was attached.
    void Restore(const PanBounds& original,const PanBounds& applied) {
        if(Min.X==applied.Min.X)Min.X=original.Min.X;
        if(Min.Y==applied.Min.Y)Min.Y=original.Min.Y;
        if(Max.X==applied.Max.X)Max.X=original.Max.X;
        if(Max.Y==applied.Max.Y)Max.Y=original.Max.Y;
    }
};

struct Tile {
    Point Min,Max;
    double Degrees;
    bool operator==(const Tile& b) const {
        return Min.X==b.Min.X && Min.Y==b.Min.Y && Max.X==b.Max.X && Max.Y==b.Max.Y && Degrees==b.Degrees;
    }
};

// On a north-up world map project the authored rectangle with the same
// native function as a pin. Reject edge-clamped or rotated samples. An
// off-screen corner must stay off-screen, never stretch to the viewport.
inline std::optional<Tile> NativeRectangle(Point lo,Point hi,Point origin,Point uv,
                                           Point topLeft,Point bottomRight) {
    if (!(lo.X<hi.X && lo.Y<hi.Y && topLeft.X<bottomRight.X && topLeft.Y<bottomRight.Y))
        return {};
    const auto axis=[](double min,double max,double at,double expected,double a,double b) {
        const auto projected=a+(at-min)/(max-min)*(b-a);
        return !(a==0. && b==1.) && std::isfinite(projected) && std::abs(projected-expected)<0.0001;
    };
    if (!axis(lo.X,hi.X,origin.X,uv.X,topLeft.X,bottomRight.X) ||
        !axis(lo.Y,hi.Y,origin.Y,uv.Y,topLeft.Y,bottomRight.Y)) return {};
    return Tile{topLeft,bottomRight,0.};
}

// Sample the active native view once per canvas. The two rows of the transform
// encode independent horizontal and vertical scales on a rectangular viewport.
struct View {
    Point Origin,UV,X,Y;
    static constexpr double Step=128.;
    std::optional<Tile> Project(Point lo,Point hi) const {
        const Point dx{(X.X-UV.X)/Step,(X.Y-UV.Y)/Step};
        const Point dy{(Y.X-UV.X)/Step,(Y.Y-UV.Y)/Step};
        const double sx=std::hypot(dx.X,dy.X),sy=std::hypot(dx.Y,dy.Y);
        if(!(sx>0 && sy>0 && dx.X*dy.Y-dy.X*dx.Y>0.999*sx*sy))return {};
        const double x=(lo.X+hi.X)*.5-Origin.X,y=(lo.Y+hi.Y)*.5-Origin.Y;
        const Point c{UV.X+x*dx.X+y*dy.X,UV.Y+x*dx.Y+y*dy.Y};
        const double w=(hi.X-lo.X)*.5,h=(hi.Y-lo.Y)*.5;
        if(!(w>0 && h>0 && std::isfinite(c.X) && std::isfinite(c.Y)))return {};
        const double rx=w*std::abs(dx.X)+h*std::abs(dy.X);
        const double ry=w*std::abs(dx.Y)+h*std::abs(dy.Y);
        if(c.X+rx<0 || c.Y+ry<0 || c.X-rx>1 || c.Y-ry>1)return {};
        return Tile{{c.X-w*sx,c.Y-h*sy},{c.X+w*sx,c.Y+h*sy},
                    std::atan2(dx.Y/sy,dx.X/sx)*180./3.141592653589793};
    }
};
}
