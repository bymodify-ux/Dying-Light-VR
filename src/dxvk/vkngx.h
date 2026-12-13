#pragma once
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan_core.h>
#include "interop.h"
#include "nvsdk_ngx_helpers_vk.h"
#include <wrl/client.h>
#include <utility>
namespace dlvrvk {
using Microsoft::WRL::ComPtr;
static bool enabled=false;
static const wchar_t* vars[]={L"VK_ADD_LAYER_PATH",L"VK_INSTANCE_LAYERS",L"DXVK_CONFIG"};
static std::wstring old[3];
static bool armed=false;
static void restore(){
    if(!armed)return;
    for(int i=0;i<3;i++)SetEnvironmentVariableW(vars[i],old[i].empty()?nullptr:old[i].c_str());
    armed=false;
}
static void setup(std::wstring dir){
    if(GetFileAttributesW((dir+L"ngx\\DLVR.json").c_str())==INVALID_FILE_ATTRIBUTES)return;
    for(int i=0;i<3;i++){
        wchar_t value[4096]{};
        if(GetEnvironmentVariableW(vars[i],value,4096)>=4096)return;
        old[i]=value;
    }
    armed=true;
    std::wstring v[]={dir+L"ngx",L"VK_LAYER_DLVR_lab",L"dxvk.enableDescriptorHeap = False"};
    for(int i=0;i<3;i++){
        if(!old[i].empty())v[i]=old[i]+L";"+v[i];
        if(!SetEnvironmentVariableW(vars[i],v[i].c_str())){restore();return;}
    }
    enabled=true;
}
#define DLVR_FN(X) X(vkCreateCommandPool) X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer) X(vkEndCommandBuffer) X(vkQueueSubmit) X(vkCreateImageView) X(vkDestroyImageView) X(vkCmdPipelineBarrier) X(vkCreateFence) X(vkWaitForFences) X(vkResetFences) X(vkGetFenceStatus)
#define DLVR_DECLARE(n) PFN_##n n{};
#define DLVR_LOAD(n) n=(PFN_##n)proc(dev,#n);if(!n)return NVSDK_NGX_Result_Fail;
#define DLVR_VK(x) do{auto code=(x);if(code!=VK_SUCCESS){LOG("[VKNGX] Vulkan error %d line %d",int(code),__LINE__);return NVSDK_NGX_Result_Fail;}}while(0)
struct Frame {
    VkCommandBuffer cmd{};
    VkFence fence{};
    bool pending=false;
    VkImageView views[4]{};
    ComPtr<IDXGIVkInteropSurface> refs[4];
};
struct Backend {
    DLVR_FN(DLVR_DECLARE)
    ComPtr<IDXGIVkInteropDevice1> bridge;
    VkDevice dev{};
    VkQueue queue{};
    VkCommandPool pool{};
    Frame slots[10]{};
    unsigned serial=0, calls[2]{};
    NVSDK_NGX_Result init(ID3D11Device* d,const wchar_t* dir,NVSDK_NGX_FeatureCommonInfo* info){
        if(FAILED(d->QueryInterface(IID_PPV_ARGS(&bridge))))return NVSDK_NGX_Result_Fail;
        VkInstance inst{};VkPhysicalDevice gpu{};uint32_t family{},idx{};
        bridge->GetVulkanHandles(&inst,&gpu,&dev);
        bridge->GetSubmissionQueue1(&queue,&idx,&family);
        auto get=(PFN_vkGetInstanceProcAddr)GetProcAddress(GetModuleHandleW(L"vulkan-1.dll"),"vkGetInstanceProcAddr");
        if(!get)return NVSDK_NGX_Result_Fail;
        auto proc=(PFN_vkGetDeviceProcAddr)get(inst,"vkGetDeviceProcAddr");
        if(!proc||!proc(dev,"vkCreateCuModuleNVX")||!proc(dev,"vkGetImageViewHandleNVX")){
            LOG("[VKNGX] required NVX functions missing");return NVSDK_NGX_Result_Fail;
        }
        DLVR_FN(DLVR_LOAD)
        VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,nullptr,VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,family};
        DLVR_VK(vkCreateCommandPool(dev,&pc,nullptr,&pool));
        VkCommandBufferAllocateInfo ac{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,nullptr,pool,VK_COMMAND_BUFFER_LEVEL_PRIMARY,1};
        VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        for(auto& f:slots){
            DLVR_VK(vkAllocateCommandBuffers(dev,&ac,&f.cmd));
            DLVR_VK(vkCreateFence(dev,&fc,nullptr,&f.fence));
        }
        auto r=NVSDK_NGX_VULKAN_Init_with_ProjectID("a7f2c1e4-8b3d-4f6a-9c2e-5d1b0a7e3f48",NVSDK_NGX_ENGINE_TYPE_CUSTOM,"1.0",dir,inst,gpu,dev,get,proc,info);
        LOG("[VKNGX] init %08x queue %u:%u",unsigned(r),family,idx);
        return r;
    }
    NVSDK_NGX_Result caps(NVSDK_NGX_Parameter** params){
        auto r=NVSDK_NGX_VULKAN_GetCapabilityParameters(params);
        int ok=0;
        if(NVSDK_NGX_SUCCEED(r)&&*params)(*params)->Get(NVSDK_NGX_Parameter_SuperSampling_Available,&ok);
        LOG("[VKNGX] available=%d",ok);
        if(!ok){if(*params)NVSDK_NGX_VULKAN_DestroyParameters(*params);*params=nullptr;return NVSDK_NGX_Result_Fail;}
        return r;
    }
    bool retire(Frame& f){
        if(f.pending){
            if(vkGetFenceStatus(dev,f.fence)!=VK_SUCCESS&&vkWaitForFences(dev,1,&f.fence,VK_TRUE,2000000000ull)!=VK_SUCCESS)return false;
            f.pending=false;
        }
        return true;
    }
    NVSDK_NGX_Result begin(Frame& f){
        if(!retire(f))return NVSDK_NGX_Result_Fail;
        DLVR_VK(vkResetFences(dev,1,&f.fence));
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,nullptr,VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        DLVR_VK(vkBeginCommandBuffer(f.cmd,&bi));
        return NVSDK_NGX_Result_Success;
    }
    NVSDK_NGX_Result send(Frame& f){
        DLVR_VK(vkEndCommandBuffer(f.cmd));
        VkSubmitInfo s{VK_STRUCTURE_TYPE_SUBMIT_INFO};s.commandBufferCount=1;s.pCommandBuffers=&f.cmd;
        bridge->LockSubmissionQueue();
        auto result=vkQueueSubmit(queue,1,&s,f.fence);
        bridge->ReleaseSubmissionQueue();
        DLVR_VK(result);
        f.pending=true;
        return NVSDK_NGX_Result_Success;
    }
    NVSDK_NGX_Result create(NVSDK_NGX_Handle** handle,NVSDK_NGX_Parameter* params,NVSDK_NGX_DLSS_Create_Params* cp){
        auto& f=slots[serial++%10];
        auto r=begin(f);if(!NVSDK_NGX_SUCCEED(r))return r;
        r=NGX_VULKAN_CREATE_DLSS_EXT1(dev,f.cmd,1,1,handle,params,cp);
        LOG("[VKNGX] create %ux%u -> %ux%u result %08x",cp->Feature.InWidth,cp->Feature.InHeight,cp->Feature.InTargetWidth,cp->Feature.InTargetHeight,unsigned(r));
        return NVSDK_NGX_SUCCEED(r)?send(f):r;
    }
    void release(NVSDK_NGX_Handle* handle){
        for(auto& f:slots)if(!retire(f))return;
        NVSDK_NGX_VULKAN_ReleaseFeature(handle);
    }
    NVSDK_NGX_Result eval(int eye,NVSDK_NGX_Handle* handle,NVSDK_NGX_Parameter* params,const NVSDK_NGX_D3D11_DLSS_Eval_Params& src){
        if(unsigned(eye)>1)return NVSDK_NGX_Result_Fail;
        auto& f=slots[serial++%10];
        auto r=begin(f);if(!NVSDK_NGX_SUCCEED(r))return r;
        NVSDK_NGX_Resource_VK resources[4]{};
        VkImageMemoryBarrier barriers[4]{};
        ID3D11Resource* inputs[]={src.Feature.pInColor,src.pInDepth,src.pInMotionVectors,src.Feature.pInOutput};
        for(int k=0;k<4;k++){
            if(!inputs[k]){if(!calls[eye])LOG("[VKNGX] missing input %d",k);return NVSDK_NGX_Result_Fail;}
            ComPtr<IDXGIVkInteropSurface> surf;
            if(FAILED(inputs[k]->QueryInterface(IID_PPV_ARGS(&surf))))return NVSDK_NGX_Result_Fail;
            VkImageCreateInfo ic{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            auto& b=barriers[k];b.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            if(FAILED(surf->GetVulkanImageInfo(&b.image,&b.oldLayout,&ic)))return NVSDK_NGX_Result_Fail;
            bool ds=ic.format==VK_FORMAT_D32_SFLOAT_S8_UINT||ic.format==VK_FORMAT_D24_UNORM_S8_UINT||ic.format==VK_FORMAT_D16_UNORM_S8_UINT;
            bool depth=ds||ic.format==VK_FORMAT_D32_SFLOAT||ic.format==VK_FORMAT_D16_UNORM;
            b.srcAccessMask=VK_ACCESS_MEMORY_WRITE_BIT|VK_ACCESS_MEMORY_READ_BIT;
            b.dstAccessMask=k==3?VK_ACCESS_SHADER_WRITE_BIT:VK_ACCESS_SHADER_READ_BIT;
            b.newLayout=k==3?VK_IMAGE_LAYOUT_GENERAL:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
            b.subresourceRange={VkImageAspectFlags(depth?VK_IMAGE_ASPECT_DEPTH_BIT:VK_IMAGE_ASPECT_COLOR_BIT),0,1,0,1};
            VkImageViewCreateInfo vc{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            vc.image=b.image;vc.viewType=VK_IMAGE_VIEW_TYPE_2D;vc.format=ic.format;vc.subresourceRange=b.subresourceRange;
            if(ds)b.subresourceRange.aspectMask|=VK_IMAGE_ASPECT_STENCIL_BIT;
            if(!calls[eye])LOG("[VKNGX] eye %d input %d %ux%u fmt=%d usage=%x",eye,k,ic.extent.width,ic.extent.height,int(ic.format),ic.usage);
            if(!(ic.usage&(k==3?VK_IMAGE_USAGE_STORAGE_BIT:VK_IMAGE_USAGE_SAMPLED_BIT)))return NVSDK_NGX_Result_Fail;
            if(f.refs[k].Get()!=surf.Get()||!f.views[k]){
                if(f.views[k])vkDestroyImageView(dev,f.views[k],nullptr);
                f.views[k]=nullptr;f.refs[k]=surf;
                DLVR_VK(vkCreateImageView(dev,&vc,nullptr,&f.views[k]));
            }
            resources[k]=NVSDK_NGX_Create_ImageView_Resource_VK(f.views[k],b.image,vc.subresourceRange,vc.format,ic.extent.width,ic.extent.height,k==3);
        }
        NVSDK_NGX_VK_DLSS_Eval_Params ep{};
        ep.Feature.pInColor=&resources[0];ep.pInDepth=&resources[1];ep.pInMotionVectors=&resources[2];ep.Feature.pInOutput=&resources[3];
        ep.InRenderSubrectDimensions=src.InRenderSubrectDimensions;
        ep.InJitterOffsetX=src.InJitterOffsetX;ep.InJitterOffsetY=src.InJitterOffsetY;
        ep.InMVScaleX=src.InMVScaleX;ep.InMVScaleY=src.InMVScaleY;ep.InReset=src.InReset;
        ep.InPreExposure=ep.InExposureScale=1;
        bridge->FlushRenderingCommands();
        auto barrier=[&](){vkCmdPipelineBarrier(f.cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,4,barriers);};
        barrier();
        r=NGX_VULKAN_EVALUATE_DLSS_EXT(f.cmd,handle,params,&ep);
        if(!NVSDK_NGX_SUCCEED(r)){LOG("[VKNGX] eval failed %08x",unsigned(r));return r;}
        for(auto& b:barriers){std::swap(b.oldLayout,b.newLayout);std::swap(b.srcAccessMask,b.dstAccessMask);}
        barrier();r=send(f);
        if(++calls[eye]==1||calls[eye]%600==0)LOG("[VKNGX] eye %d eval %u submit=%08x jitter %.3f %.3f reset %d",eye,calls[eye],unsigned(r),ep.InJitterOffsetX,ep.InJitterOffsetY,ep.InReset);
        return r;
    }
};
// The renderer owns the device until process exit. Never wait for GPU work from DllMain.
static Backend& backend(){static auto* b=new Backend;return *b;}
#undef DLVR_FN
#undef DLVR_DECLARE
#undef DLVR_LOAD
#undef DLVR_VK
}
