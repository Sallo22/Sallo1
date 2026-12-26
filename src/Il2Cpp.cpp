#include "Il2Cpp.hpp"
#include <dlfcn.h>
#include <sstream>

namespace aero {
bool Api::load(void *imageHandle,std::string& error) {
    std::vector<std::string> missing;
#define AERO_API(ret,name,args) name=reinterpret_cast<decltype(name)>(dlsym(imageHandle,"il2cpp_" #name)); if (!name) missing.emplace_back("il2cpp_" #name);
#include "RuntimeApi.inc"
#undef AERO_API
    if (missing.empty()) return true;
    error="Missing IL2CPP export: "+missing.front();return false;
}
std::string Runtime::typeName(const Type *type) {
    if (!type) return {};
    char *text=api.type_get_name(type);
    if (!text) return {};
    std::string out(text);api.free(text);return out;
}
Class *Runtime::findClass(const std::string& fullName) {
    if (auto it=classes_.find(fullName);it!=classes_.end()) return it->second;
    const auto dot=fullName.rfind('.');
    const std::string ns=dot==std::string::npos ? "" : fullName.substr(0,dot);
    const std::string name=dot==std::string::npos ? fullName : fullName.substr(dot+1);
    std::size_t count=0;
    const auto assemblies=api.domain_get_assemblies(api.domain_get(),&count);
    if (!assemblies||count>4096) throw std::runtime_error("Invalid IL2CPP assembly list");
    Class *result=nullptr;
    for (std::size_t i=0;i<count;++i) {
        const auto image=api.assembly_get_image(assemblies[i]);
        auto *klass=image ? api.class_from_name(image,ns.c_str(),name.c_str()) : nullptr;
        if (klass&&result&&klass!=result) throw std::runtime_error("Ambiguous class: "+fullName);
        if (klass) result=klass;
    }
    if (!result) throw std::runtime_error("Class not found: "+fullName);
    classes_[fullName]=result;return result;
}
bool Runtime::initialize(void *imageHandle,std::string& error) {
    try {
        if (!imageHandle) throw std::runtime_error("UnityFramework is not loaded");
        if (!api.load(imageHandle,error)) return false;
        auto *domain=api.domain_get();
        if (!domain) { error="IL2CPP domain is not initialized";return false; }
        if (!api.thread_current()&&!api.thread_attach(domain)) throw std::runtime_error("Cannot attach the main thread");
        for (const auto& spec:target::methods) {
            const Method *result=nullptr;
            for (Class *klass=findClass(spec.owner);klass;klass=api.class_get_parent(klass)) {
                void *iterator=nullptr;
                while (auto *method=api.class_get_methods(klass,&iterator)) {
                    if (std::strcmp(api.method_get_name(method),spec.name)||api.method_get_param_count(method)!=static_cast<unsigned>(spec.count)) continue;
                    std::uint32_t implementationFlags=0;
                    if (static_cast<bool>(api.method_get_flags(method,&implementationFlags)&0x10)!=spec.isStatic) continue;
                    if (typeName(api.method_get_return_type(method))!=spec.returns) continue;
                    bool match=true;
                    for (int i=0;i<spec.count;++i)
                        if (typeName(api.method_get_param(method,i))!=spec.parameters[i]) match=false;
                    if (!match) continue;
                    if (result&&result!=method) throw std::runtime_error("Ambiguous method: "+std::string(spec.key));
                    result=method;
                }
                if (result) break;
            }
            if (!result) throw std::runtime_error("Method not found: "+std::string(spec.owner)+"."+spec.name);
            methods_[spec.key]=result;
            owners_[spec.key]=findClass(spec.owner);static_[spec.key]=spec.isStatic;
        }
        for (const auto& spec:target::fields) {
            auto *field=api.class_get_field_from_name(findClass(spec.owner),spec.name);
            if (!field||typeName(api.field_get_type(field))!=spec.type)
                throw std::runtime_error("Field type mismatch: "+std::string(spec.key));
            fields_[spec.key]=field;
        }
        for (const auto& expected: {std::pair{"UnityEngine.Vector3",12},std::pair{"UnityEngine.Bounds",24},std::pair{"UnityEngine.Color",16},std::pair{"UnityEngine.SceneManagement.Scene",4}}) {
            auto *klass=findClass(expected.first);std::uint32_t alignment=0;
            if (!api.class_is_blittable(klass)||api.class_value_size(klass,&alignment)!=expected.second)
                throw std::runtime_error("Unsupported value layout: "+std::string(expected.first));
        }
        return true;
    } catch (const std::exception& exception) { error=exception.what();return false; }
}
Object *Runtime::invoke(const char *key,Object *object,void **arguments) {
    const auto it=methods_.find(key);
    if (it==methods_.end()) throw std::runtime_error("Unresolved method: "+std::string(key));
    if (!static_.at(key)&&(!object||!api.class_is_assignable_from(owners_.at(key),api.object_get_class(object))))
        throw std::runtime_error("Invalid instance for method: "+std::string(key));
    Object *exception=nullptr;
    Object *result=api.runtime_invoke(it->second,object,arguments,&exception);
    if (exception) {
        char text[1024]{};api.format_exception(exception,text,sizeof(text));
        throw std::runtime_error(std::string(key)+": "+text);
    }
    return result;
}
Object *Runtime::field(const char *key,Object *object) {
    if (!object) return nullptr;
    auto it=fields_.find(key);
    if (it==fields_.end()) throw std::runtime_error("Unresolved field: "+std::string(key));
    return api.field_get_value_object(it->second,object);
}
bool Runtime::alive(Object *object) {
    if (!object||!api.class_is_assignable_from(findClass("UnityEngine.Object"),api.object_get_class(object))) return false;
    void *args[]={object};return value<bool>(invoke("unityAlive",nullptr,args));
}
Object *Runtime::literal(const char *key) {
    auto it=fields_.find(key);
    if (it==fields_.end()||(api.field_get_flags(it->second)&0x50)!=0x50)
        throw std::runtime_error("Expected a static literal field");
    return api.field_get_value_object(it->second,nullptr);
}
Object *Runtime::typeObject(const std::string& name) { return api.type_get_object(api.class_get_type(findClass(name))); }
Object *Runtime::playerTypeObject() { return typeObject(target::player_class); }
std::string Runtime::string(Object *object) {
    if (!object) return {};
    if (api.object_get_class(object)!=findClass("System.String")) throw std::runtime_error("Unexpected string object");
    const auto count=api.string_length(object);
    if (count<0||count>4096) throw std::runtime_error("Invalid managed string length");
    const auto *text=api.string_chars(object);
    if (!text&&count) throw std::runtime_error("Invalid managed string data");
    std::string out;
    for (int i=0;i<count&&i<96;++i) {
        std::uint32_t c=text[i];
        if (c>=0xD800&&c<=0xDBFF&&i+1<count&&text[i+1]>=0xDC00&&text[i+1]<=0xDFFF) {
            c=0x10000+((c-0xD800)<<10)+(text[++i]-0xDC00);
        } else if (c>=0xD800&&c<=0xDFFF) c=0xFFFD;
        if (c<32) c=' ';
        if (c<0x80) out.push_back(static_cast<char>(c));
        else if (c<0x800) { out.push_back(static_cast<char>(0xC0|(c>>6)));out.push_back(static_cast<char>(0x80|(c&63))); }
        else if (c<0x10000) { out.push_back(static_cast<char>(0xE0|(c>>12)));out.push_back(static_cast<char>(0x80|((c>>6)&63)));out.push_back(static_cast<char>(0x80|(c&63))); }
        else { out.push_back(static_cast<char>(0xF0|(c>>18)));out.push_back(static_cast<char>(0x80|((c>>12)&63)));out.push_back(static_cast<char>(0x80|((c>>6)&63)));out.push_back(static_cast<char>(0x80|(c&63))); }
    }
    return out;
}
}
