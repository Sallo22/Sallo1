#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>
#include "Target.generated.hpp"

namespace aero {
struct Object; struct Class; struct Method; struct Field; struct Type;
struct Image; struct Assembly; struct Domain; struct Thread;

struct Api {
#define AERO_API(ret,name,args) ret (*name) args = nullptr;
#include "RuntimeApi.inc"
#undef AERO_API
    bool load(void *imageHandle,std::string& error);
};

class Runtime {
public:
    Api api;
    bool initialize(void *imageHandle,std::string& error);
    Class *findClass(const std::string& fullName);
    Object *invoke(const char *key,Object *object=nullptr,void **arguments=nullptr);
    Object *field(const char *key,Object *object);
    Object *literal(const char *key);
    Object *typeObject(const std::string& fullName);
    bool alive(Object *object);
    std::string string(Object *object);
    std::string typeName(const Type *type);
    Object *playerTypeObject();
    template<class T> T value(Object *object) {
        if (!object) throw std::runtime_error("Null boxed return value");
        auto *klass=api.object_get_class(object);
        std::uint32_t alignment=0;
        if (!klass||!api.class_is_valuetype(klass)||api.class_value_size(klass,&alignment)!=static_cast<int>(sizeof(T)))
            throw std::runtime_error("Unexpected managed value size");
        void *data=api.object_unbox(object);
        if (!data) throw std::runtime_error("Managed value cannot be unboxed");
        T out{};std::memcpy(&out,data,sizeof(T));return out;
    }
    std::uint32_t root(Object *object) {
        if (!object) return 0;
        const auto handle=api.gchandle_new(object,false);
        if (!handle) throw std::runtime_error("Cannot create a managed GC handle");
        return handle;
    }
    Object *target(std::uint32_t handle) { return handle ? api.gchandle_get_target(handle) : nullptr; }
    void release(std::uint32_t handle) { if (handle) api.gchandle_free(handle); }
    std::size_t arrayLength(Object *array) {
        if (!array||!api.class_is_assignable_from(findClass("System.Array"),api.object_get_class(array)))
            throw std::runtime_error("Unexpected managed array object");
        return api.array_length(array);
    }
private:
    std::map<std::string,Class*> classes_;
    std::map<std::string,const Method*> methods_;
    std::map<std::string,Class*> owners_;
    std::map<std::string,bool> static_;
    std::map<std::string,Field*> fields_;
};
}
