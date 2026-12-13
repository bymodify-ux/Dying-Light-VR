#pragma once
#include <vulkan/vulkan_core.h>
#include <vulkan/vulkan_win32.h>
#include "interop.h"

// Import one Windows D3D11 keyed texture, then copy DXVK's image on the same GPU.
struct SharedEye {
    ComPtr<IDXGIVkInteropDevice1> bridge;
    VkInstance instance{};
    VkPhysicalDevice gpu{};
    VkDevice dev{};
    VkQueue queue{};
    uint32_t family{},index{};
    VkImage image{};
    VkDeviceMemory memory{};
    VkCommandPool pool{};
    VkCommandBuffer cmd{};
    VkFence fence{};
    bool pending=false;
#define FUNCTIONS(X) X(CreateImage) X(GetImageMemoryRequirements) X(GetMemoryWin32HandlePropertiesKHR) \
    X(AllocateMemory) X(BindImageMemory) X(CreateCommandPool) X(AllocateCommandBuffers) X(CreateFence) \
    X(WaitForFences) X(ResetFences) X(BeginCommandBuffer) X(EndCommandBuffer) X(CmdPipelineBarrier) \
    X(CmdCopyImage) X(QueueSubmit) X(DestroyImage) X(FreeMemory) X(DestroyFence) X(DestroyCommandPool)
#define DECL(fn) PFN_vk##fn fn{};
    FUNCTIONS(DECL)
#define VK_OK(expr) do{auto code=(expr);if(code!=VK_SUCCESS){printf("%s VK %d\n",#expr,code);return false;}}while(0)
    bool open(ID3D11Device* renderer,HANDLE handle,uint32_t w,uint32_t h,bool bgra=false){
        if(FAILED(renderer->QueryInterface(IID_PPV_ARGS(&bridge))))return false;
        bridge->GetVulkanHandles(&instance,&gpu,&dev);
        bridge->GetSubmissionQueue1(&queue,&index,&family);
        auto get=reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(GetModuleHandleA("vulkan-1.dll"),"vkGetInstanceProcAddr"));
        if(!get)return false;
        auto proc=reinterpret_cast<PFN_vkGetDeviceProcAddr>(get(instance,"vkGetDeviceProcAddr"));
        if(!proc)return false;
#define LOAD(fn) fn=reinterpret_cast<PFN_vk##fn>(proc(dev,"vk" #fn));if(!fn){puts("missing " #fn);return false;}
        FUNCTIONS(LOAD)
        const auto type=VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT;
        VkExternalMemoryImageCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
        ext.handleTypes=type;
        VkImageCreateInfo ic{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,&ext};
        ic.format=bgra?VK_FORMAT_B8G8R8A8_UNORM:VK_FORMAT_R8G8B8A8_UNORM;ic.imageType=VK_IMAGE_TYPE_2D;
        ic.mipLevels=ic.arrayLayers=1;ic.extent={w,h,1};ic.samples=VK_SAMPLE_COUNT_1_BIT;
        ic.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        VK_OK(CreateImage(dev,&ic,nullptr,&image));
        VkMemoryRequirements req{};GetImageMemoryRequirements(dev,image,&req);
        VkMemoryWin32HandlePropertiesKHR hp{VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR};
        VK_OK(GetMemoryWin32HandlePropertiesKHR(dev,type,handle,&hp));
        VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
        dedicated.image=image;
        VkImportMemoryWin32HandleInfoKHR importInfo{VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR,&dedicated,type,handle};
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,&importInfo,req.size};
        const uint32_t mask=hp.memoryTypeBits&req.memoryTypeBits;
        if(!mask)return false;
        while(!(mask&(1u<<ai.memoryTypeIndex)))ai.memoryTypeIndex++;
        VK_OK(AllocateMemory(dev,&ai,nullptr,&memory));
        VK_OK(BindImageMemory(dev,image,memory,0));
        VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,nullptr,VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,family};
        VK_OK(CreateCommandPool(dev,&pc,nullptr,&pool));
        VkCommandBufferAllocateInfo ac{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,nullptr,pool,VK_COMMAND_BUFFER_LEVEL_PRIMARY,1};
        VK_OK(AllocateCommandBuffers(dev,&ac,&cmd));
        VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VK_OK(CreateFence(dev,&fc,nullptr,&fence));
        return true;
    }
    bool push(ID3D11Texture2D* source,uint32_t w,uint32_t h){
        if(pending){
            VK_OK(WaitForFences(dev,1,&fence,VK_TRUE,2000000000));
            pending=false;
            VK_OK(ResetFences(dev,1,&fence));
        }
        ComPtr<IDXGIVkInteropSurface> surf;
        if(FAILED(source->QueryInterface(IID_PPV_ARGS(&surf))))return false;
        VkImage src{};VkImageLayout layout{};
        bridge->FlushRenderingCommands();
        if(FAILED(surf->GetVulkanImageInfo(&src,&layout,nullptr)))return false;
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,nullptr,VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        VK_OK(BeginCommandBuffer(cmd,&begin));
        VkImageMemoryBarrier barriers[2]{};
        for(auto& b:barriers){
            b.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
            b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        }
        auto& a=barriers[0];auto& b=barriers[1];
        a.image=src;a.oldLayout=layout;a.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        a.srcAccessMask=VK_ACCESS_MEMORY_WRITE_BIT|VK_ACCESS_MEMORY_READ_BIT;a.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
        b.image=image;b.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;b.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;b.srcQueueFamilyIndex=VK_QUEUE_FAMILY_EXTERNAL;b.dstQueueFamilyIndex=family;
        CmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,2,barriers);
        VkImageCopy copy{};
        copy.srcSubresource=copy.dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        copy.extent={w,h,1};
        CmdCopyImage(cmd,src,a.newLayout,image,b.newLayout,1,&copy);
        std::swap(a.oldLayout,a.newLayout);std::swap(a.srcAccessMask,a.dstAccessMask);
        b.oldLayout=b.newLayout;b.newLayout=VK_IMAGE_LAYOUT_GENERAL;
        std::swap(b.srcQueueFamilyIndex,b.dstQueueFamilyIndex);std::swap(b.srcAccessMask,b.dstAccessMask);
        CmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,2,barriers);
        VK_OK(EndCommandBuffer(cmd));
        uint64_t acquire=0,release=1;uint32_t timeout=1000;
        VkWin32KeyedMutexAcquireReleaseInfoKHR sync{VK_STRUCTURE_TYPE_WIN32_KEYED_MUTEX_ACQUIRE_RELEASE_INFO_KHR,nullptr,1,&memory,&acquire,&timeout,1,&memory,&release};
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO,&sync};
        submit.commandBufferCount=1;submit.pCommandBuffers=&cmd;
        bridge->LockSubmissionQueue();
        VkResult result=QueueSubmit(queue,1,&submit,fence);
        bridge->ReleaseSubmissionQueue();
        VK_OK(result);
        pending=true;
        return true;
    }
    ~SharedEye(){
        if(pending&&WaitForFences(dev,1,&fence,VK_TRUE,2000000000)!=VK_SUCCESS)return;
        if(fence)DestroyFence(dev,fence,nullptr);
        if(pool)DestroyCommandPool(dev,pool,nullptr);
        if(image)DestroyImage(dev,image,nullptr);
        if(memory)FreeMemory(dev,memory,nullptr);
    }
};
