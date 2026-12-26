#include "Visuals.hpp"

namespace aero {
namespace {
struct Root {
    Runtime& runtime;std::uint32_t handle;
    Root(Runtime& r,Object *object):runtime(r),handle(r.root(object)) {}
    ~Root() { runtime.release(handle); }
    Object *get() const { return runtime.target(handle); }
};
bool equal(Color a,Color b) {
    return std::abs(a.r-b.r)<0.0001f&&std::abs(a.g-b.g)<0.0001f&&std::abs(a.b-b.b)<0.0001f&&std::abs(a.a-b.a)<0.0001f;
}
}
void Visuals::restoreCamera(Runtime& r) {
    auto *camera=r.target(camera_),*backup=r.target(backupCamera_),*object=r.target(backupObject_);
    try {
        if (r.alive(camera)&&r.alive(backup)) {
            float fov=r.value<float>(r.invoke("cameraFov",camera));
            void *args[]={backup};r.invoke("cameraCopy",camera,args);
            void *fovArgs[]={&fov};r.invoke("cameraSetFov",camera,fovArgs);
        }
        if (r.alive(object)) { void *args[]={object};r.invoke("destroy",nullptr,args); }
    } catch (const std::exception& e) { status_=e.what(); }
    r.release(camera_);r.release(backupCamera_);r.release(backupObject_);
    camera_=backupCamera_=backupObject_=0;
}
void Visuals::restoreLights(Runtime& r) {
    for (const auto& state:lights_) {
        try {
            auto *light=r.target(state.handle);
            if (r.alive(light)&&equal(r.value<Color>(r.invoke("lightColor",light)),state.applied)) {
                auto color=state.original;void *args[]={&color};r.invoke("lightSetColor",light,args);
            }
        } catch (const std::exception& e) { status_=e.what(); }
        r.release(state.handle);
    }
    lights_.clear();refreshed_=0;
}
void Visuals::restore(Runtime& r) noexcept {
    if (camera_||backupCamera_||backupObject_) restoreCamera(r);
    if (!lights_.empty()) restoreLights(r);
    failed_=false;scene_=-1;theme_=-1;
}
std::string Visuals::update(Runtime& r,Object *camera,const Options& options,double now) {
    if (failed_) return status_;
    try {
        const auto scene=r.value<std::int32_t>(r.invoke("scene"));
        if (scene_!=scene) { restore(r);scene_=scene; }
        if (camera_&&(!options.sky||r.target(camera_)!=camera)) restoreCamera(r);
        if (!options.lights&&!lights_.empty()) restoreLights(r);
        if (options.sky&&r.alive(camera)) {
            if (!camera_) {
                Root object(r,r.api.object_new(r.findClass("UnityEngine.GameObject")));
                Root name(r,r.api.string_new("AeroCameraBackup"));
                void *ctor[]={name.get()};r.invoke("objectCtor",object.get(),ctor);
                backupObject_=r.root(object.get());
                bool active=false;void *inactive[]={&active};r.invoke("objectActive",object.get(),inactive);
                Root type(r,r.typeObject("UnityEngine.Camera"));
                void *add[]={type.get()};Root backup(r,r.invoke("objectAddComponent",object.get(),add));
                void *copy[]={camera};r.invoke("cameraCopy",backup.get(),copy);
                backupCamera_=r.root(backup.get());camera_=r.root(camera);
                void *persist[]={object.get()};r.invoke("persist",nullptr,persist);
            }
            auto color=skyColor(options.theme);void *colorArgs[]={&color};r.invoke("cameraSetBackground",camera,colorArgs);
            auto flags=r.value<std::int32_t>(r.literal("solidFlags"));
            void *flagArgs[]={&flags};r.invoke("cameraSetFlags",camera,flagArgs);
        }
        if (options.lights&&(refreshed_==0||now-refreshed_>=0.75||theme_!=options.theme)) {
            restoreLights(r);
            Root type(r,r.typeObject("UnityEngine.Light"));void *args[]={type.get()};
            Root array(r,r.invoke("findObjects",nullptr,args));
            const auto count=r.arrayLength(array.get());
            if (count>512) throw std::runtime_error("Light array exceeds 512 entries");
            for (std::uint32_t i=0;i<count;++i) {
                std::int32_t index=static_cast<std::int32_t>(i);void *item[]={&index};
                auto *light=r.invoke("arrayItem",array.get(),item);
                if (!r.alive(light)) continue;
                const auto original=r.value<Color>(r.invoke("lightColor",light));
                auto applied=tintColor(original,options.theme);
                const auto handle=r.root(light);
                lights_.push_back({handle,original,applied});
                void *color[]={&applied};r.invoke("lightSetColor",light,color);
            }
            refreshed_=now;theme_=options.theme;
        }
        status_=options.sky ? "Небо: цветной фон" : "";
        if (options.lights) status_+=(status_.empty()?"":"; ")+std::string("источников света: ")+std::to_string(lights_.size());
        return status_;
    } catch (const std::exception& e) {
        const std::string failure=e.what();restore(r);failed_=true;status_="Визуал остановлен: "+failure;return status_;
    }
}
}
