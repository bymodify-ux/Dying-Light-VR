#define VK_NO_PROTOTYPES
extern "C" {
#include <vulkan/vk_layer.h>
}
#include <cstring>
#include <cstdio>
#include <vector>
#include <algorithm>
#include <cstdlib>
#include <memory>
static size_t featureSize(int type){
    static_assert(sizeof(void*)==8);
    switch(type){
    case VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO:return sizeof(VkLayerDeviceCreateInfo);
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2:return sizeof(VkPhysicalDeviceFeatures2);
#include "sizes.inc"
    default:return 0;
    }
}
// Only for the standalone lab, which uses one instance and one renderer.
static PFN_vkGetInstanceProcAddr nextInstance{};
static PFN_vkGetDeviceProcAddr nextDevice{};
static PFN_GetPhysicalDeviceProcAddr nextPhysical{};
static VkInstance active{};
template<class T> T* link(const void* chain,VkStructureType type){
    for(auto p=(const VkBaseInStructure*)chain;p;p=p->pNext)
        if(p->sType==type&&((const T*)p)->function==VK_LAYER_LINK_INFO)return (T*)p;
    return nullptr;
}
static VkResult VKAPI_CALL makeInstance(const VkInstanceCreateInfo* ci,const VkAllocationCallbacks* cb,VkInstance* out){
    auto l=link<VkLayerInstanceCreateInfo>(ci->pNext,VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO);
    if(!l||!l->u.pLayerInfo||active)return VK_ERROR_INITIALIZATION_FAILED;
    auto n=l->u.pLayerInfo;
    nextInstance=n->pfnNextGetInstanceProcAddr;nextPhysical=n->pfnNextGetPhysicalDeviceProcAddr;
    l->u.pLayerInfo=n->pNext;
    auto create=(PFN_vkCreateInstance)nextInstance(nullptr,"vkCreateInstance");
    auto r=create(ci,cb,out);if(r==VK_SUCCESS)active=*out;
    return r;
}
static VkResult VKAPI_CALL makeDevice(VkPhysicalDevice gpu,const VkDeviceCreateInfo* ci,const VkAllocationCallbacks* cb,VkDevice* out){
    auto l=link<VkLayerDeviceCreateInfo>(ci->pNext,VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO);
    if(!l||!l->u.pLayerInfo)return VK_ERROR_INITIALIZATION_FAILED;
    auto n=l->u.pLayerInfo;nextDevice=n->pfnNextGetDeviceProcAddr;
    auto create=(PFN_vkCreateDevice)n->pfnNextGetInstanceProcAddr(active,"vkCreateDevice");
    l->u.pLayerInfo=n->pNext;
    auto enumerate=(PFN_vkEnumerateDeviceExtensionProperties)nextInstance(active,"vkEnumerateDeviceExtensionProperties");
    uint32_t count=0;
    if(enumerate(gpu,nullptr,&count,nullptr)!=VK_SUCCESS)return VK_ERROR_INITIALIZATION_FAILED;
    std::vector<VkExtensionProperties> supported(count);
    if(enumerate(gpu,nullptr,&count,supported.data())!=VK_SUCCESS)return VK_ERROR_INITIALIZATION_FAILED;
    std::vector<const char*> names;
    for(unsigned i=0;i<ci->enabledExtensionCount;++i)names.push_back(ci->ppEnabledExtensionNames[i]);
    for(auto ext:{"VK_NVX_binary_import","VK_NVX_image_view_handle","VK_KHR_push_descriptor"}){
        if(std::none_of(supported.begin(),supported.end(),[&](auto& p){return !strcmp(p.extensionName,ext);}))return VK_ERROR_EXTENSION_NOT_PRESENT;
        if(std::none_of(names.begin(),names.end(),[&](auto p){return !strcmp(p,ext);}))names.push_back(ext);
    }
    auto copy=*ci;
    std::vector<std::unique_ptr<unsigned char[]>> storage;
#ifdef DLVR_GAME_SFS
    {
#else
    if(std::getenv("DLVR_TEST_MULTIVIEW")){
#endif
        VkPhysicalDeviceVulkan11Features supported11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,&supported11};
        ((PFN_vkGetPhysicalDeviceFeatures2)nextInstance(active,"vkGetPhysicalDeviceFeatures2"))(gpu,&features);
        if(!supported11.multiview)return VK_ERROR_FEATURE_NOT_PRESENT;
        VkBaseOutStructure* prev=nullptr;
        bool found=false;
        for(auto p=(const VkBaseInStructure*)ci->pNext;p;p=p->pNext){
            auto size=featureSize(p->sType);
            if(!size){printf("DLVR unknown feature %d\n",p->sType);return VK_ERROR_FEATURE_NOT_PRESENT;}
            storage.emplace_back(new unsigned char[size]);
            auto node=(VkBaseOutStructure*)memcpy(storage.back().get(),p,size);
            if(prev)prev->pNext=node;else copy.pNext=node;
            prev=node;
            if(p->sType==VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES){
                ((VkPhysicalDeviceVulkan11Features*)node)->multiview=VK_TRUE;
                found=true;break;
            }
        }
        if(!found)return VK_ERROR_FEATURE_NOT_PRESENT;
        printf("DLVR multiview requested\n");
    }
    copy.ppEnabledExtensionNames=names.data();copy.enabledExtensionCount=uint32_t(names.size());
    auto r=create(gpu,&copy,cb,out);
    printf("DLVR lab: NVX extensions and push descriptors, device result %d\n",r);
    return r;
}
static PFN_vkVoidFunction VKAPI_CALL instanceProc(VkInstance i,const char* name){
    if(!strcmp(name,"vkCreateInstance"))return (PFN_vkVoidFunction)makeInstance;
    if(!strcmp(name,"vkCreateDevice"))return (PFN_vkVoidFunction)makeDevice;
    return nextInstance?nextInstance(i,name):nullptr;
}
static PFN_vkVoidFunction VKAPI_CALL deviceProc(VkDevice d,const char* name){
    return nextDevice?nextDevice(d,name):nullptr;
}
static PFN_vkVoidFunction VKAPI_CALL physicalProc(VkInstance i,const char* name){
    return nextPhysical?nextPhysical(i,name):nullptr;
}
#pragma comment(linker, "/EXPORT:vkNegotiateLoaderLayerInterfaceVersion")
extern "C" VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface* v){
    if(!v||v->loaderLayerInterfaceVersion<2)return VK_ERROR_INITIALIZATION_FAILED;
    v->loaderLayerInterfaceVersion=2;
    v->pfnGetInstanceProcAddr=instanceProc;v->pfnGetDeviceProcAddr=deviceProc;v->pfnGetPhysicalDeviceProcAddr=physicalProc;
    return VK_SUCCESS;
}
