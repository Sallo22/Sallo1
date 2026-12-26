#pragma once
#include "AimMath.hpp"
#include "Il2Cpp.hpp"
#include <vector>

namespace aero {
class Visuals {
    struct LightState { std::uint32_t handle;Color original,applied; };
    std::uint32_t camera_{},backupObject_{},backupCamera_{};
    std::vector<LightState> lights_;
    int scene_=-1,theme_=-1;
    double refreshed_=0;
    bool failed_=false;
    std::string status_;
    void restoreCamera(Runtime& runtime);
    void restoreLights(Runtime& runtime);
public:
    std::string update(Runtime& runtime,Object *camera,const Options& options,double now);
    void restore(Runtime& runtime) noexcept;
};
}
