// SPDX-License-Identifier: GPL-2.0-or-later
// Run INSIDE the Windows guest. This is not an emulator or a driver.
// A hardware-class virtual adapter plus a completed draw is necessary but
// not sufficient host-GPU proof: correlate this test with a host GPU capture.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>
#include <thread>
using Microsoft::WRL::ComPtr;

static std::string json_string(const std::wstring &text) {
    int length=WideCharToMultiByte(CP_UTF8,0,text.data(),static_cast<int>(text.size()),nullptr,0,nullptr,nullptr);
    std::string utf8(static_cast<size_t>(length),'\0');
    if(length) WideCharToMultiByte(CP_UTF8,0,text.data(),static_cast<int>(text.size()),&utf8[0],length,nullptr,nullptr);
    std::string out="\"";
    for(unsigned char c: utf8) {
        if(c=='"' || c=='\\') {out+='\\';out+=static_cast<char>(c);}
        else if(c<32) {char b[7];sprintf_s(b,"\\u%04x",static_cast<unsigned>(c));out+=b;}
        else out+=static_cast<char>(c);
    }
    return out+'"';
}

static HRESULT draw_triangle(ID3D11Device *device,ID3D11DeviceContext *context) {
    const char *shader=
        "struct O {float4 p:SV_Position;};"
        "O vs(uint i:SV_VertexID){float2 p[3]={float2(-.8,-.8),float2(0,.8),float2(.8,-.8)};"
        "O o;o.p=float4(p[i],0,1);return o;}"
        "float4 ps(O i):SV_Target{return float4(1,0,0,1);}";
    ComPtr<ID3DBlob> vs,ps,error;
    HRESULT hr=D3DCompile(shader,std::strlen(shader),nullptr,nullptr,nullptr,"vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,vs.GetAddressOf(),error.GetAddressOf());
    if(FAILED(hr)) return hr;
    error.Reset();
    hr=D3DCompile(shader,std::strlen(shader),nullptr,nullptr,nullptr,"ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,ps.GetAddressOf(),error.GetAddressOf());
    if(FAILED(hr)) return hr;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> pixel;
    hr=device->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,vertex.GetAddressOf());
    if(FAILED(hr)) return hr;
    hr=device->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,pixel.GetAddressOf());
    if(FAILED(hr)) return hr;
    D3D11_TEXTURE2D_DESC desc={};
    desc.Width=64;desc.Height=64;desc.MipLevels=1;desc.ArraySize=1;
    desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.SampleDesc.Count=1;
    desc.Usage=D3D11_USAGE_DEFAULT;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> target,readback;
    hr=device->CreateTexture2D(&desc,nullptr,target.GetAddressOf());
    if(FAILED(hr)) return hr;
    ComPtr<ID3D11RenderTargetView> view;
    hr=device->CreateRenderTargetView(target.Get(),nullptr,view.GetAddressOf());
    if(FAILED(hr)) return hr;
    desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    hr=device->CreateTexture2D(&desc,nullptr,readback.GetAddressOf());
    if(FAILED(hr)) return hr;
    D3D11_RASTERIZER_DESC raster={};
    raster.FillMode=D3D11_FILL_SOLID;raster.CullMode=D3D11_CULL_NONE;raster.DepthClipEnable=TRUE;
    ComPtr<ID3D11RasterizerState> rs;
    hr=device->CreateRasterizerState(&raster,rs.GetAddressOf());
    if(FAILED(hr)) return hr;
    context->RSSetState(rs.Get());
    D3D11_VIEWPORT viewport={0,0,64,64,0,1};context->RSSetViewports(1,&viewport);
    ID3D11RenderTargetView *rtv=view.Get();context->OMSetRenderTargets(1,&rtv,nullptr);
    const float blue[4]={0,0,1,1};context->ClearRenderTargetView(view.Get(),blue);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(vertex.Get(),nullptr,0);context->PSSetShader(pixel.Get(),nullptr,0);
    context->Draw(3,0);
    context->OMSetRenderTargets(0,nullptr,nullptr);
    context->CopyResource(readback.Get(),target.Get());
    D3D11_QUERY_DESC queryDesc={D3D11_QUERY_EVENT,0};
    ComPtr<ID3D11Query> query;
    hr=device->CreateQuery(&queryDesc,query.GetAddressOf());
    if(FAILED(hr)) return hr;
    context->End(query.Get());context->Flush();
    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(15);
    BOOL done=FALSE;
    for(;;) {
        hr=context->GetData(query.Get(),&done,sizeof(done),D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if(FAILED(hr)) return hr;
        if(hr==S_OK && done) break;
        if(std::chrono::steady_clock::now()>=deadline) return HRESULT_FROM_WIN32(WAIT_TIMEOUT);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    D3D11_MAPPED_SUBRESOURCE mapped={};
    hr=context->Map(readback.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&mapped);
    if(FAILED(hr)) return hr;
    auto *base=static_cast<const unsigned char *>(mapped.pData);
    const unsigned char *center=base+32*static_cast<size_t>(mapped.RowPitch)+32*4;
    const unsigned char *corner=base+static_cast<size_t>(mapped.RowPitch)+4;
    bool correct=center[0]>240 && center[1]<16 && center[2]<16 && center[3]>240 &&
                 corner[0]<16 && corner[1]<16 && corner[2]>240 && corner[3]>240;
    context->Unmap(readback.Get(),0);
    if(!correct) return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
    return device->GetDeviceRemovedReason();
}

int wmain(int argc,wchar_t **argv) {
    unsigned long expectedVendor=0;
    if(argc==3 && std::wcscmp(argv[1],L"--expect-vendor")==0) {
        wchar_t *end=nullptr;expectedVendor=std::wcstoul(argv[2],&end,0);
        if(!end || *end || !expectedVendor || expectedVendor>0xffff) return 64;
    } else if(argc!=1) {
        std::fprintf(stderr,"Usage: d3d11-probe.exe [--expect-vendor 0x1af4]\n");return 64;
    }
    ComPtr<IDXGIFactory1> factory;
    HRESULT hr=CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf()));
    if(FAILED(hr)) {std::printf("{\"pass\":false,\"stage\":\"factory\",\"hresult\":\"0x%08lx\"}\n",static_cast<unsigned long>(hr));return 1;}
    for(UINT index=0;;index++) {
        ComPtr<IDXGIAdapter1> adapter;
        hr=factory->EnumAdapters1(index,adapter.GetAddressOf());
        if(hr==DXGI_ERROR_NOT_FOUND) break;
        if(FAILED(hr)) {std::fprintf(stderr,"Adapter enumeration failed: 0x%08lx\n",static_cast<unsigned long>(hr));return 1;}
        DXGI_ADAPTER_DESC1 info={};
        if(FAILED(adapter->GetDesc1(&info))) continue;
        if(info.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) continue; // Never use WARP/reference.
        if(expectedVendor && info.VendorId!=expectedVendor) continue;
        ComPtr<ID3D11Device> device;
        ComPtr<ID3D11DeviceContext> context;
        D3D_FEATURE_LEVEL feature={};
        const D3D_FEATURE_LEVEL levels[]={D3D_FEATURE_LEVEL_11_0};
        hr=D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                            levels,1,D3D11_SDK_VERSION,device.GetAddressOf(),&feature,context.GetAddressOf());
        if(SUCCEEDED(hr)) hr=draw_triangle(device.Get(),context.Get());
        std::string name=json_string(info.Description);
        std::printf("{\"pass\":%s,\"adapter\":%s,\"vendor_id\":%u,\"device_id\":%u,"
                    "\"software_adapter\":false,\"warp_fallback_allowed\":false,\"feature_level\":%u,"
                    "\"hresult\":\"0x%08lx\",\"host_gpu_capture_required\":true}\n",
                    SUCCEEDED(hr)?"true":"false",name.c_str(),info.VendorId,info.DeviceId,
                    static_cast<unsigned>(feature),static_cast<unsigned long>(hr));
        return SUCCEEDED(hr)?0:1;
    }
    std::printf("{\"pass\":false,\"stage\":\"no_matching_hardware_adapter\",\"expected_vendor\":%lu,"
                "\"warp_fallback_allowed\":false,\"host_gpu_capture_required\":true}\n",expectedVendor);
    return 2;
}
