/* nv12test: CreateCommittedResource with BGRA8 and NV12 on the default D3D12 device. */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d12.h>
#include <stdio.h>

static HRESULT make(ID3D12Device *dev, DXGI_FORMAT fmt, ID3D12Resource **res)
{
    D3D12_HEAP_PROPERTIES hp = { D3D12_HEAP_TYPE_DEFAULT };
    D3D12_RESOURCE_DESC d = {0};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = 1280; d.Height = 720; d.DepthOrArraySize = 1; d.MipLevels = 1;
    d.Format = fmt; d.SampleDesc.Count = 1; d.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    d.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    *res = NULL;
    return ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &d,
                                                D3D12_RESOURCE_STATE_COMMON, NULL, &IID_ID3D12Resource, (void **)res);
}

int main(void)
{
    ID3D12Device *dev = NULL;
    ID3D12Resource *res;
    HRESULT hr;
    setvbuf(stdout, NULL, _IONBF, 0);
    hr = D3D12CreateDevice(NULL, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev);
    printf("D3D12CreateDevice: 0x%08lx\n", hr);
    if (FAILED(hr)) return 1;
    hr = make(dev, DXGI_FORMAT_B8G8R8A8_UNORM, &res);
    printf("BGRA8 1280x720: 0x%08lx res=%p\n", hr, (void *)res);
    if (res) ID3D12Resource_Release(res);
    hr = make(dev, DXGI_FORMAT_NV12, &res);
    printf("NV12 1280x720: 0x%08lx res=%p\n", hr, (void *)res);
    if (res) ID3D12Resource_Release(res);
    hr = make(dev, DXGI_FORMAT_R10G10B10A2_UNORM, &res);
    printf("R10G10B10A2 1280x720: 0x%08lx res=%p\n", hr, (void *)res);
    if (res) ID3D12Resource_Release(res);
    ID3D12Device_Release(dev);
    printf("done\n");
    return 0;
}
