#pragma once
#include "AimMath.hpp"
#include "Il2Cpp.hpp"
#include "Visuals.hpp"
#include <array>
#include <string>
#include <vector>

namespace aero {
inline constexpr std::size_t boneCount=sizeof(target::bones)/sizeof(target::bones[0]);
struct PlayerDraw {
    Point topLeft{},bottomRight{},head{};
    bool hasBox=false,ally=false,selected=false;
    int health=0,maxHealth=0;
    float distance=0;
    std::string name;
    std::array<std::optional<Point>,boneCount> bones{};
};
struct Frame {
    std::vector<PlayerDraw> players;
    float circleRadius=0;
    int playerCount=0,skipped=0;
    bool aimBlocked=false;
    std::string status;
};
class Game {
public:
    bool initialize(void *imageHandle);
    bool ready() const { return ready_; }
    Frame tick(double now,float width,float height,const Options& options,bool aimHeld);
    void clear();
    const std::string& diagnostic() const { return diagnostic_; }
private:
    Runtime runtime_;
    Visuals visuals_;
    std::vector<std::uint32_t> players_;
    double refreshed_=0,previous_=0;
    bool ready_=false,aimBlocked_=false;
    std::string diagnostic_;
    void refresh(double now);
    Vec3 position(Object *transform);
    void box(PlayerDraw& output,Object *player,Object *camera,float pw,float ph,float width,float height);
};
}
