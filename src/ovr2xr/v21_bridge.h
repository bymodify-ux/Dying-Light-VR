#pragma once
#include <d3d11_4.h>
#include <wrl/client.h>
#include <vector>
#include <deque>
#include <mutex>
#include <unordered_map>
#include <memory>
#include <algorithm>
using Microsoft::WRL::ComPtr;
#include "share.h"

// Single-session adapter for the V2.1 OpenXR loader. Native D3D11 passes through.
namespace dlvr::gpu {
struct Chain {
    std::vector<ComPtr<ID3D11Texture2D>> render;
    std::vector<ID3D11Texture2D*> target;
    std::deque<uint32_t> acquired;
    ComPtr<ID3D11Texture2D> transfer;
    ComPtr<IDXGIKeyedMutex> key;
    SharedEye vk;
    UINT width{},height{};
};
inline std::mutex guard;
inline std::unordered_map<XrSwapchain,std::unique_ptr<Chain>> chains;
inline ComPtr<ID3D11Device> game,host;
inline ComPtr<ID3D11DeviceContext> context;
inline PFN_xrCreateSession create;
inline PFN_xrDestroySession destroy;
inline PFN_xrEnumerateSwapchainImages enumerate;
inline PFN_xrAcquireSwapchainImage acquire;
inline PFN_xrReleaseSwapchainImage release;
inline PFN_xrDestroySwapchain closeChain;

inline XrResult XRAPI_CALL start(XrInstance i,const XrSessionCreateInfo* info,XrSession* session){
    auto b=static_cast<const XrGraphicsBindingD3D11KHR*>(info->next);
    if(!b||b->type!=XR_TYPE_GRAPHICS_BINDING_D3D11_KHR)return create(i,info,session);
    ComPtr<IDXGIVkInteropDevice1> vk;
    if(FAILED(b->device->QueryInterface(IID_PPV_ARGS(&vk))))return create(i,info,session);
    std::lock_guard<std::mutex> lock(guard);
    if(host)return XR_ERROR_LIMIT_REACHED;
    XrGraphicsRequirementsD3D11KHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR};
    if(XR_FAILED(xrGetD3D11GraphicsRequirementsKHR_(i,info->systemId,&req)))return XR_ERROR_GRAPHICS_DEVICE_INVALID;
    ComPtr<IDXGIFactory1> factory;
    if(FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))return XR_ERROR_GRAPHICS_DEVICE_INVALID;
    ComPtr<IDXGIAdapter1> gpu;
    for(UINT k=0;;k++){
        if(FAILED(factory->EnumAdapters1(k,gpu.ReleaseAndGetAddressOf())))return XR_ERROR_GRAPHICS_DEVICE_INVALID;
        DXGI_ADAPTER_DESC1 desc{};
        if(SUCCEEDED(gpu->GetDesc1(&desc))&&!memcmp(&desc.AdapterLuid,&req.adapterLuid,sizeof(LUID)))break;
    }
    ComPtr<ID3D11Device> native;
    if(FAILED(D3D11CreateDevice(gpu.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&native,nullptr,nullptr)))return XR_ERROR_GRAPHICS_DEVICE_INVALID;
    ComPtr<IDXGIVkInteropDevice1> conflict;
    if(SUCCEEDED(native.As(&conflict))){
        LOG("[GPU] VDXR requires native D3D11, DXVK is global");
        return XR_ERROR_GRAPHICS_DEVICE_INVALID;
    }
    auto binding=*b;binding.device=native.Get();
    auto ci=*info;ci.next=&binding;
    XrResult r=create(i,&ci,session);
    if(XR_SUCCEEDED(r)){
        host=native;game=b->device;host->GetImmediateContext(&context);
        LOG("[GPU] DXVK render device / native VDXR session active");
    }
    return r;
}
inline bool init(Chain& c,XrSwapchainImageD3D11KHR* images,uint32_t count){
    D3D11_TEXTURE2D_DESC d{};images[0].texture->GetDesc(&d);
    if(d.ArraySize!=1||d.MipLevels!=1||d.SampleDesc.Count!=1)return false;
    bool bgra=d.Format==DXGI_FORMAT_B8G8R8A8_TYPELESS||d.Format==DXGI_FORMAT_B8G8R8A8_UNORM||d.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    if(!bgra&&d.Format!=DXGI_FORMAT_R8G8B8A8_TYPELESS&&d.Format!=DXGI_FORMAT_R8G8B8A8_UNORM&&d.Format!=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)return false;
    c.width=d.Width;c.height=d.Height;
    d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
    d.MiscFlags=d.CPUAccessFlags=0;d.Usage=D3D11_USAGE_DEFAULT;
    c.render.resize(count);
    for(uint32_t j=0;j<count;j++){
        c.target.push_back(images[j].texture);
        if(FAILED(game->CreateTexture2D(&d,nullptr,&c.render[j])))return false;
    }
    d.Format=bgra?DXGI_FORMAT_B8G8R8A8_UNORM:DXGI_FORMAT_R8G8B8A8_UNORM;
    d.MiscFlags=D3D11_RESOURCE_MISC_SHARED_NTHANDLE|D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
    if(FAILED(host->CreateTexture2D(&d,nullptr,&c.transfer))||FAILED(c.transfer.As(&c.key)))return false;
    ComPtr<IDXGIResource1> resource;
    if(FAILED(c.transfer.As(&resource)))return false;
    HANDLE h{};
    if(FAILED(resource->CreateSharedHandle(nullptr,DXGI_SHARED_RESOURCE_READ|DXGI_SHARED_RESOURCE_WRITE,nullptr,&h)))return false;
    bool ok=c.vk.open(game.Get(),h,d.Width,d.Height,bgra);
    CloseHandle(h);
    LOG("[GPU] %ux%u format %u textures %u import %d",d.Width,d.Height,unsigned(d.Format),count,int(ok));
    return ok;
}
inline XrResult XRAPI_CALL list(XrSwapchain s,uint32_t cap,uint32_t* n,XrSwapchainImageBaseHeader* output){
    auto r=enumerate(s,cap,n,output);
    if(XR_FAILED(r)||!cap||!*n||!host)return r;
    std::lock_guard<std::mutex> lock(guard);
    auto images=reinterpret_cast<XrSwapchainImageD3D11KHR*>(output);
    auto& c=chains[s];
    if(!c){
        auto candidate=std::make_unique<Chain>();
        if(!init(*candidate,images,*n)){chains.erase(s);return XR_ERROR_RUNTIME_FAILURE;}
        c=std::move(candidate);
    }
    if(*n!=c->render.size())return XR_ERROR_RUNTIME_FAILURE;
    for(uint32_t j=0;j<*n;j++)images[j].texture=c->render[j].Get();
    return r;
}
inline XrResult XRAPI_CALL take(XrSwapchain s,const XrSwapchainImageAcquireInfo* info,uint32_t* index){
    std::lock_guard<std::mutex> lock(guard);
    auto r=acquire(s,info,index);
    if(r==XR_SUCCESS&&chains.count(s))chains.at(s)->acquired.push_back(*index);
    return r;
}
inline XrResult XRAPI_CALL send(XrSwapchain s,const XrSwapchainImageReleaseInfo* info){
    std::lock_guard<std::mutex> lock(guard);
    if(!chains.count(s))return release(s,info);
    auto& c=*chains.at(s);
    if(c.acquired.empty())return XR_ERROR_CALL_ORDER_INVALID;
    auto j=c.acquired.front();
    if(!c.vk.push(c.render[j].Get(),c.width,c.height)||c.key->AcquireSync(1,1000)!=S_OK)return XR_ERROR_RUNTIME_FAILURE;
    context->CopyResource(c.target[j],c.transfer.Get());
    context->Flush();
    if(FAILED(c.key->ReleaseSync(0)))return XR_ERROR_RUNTIME_FAILURE;
    auto r=release(s,info);
    if(XR_SUCCEEDED(r))c.acquired.pop_front();
    return r;
}
inline XrResult XRAPI_CALL drop(XrSwapchain s){
    std::lock_guard<std::mutex> lock(guard);
    chains.erase(s);
    return closeChain(s);
}
inline XrResult XRAPI_CALL stop(XrSession s){
    std::lock_guard<std::mutex> lock(guard);
    chains.clear();
    auto result=destroy(s);
    context.Reset();host.Reset();game.Reset();
    return result;
}
inline void install(){
    create=xrCreateSession_;xrCreateSession_=start;
    destroy=xrDestroySession_;xrDestroySession_=stop;
    enumerate=xrEnumerateSwapchainImages_;xrEnumerateSwapchainImages_=list;
    acquire=xrAcquireSwapchainImage_;xrAcquireSwapchainImage_=take;
    release=xrReleaseSwapchainImage_;xrReleaseSwapchainImage_=send;
    closeChain=xrDestroySwapchain_;xrDestroySwapchain_=drop;
}
}
