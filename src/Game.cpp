#include "Game.hpp"
#include <algorithm>
#include <limits>

namespace aero {
namespace {
class Root {
    Runtime& runtime_;
    std::uint32_t handle_;
public:
    Root(Runtime& runtime,Object *object):runtime_(runtime),handle_(runtime.root(object)) {}
    ~Root() { runtime_.release(handle_); }
    Root(const Root&)=delete;
    Root& operator=(const Root&)=delete;
    Object *get() const { return runtime_.target(handle_); }
};
}
bool Game::initialize(void *imageHandle) {
    clear();
    ready_=runtime_.initialize(imageHandle,diagnostic_);
    if (ready_) diagnostic_="Bindings verified at runtime; waiting for a match";
    return ready_;
}
void Game::clear() {
    visuals_.restore(runtime_);
    for (auto handle:players_) runtime_.release(handle);
    players_.clear();refreshed_=0;previous_=0;aimBlocked_=false;
}
void Game::refresh(double now) {
    Root type(runtime_,runtime_.playerTypeObject());
    void *arguments[]={type.get()};
    Root array(runtime_,runtime_.invoke("findObjects",nullptr,arguments));
    const auto count=runtime_.arrayLength(array.get());
    if (count>128) throw std::runtime_error("Player array exceeds 128 entries");
    std::vector<std::uint32_t> next;
    try {
        for (std::size_t i=0;i<count;++i) {
            std::int32_t index=static_cast<std::int32_t>(i);void *args[]={&index};
            Object *player=runtime_.invoke("arrayItem",array.get(),args);
            if (runtime_.alive(player)) next.push_back(runtime_.root(player));
        }
    } catch (...) {
        for (auto handle:next) runtime_.release(handle);
        throw;
    }
    for (auto handle:players_) runtime_.release(handle);
    players_=std::move(next);refreshed_=now;
}
Vec3 Game::position(Object *transform) {
    if (!runtime_.alive(transform)) throw std::runtime_error("Transform was destroyed");
    const auto p=runtime_.value<Vec3>(runtime_.invoke("position",transform));
    if (!finite(p)) throw std::runtime_error("Invalid world position");
    return p;
}
void Game::box(PlayerDraw& out,Object *player,Object *camera,float pw,float ph,float width,float height) {
    Object *collider=runtime_.field("collider",player);
    if (!runtime_.alive(collider)) return;
    const auto bounds=runtime_.value<Bounds>(runtime_.invoke("bounds",collider));
    if (!finite(bounds.center)||!finite(bounds.extents)||bounds.extents.x<=0||bounds.extents.y<=0||bounds.extents.z<=0) return;
    Point lo{std::numeric_limits<float>::max(),std::numeric_limits<float>::max()};
    Point hi{-lo.x,-lo.y};
    for (int i=0;i<8;++i) {
        Vec3 corner{bounds.center.x+(i&1 ? bounds.extents.x : -bounds.extents.x),
                    bounds.center.y+(i&2 ? bounds.extents.y : -bounds.extents.y),
                    bounds.center.z+(i&4 ? bounds.extents.z : -bounds.extents.z)};
        void *args[]={&corner};
        const auto screen=viewportPoint(runtime_.value<Vec3>(runtime_.invoke("project",camera,args)),pw,ph,width,height);
        if (!screen) return;
        lo.x=std::min(lo.x,screen->x);lo.y=std::min(lo.y,screen->y);
        hi.x=std::max(hi.x,screen->x);hi.y=std::max(hi.y,screen->y);
    }
    if (hi.x<0||hi.y<0||lo.x>width||lo.y>height||hi.x-lo.x<1||hi.y-lo.y<1) return;
    out.topLeft=lo;out.bottomRight=hi;out.hasBox=true;
}
Frame Game::tick(double now,float width,float height,const Options& options,bool aimHeld) {
    Frame frame;frame.aimBlocked=aimBlocked_;
    if (!ready_) { frame.status=diagnostic_;return frame; }
    if (!options.esp&&!options.aim&&!options.sky&&!options.lights) {
        visuals_.restore(runtime_);frame.status="Готово; функции выключены";return frame;
    }
    try {
        if (!std::isfinite(now)||width<=0||height<=0) throw std::runtime_error("Invalid frame dimensions or timestamp");
        const float dt=previous_>0 ? static_cast<float>(std::clamp(now-previous_,0.0,0.05)) : 0;
        previous_=now;
        Root camera(runtime_,runtime_.invoke("camera"));
        if (!runtime_.alive(camera.get())) { frame.status="Ожидание игровой камеры";return frame; }
        const auto visualStatus=visuals_.update(runtime_,camera.get(),options,now);
        if (!options.esp&&!options.aim) { frame.status=visualStatus;return frame; }
        if (refreshed_==0||now-refreshed_>=0.35) refresh(now);
        frame.playerCount=static_cast<int>(players_.size());
        const auto pw=runtime_.value<std::int32_t>(runtime_.invoke("screenWidth"));
        const auto ph=runtime_.value<std::int32_t>(runtime_.invoke("screenHeight"));
        if (pw<=0||ph<=0) throw std::runtime_error("Unity reported invalid screen dimensions");
        const auto cameraTransform=runtime_.invoke("transform",camera.get());
        const auto origin=position(cameraTransform);
        const auto viewForward=runtime_.value<Vec3>(runtime_.invoke("forward",cameraTransform));
        const float fov=runtime_.value<float>(runtime_.invoke("cameraFov",camera.get()));
        if (std::isfinite(fov)&&fov>1&&fov<179)
            frame.circleRadius=std::tan(options.coneDegrees/degrees)/std::tan(fov/(2*degrees))*height/2;
        Object *local=nullptr;
        bool ambiguousLocal=false;
        std::uint8_t localTeam=0;
        int localHealth=0;
        for (auto handle:players_) {
            try {
                auto *player=runtime_.target(handle);
                if (!runtime_.alive(player)) continue;
                auto *view=runtime_.invoke("playerView",player);
                if (!view||!runtime_.value<bool>(runtime_.invoke("viewMine",view))) continue;
                const int health=runtime_.value<std::int32_t>(runtime_.invoke("playerHealth",player));
                if (health<=0) continue;
                if (local) { ambiguousLocal=true;continue; }
                local=player;localHealth=health;
                localTeam=runtime_.value<std::uint8_t>(runtime_.invoke("playerTeam",player));
            } catch (const std::exception& exception) { diagnostic_=exception.what(); }
        }
        if (ambiguousLocal) { frame.status="Найдено несколько локальных игроков; наведение остановлено";return frame; }
        if (!local) { frame.status="Ожидание живого локального игрока";return frame; }
        float best=options.coneDegrees;
        Vec3 bestWorld{};
        std::optional<std::size_t> bestDraw;
        for (auto handle:players_) {
            try {
                auto *player=runtime_.target(handle);
                if (!runtime_.alive(player)||player==local) continue;
                auto *view=runtime_.invoke("playerView",player);
                if (!view||runtime_.value<bool>(runtime_.invoke("viewMine",view))) continue;
                const int health=runtime_.value<std::int32_t>(runtime_.invoke("playerHealth",player));
                if (health<=0||health>100000) continue;
                const auto team=runtime_.value<std::uint8_t>(runtime_.invoke("playerTeam",player));
                const bool ally=team==localTeam;
                if (ally&&!options.allies) continue;
                Object *biped=runtime_.invoke("playerBiped",player);
                if (!runtime_.alive(biped)) continue;
                Object *head=runtime_.field("bone_Head",biped);
                auto world=position(head);const auto direction=world-origin;
                const float distance=length(direction);
                if (!std::isfinite(distance)||distance>options.maxDistance) continue;
                void *args[]={&world};
                const auto headPoint=viewportPoint(runtime_.value<Vec3>(runtime_.invoke("project",camera.get(),args)),pw,ph,width,height);
                if (!headPoint) continue;
                PlayerDraw draw;draw.head=*headPoint;draw.health=health;draw.ally=ally;draw.distance=distance;
                draw.maxHealth=runtime_.value<std::int32_t>(runtime_.invoke("playerMaxHealth",player));
                if (options.names) draw.name=runtime_.string(runtime_.invoke("nickname",runtime_.invoke("viewOwner",view)));
                if (options.esp) {
                    box(draw,player,camera.get(),pw,ph,width,height);
                    if (options.skeleton) for (std::size_t bone=0;bone<boneCount;++bone) {
                        auto *transform=runtime_.field(("bone_"+std::string(target::bones[bone])).c_str(),biped);
                        if (!runtime_.alive(transform)) continue;
                        auto point=position(transform);void *boneArgs[]={&point};
                        draw.bones[bone]=viewportPoint(runtime_.value<Vec3>(runtime_.invoke("project",camera.get(),boneArgs)),pw,ph,width,height);
                    }
                }
                const float angle=angularDistance(viewForward,direction);
                if (candidate(false,ally,health,distance,angle,options)&&angle<=best) {
                    best=angle;bestWorld=world;bestDraw=frame.players.size();
                }
                frame.players.push_back(std::move(draw));
            } catch (const std::exception& exception) { ++frame.skipped;diagnostic_=exception.what(); }
        }
        if (bestDraw) frame.players[*bestDraw].selected=options.aim;
        if (options.aim&&aimHeld&&!aimBlocked_&&localHealth>0&&bestDraw&&dt>0) {
            try {
                Object *aim=runtime_.invoke("playerAim",local);
                if (!runtime_.alive(aim)) throw std::runtime_error("Aim controller is unavailable");
                const float minInput=runtime_.value<float>(runtime_.field("minimumPitchInput",aim));
                const float maxInput=runtime_.value<float>(runtime_.field("maximumPitchInput",aim));
                if (!std::isfinite(minInput)||!std::isfinite(maxInput)||minInput>maxInput||minInput< -180||maxInput>180)
                    throw std::runtime_error("Invalid game pitch limits");
                const auto current=runtime_.value<Vec3>(runtime_.invoke("aimAngles",aim));
                const auto desired=lookAngles(bestWorld-origin);
                if (!desired||!finite(current)) throw std::runtime_error("Invalid aim angles");
                auto next=stepAngles(current,*desired,options.speedDegrees,dt,-maxInput,-minInput);
                if (!finite(next)) throw std::runtime_error("Invalid smoothed aim angles");
                void *args[]={&next};runtime_.invoke("setAimAngles",aim,args);
            } catch (const std::exception& exception) {
                aimBlocked_=true;diagnostic_=std::string("Aim disabled: ")+exception.what();
            }
        }
        frame.aimBlocked=aimBlocked_;
        frame.status=aimBlocked_ ? diagnostic_ : "Игроков: "+std::to_string(frame.players.size())+"; пропущено: "+std::to_string(frame.skipped);
        if (!visualStatus.empty()) frame.status+="; "+visualStatus;
        return frame;
    } catch (const std::exception& exception) {
        diagnostic_=exception.what();frame.players.clear();frame.status=diagnostic_;return frame;
    }
}
}
