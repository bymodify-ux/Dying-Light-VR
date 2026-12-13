#pragma once
#include <wrl/client.h>
#include <d3dcompiler.h>
namespace lightfx {
using Microsoft::WRL::ComPtr;
static float strength=0;
static void configure(const char* root){
    char file[MAX_PATH]{};
    _snprintf_s(file,sizeof(file),_TRUNCATE,"%s\\dlvr\\fxaa_strength.txt",root);
    FILE* f=nullptr;
    if(!fopen_s(&f,file,"r")&&f){
        float v=0;
        if(fscanf_s(f,"%f",&v)==1&&v>=0&&v<=1)strength=v;
        fclose(f);
    }
    LOG("[FXAA] strength %.2f (0 disables)",strength);
}
static const char code[]=R"FX(
Texture2D<float4> image:register(t0);
SamplerState linearClamp:register(s0);
RWTexture2D<unorm float4> outputTex:register(u0);
float lum(float3 c){return dot(c,float3(.299,.587,.114));}
float3 tap(float2 uv){return image.SampleLevel(linearClamp,uv,0).rgb;}
[numthreads(16,8,1)]
void main(uint3 id:SV_DispatchThreadID){
    uint w,h;image.GetDimensions(w,h);
    if(id.x>=w||id.y>=h)return;
    float2 stepUV=1.0/float2(w,h),uv=(id.xy+0.5)*stepUV;
    float4 center=image.Load(int3(id.xy,0));
    float l=lum(center.rgb);
    float nw=lum(tap(uv-stepUV)), ne=lum(tap(uv+stepUV*float2(1,-1)));
    float sw=lum(tap(uv+stepUV*float2(-1,1))),se=lum(tap(uv+stepUV));
    float lo=min(l,min(min(nw,ne),min(sw,se))),hi=max(l,max(max(nw,ne),max(sw,se)));
    float threshold=max(0.055,hi*0.15);
    [branch] if(hi-lo<threshold){outputTex[id.xy]=center;return;}
    float2 dir=float2(sw+se-nw-ne,nw+sw-ne-se);
    float reduce=max((nw+ne+sw+se)*0.03125,0.0078125);
    dir=clamp(dir/(min(abs(dir.x),abs(dir.y))+reduce),-5.0,5.0)*stepUV;
    float3 a=0.5*(tap(uv-dir/6.0)+tap(uv+dir/6.0));
    float3 b=0.5*a+0.25*(tap(uv-dir*0.5)+tap(uv+dir*0.5));
    float lb=lum(b);
    float3 aa=(lb<lo||lb>hi)?a:b;
    float weight=FX_MIX*saturate((hi-lo-threshold)/(threshold*1.5));
    outputTex[id.xy]=float4(lerp(center.rgb,aa,weight),center.a);
}
)FX";
struct Filter {
    ComPtr<ID3D11ComputeShader> shader;
    struct Views {
        ComPtr<ID3D11Texture2D> in,out;
        ComPtr<ID3D11ShaderResourceView> read;
        ComPtr<ID3D11UnorderedAccessView> write;
        unsigned calls=0;
    } eyes[2];
    bool failed=false;
    HRESULT setup(ID3D11Device* d,Views& v,ID3D11Texture2D* in,ID3D11Texture2D* out){
        if(!shader){
            ComPtr<ID3DBlob> blob,error;
            char mix[32];sprintf_s(mix,"(%u.0/1000.0)",unsigned(strength*1000+0.5f));
            D3D_SHADER_MACRO defs[]={{"FX_MIX",mix},{nullptr,nullptr}};
            auto r=D3DCompile(code,sizeof(code)-1,"dlvr_fxaa.hlsl",defs,nullptr,"main","cs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&blob,&error);
            if(FAILED(r)){LOG("[FXAA] compile failed %s",error?(const char*)error->GetBufferPointer():"");return r;}
            r=d->CreateComputeShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&shader);
            if(FAILED(r))return r;
        }
        if(v.in.Get()==in&&v.out.Get()==out)return S_OK;
        D3D11_TEXTURE2D_DESC a{},b{};in->GetDesc(&a);out->GetDesc(&b);
        if(in==out||a.Width!=b.Width||a.Height!=b.Height||a.Format!=DXGI_FORMAT_R8G8B8A8_TYPELESS||b.Format!=a.Format)return E_INVALIDARG;
        D3D11_SHADER_RESOURCE_VIEW_DESC rd{};rd.Format=DXGI_FORMAT_R8G8B8A8_UNORM;rd.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;rd.Texture2D.MipLevels=1;
        D3D11_UNORDERED_ACCESS_VIEW_DESC wd{};wd.Format=rd.Format;wd.ViewDimension=D3D11_UAV_DIMENSION_TEXTURE2D;
        v=Views{};
        auto hr=d->CreateShaderResourceView(in,&rd,&v.read);if(FAILED(hr))return hr;
        hr=d->CreateUnorderedAccessView(out,&wd,&v.write);if(FAILED(hr))return hr;
        v.in=in;v.out=out;
        return S_OK;
    }
    bool run(ID3D11Device* d,ID3D11DeviceContext* ctx,int eye,ID3D11Texture2D* in,ID3D11Texture2D* out,ID3D11SamplerState* sampler,UINT w,UINT h){
        if(failed||strength<=0||!in||!out||!sampler||unsigned(eye)>1)return false;
        auto& v=eyes[eye];
        if(!shader||v.in.Get()!=in||v.out.Get()!=out){
            auto hr=setup(d,v,in,out);
            if(FAILED(hr)){LOG("[FXAA] disabled hr=%08x",unsigned(hr));failed=true;return false;}
        }
        // Replace the NIS input binding before reusing its texture as the destination.
        ctx->CSSetShaderResources(0,1,v.read.GetAddressOf());
        ctx->CSSetUnorderedAccessViews(0,1,v.write.GetAddressOf(),nullptr);
        ctx->CSSetSamplers(0,1,&sampler);
        ctx->CSSetShader(shader.Get(),nullptr,0);
        ctx->Dispatch((w+15)/16,(h+7)/8,1);
        ID3D11UnorderedAccessView* u=nullptr;ID3D11ShaderResourceView* s=nullptr;
        ctx->CSSetUnorderedAccessViews(0,1,&u,nullptr);ctx->CSSetShaderResources(0,1,&s);
        if(++v.calls==1||v.calls%1200==0)LOG("[FXAA] eye %d dispatch %u %ux%u mix %.2f",eye,v.calls,w,h,strength);
        return true;
    }
};
static Filter& filter(){static Filter* f=new Filter;return *f;}
}
