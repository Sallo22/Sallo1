#pragma once
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace aero {
struct Vec3 { float x{}, y{}, z{}; };
struct Bounds { Vec3 center, extents; };
struct Color { float r{},g{},b{},a{1}; };
inline Color skyColor(int theme) {
    constexpr Color colors[]={{0.08f,0.27f,0.38f,1},{0.20f,0.08f,0.32f,1},{0.50f,0.18f,0.09f,1}};
    return colors[std::clamp(theme,0,2)];
}
inline Color tintColor(Color original,int theme) {
    constexpr Color colors[]={{0.30f,0.85f,1,1},{0.75f,0.35f,1,1},{1,0.55f,0.25f,1}};
    const auto c=colors[std::clamp(theme,0,2)];
    return {original.r*(0.25f+0.75f*c.r),original.g*(0.25f+0.75f*c.g),original.b*(0.25f+0.75f*c.b),original.a};
}
struct Point { float x{}, y{}; };
inline constexpr float pi = 3.14159265358979323846f;
inline constexpr float degrees = 180.0f / pi;
inline bool finite(Vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
inline float length(Vec3 v) { return std::hypot(v.x,v.y,v.z); }
inline float wrap(float x) { return std::remainder(x,360.0f); }
inline std::optional<Vec3> lookAngles(Vec3 direction) {
    if (!finite(direction) || length(direction)<1e-5f) return std::nullopt;
    return Vec3{-std::atan2(direction.y,std::hypot(direction.x,direction.z))*degrees,
                std::atan2(direction.x,direction.z)*degrees,0};
}
inline Vec3 forward(Vec3 angles) {
    const float p=angles.x/degrees,y=angles.y/degrees;
    return {std::cos(p)*std::sin(y),-std::sin(p),std::cos(p)*std::cos(y)};
}
inline float angularDistance(Vec3 a, Vec3 b) {
    const float n=length(a)*length(b);
    if (!finite(a)||!finite(b)||!std::isfinite(n)||n<1e-8f) return std::numeric_limits<float>::infinity();
    return std::acos(std::clamp((a.x*b.x+a.y*b.y+a.z*b.z)/n,-1.0f,1.0f))*degrees;
}
inline Vec3 stepAngles(Vec3 current,Vec3 desired,float speed,float dt,float minPitch,float maxPitch) {
    if (!finite(current)||!finite(desired)||!std::isfinite(dt)||dt<=0||
        !std::isfinite(speed)||speed<=0||!std::isfinite(minPitch)||!std::isfinite(maxPitch)||minPitch>maxPitch)
        return current;
    desired.x=std::clamp(desired.x,minPitch,maxPitch);
    const float dx=wrap(desired.x-current.x),dy=wrap(desired.y-current.y);
    const float distance=std::hypot(dx,dy),limit=speed*std::min(dt,0.05f);
    const float scale=distance>limit ? limit/distance : 1;
    return {std::clamp(current.x+dx*scale,minPitch,maxPitch),wrap(current.y+dy*scale),0};
}
inline std::optional<Point> viewportPoint(Vec3 p,float pixelWidth,float pixelHeight,float width,float height) {
    if (!finite(p)||p.z<=0.05f||!std::isfinite(pixelWidth)||!std::isfinite(pixelHeight)||
        pixelWidth<=0||pixelHeight<=0||width<=0||height<=0) return std::nullopt;
    Point out{p.x/pixelWidth*width,(1-p.y/pixelHeight)*height};
    if (!std::isfinite(out.x)||!std::isfinite(out.y)||std::abs(out.x)>width*8||std::abs(out.y)>height*8)
        return std::nullopt;
    return out;
}
struct Options {
    bool esp=false,names=true,health=true,skeleton=false,lines=false,allies=false,aim=false,sky=false,lights=false;
    int theme=0;
    float coneDegrees=12,speedDegrees=180,maxDistance=250;
};
inline bool candidate(bool mine,bool ally,int health,float distance,float angle,const Options& options) {
    return !mine&&!ally&&health>0&&std::isfinite(distance)&&distance>=0&&distance<=options.maxDistance&&
           std::isfinite(angle)&&angle<=options.coneDegrees;
}
}
