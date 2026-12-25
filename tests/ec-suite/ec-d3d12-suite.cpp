// EC probe: x64 Direct3D 12 availability on ARM64 Windows.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <dxgi.h>
#include <stdio.h>

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("=== EC D3D12 probe (x64) ===\n");
    IDXGIFactory1 *factory = nullptr;
    HRESULT hr = CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void **)&factory);
    printf("DXGI CreateDXGIFactory1 hr=0x%08lx\n", (unsigned long)hr);
    if (FAILED(hr) || !factory) return 1;
    for (UINT i = 0; ; i++) {
        IDXGIAdapter1 *a = nullptr;
        if (factory->EnumAdapters1(i, &a) == DXGI_ERROR_NOT_FOUND) break;
        if (!a) break;
        DXGI_ADAPTER_DESC1 d = {};
        a->GetDesc1(&d);
        printf("ADAPTER %u flags=0x%08lx %ls\n", i, (unsigned long)d.Flags, d.Description);
        if (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) { a->Release(); continue; }
        ID3D12Device *dev = nullptr;
        hr = D3D12CreateDevice((IUnknown *)a, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), (void **)&dev);
        if (SUCCEEDED(hr) && dev) {
            printf("PASS  D3D12CreateDevice hr=0x%08lx\n", (unsigned long)hr);
            D3D12_COMMAND_QUEUE_DESC qd = {};
            qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
            ID3D12CommandQueue *q = nullptr;
            HRESULT hrq = dev->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), (void **)&q);
            if (SUCCEEDED(hrq) && q) { printf("PASS  CreateCommandQueue hr=0x%08lx\n", (unsigned long)hrq); q->Release(); }
            else { printf("FAIL  CreateCommandQueue hr=0x%08lx\n", (unsigned long)hrq); }
            dev->Release();
            a->Release();
            factory->Release();
            return 0;
        }
        printf("INFO  D3D12CreateDevice hr=0x%08lx (D3D12 not exposed by this UMD/KMD)\n", (unsigned long)hr);
        a->Release();
    }
    factory->Release();
    printf("=== SUMMARY: D3D12 unsupported (expected for tgd3d) ===\n");
    return 2;
}
