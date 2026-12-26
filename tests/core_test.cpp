#include "AimMath.hpp"
#include "Game.hpp"
#include <cassert>
#include <iostream>
#include <limits>

using namespace aero;
static bool near(float a,float b,float e=0.01f) { return std::abs(a-b)<e; }
int main() {
    int cases=0;
    for (int pitch=-80;pitch<=80;pitch+=10) for (int yaw=-180;yaw<180;yaw+=10) {
        const Vec3 angles{static_cast<float>(pitch),static_cast<float>(yaw),0};
        auto roundtrip=lookAngles(forward(angles));
        assert(roundtrip&&near(roundtrip->x,angles.x)&&near(wrap(roundtrip->y-angles.y),0));
        ++cases;
    }
    assert(!lookAngles({0,0,0}));
    assert(!lookAngles({std::numeric_limits<float>::quiet_NaN(),0,1}));
    auto seam=stepAngles({0,179,0},{0,-179,0},20,0.05f,-85,85);
    assert(near(wrap(seam.y-179),1));
    auto step=stepAngles({0,0,0},{20,20,0},100,0.01f,-85,85);
    assert(near(std::hypot(step.x,step.y),1));
    auto clamp=stepAngles({0,0,0},{-90,0,0},10000,0.05f,-70,70);
    assert(near(clamp.x,-70));
    auto invalid=stepAngles({1,2,0},{40,50,0},180,1,-1,-10);
    assert(near(invalid.x,1)&&near(invalid.y,2));
    auto center=viewportPoint({960,540,1},1920,1080,844,390);
    assert(center&&near(center->x,422)&&near(center->y,195));
    assert(!viewportPoint({0,0,-1},1920,1080,844,390));
    assert(!viewportPoint({0,0,1},0,1080,844,390));
    assert(!viewportPoint({1e20f,0,1},1920,1080,844,390));
    Options options;
    assert(candidate(false,false,100,20,5,options));
    assert(!candidate(true,false,100,20,5,options));
    assert(!candidate(false,true,100,20,5,options));
    assert(!candidate(false,false,0,20,5,options));
    assert(!candidate(false,false,100,500,5,options));
    assert(!candidate(false,false,100,20,90,options));
    assert(!candidate(false,false,100,20,std::numeric_limits<float>::quiet_NaN(),options));
    const auto sky=skyColor(1),light=tintColor({1,1,1,1},1);
    assert(sky.b>sky.r&&sky.r>sky.g);
    assert(light.b>light.r&&light.r>light.g&&near(light.a,1));
    assert(near(skyColor(-1).r,skyColor(0).r)&&near(skyColor(99).r,skyColor(2).r));
    Game game;
    assert(!game.initialize(nullptr));
    auto frame=game.tick(1,844,390,options,true);
    assert(frame.players.empty()&&frame.status.find("not loaded")!=std::string::npos);
    game.clear();
    std::cout << "PASS: " << cases << " angle round trips; seam, rate, pitch, projection, target filtering, uninitialized runtime\n";
}
