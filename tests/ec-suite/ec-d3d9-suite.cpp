// EC test: x64 Direct3D 9 (legacy9 path) on ARM64 Windows.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <string.h>

static int g_pass = 0, g_fail = 0;
static void check(const char *what, HRESULT hr)
{
    if (SUCCEEDED(hr)) { g_pass++; printf("PASS  %s hr=0x%08lx\n", what, (unsigned long)hr); }
    else { g_fail++; printf("FAIL  %s hr=0x%08lx\n", what, (unsigned long)hr); }
}

static LRESULT CALLBACK wnd_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return DefWindowProcW(h, m, w, l);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("=== EC D3D9 suite (x64) ===\n");
    IDirect3D9 *d3d = Direct3DCreate9(D3D_SDK_VERSION);
    if (!d3d) { printf("FAIL  Direct3DCreate9 returned NULL\n"); return 1; }
    UINT count = d3d->GetAdapterCount();
    printf("INFO  adapter count=%u\n", count);
    if (count > 0) {
        D3DADAPTER_IDENTIFIER9 id = {};
        HRESULT hr = d3d->GetAdapterIdentifier(0, 0, &id);
        check("GetAdapterIdentifier(0)", hr);
        printf("INFO  adapter0: %s | driver=%s | vendor=0x%04x device=0x%04x\n",
               id.Description, id.Driver, id.VendorId, id.DeviceId);
    }
    WNDCLASSW wc = {};
    wc.lpfnWndProc = wnd_proc; wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"EcD3D9TestWnd"; wc.hCursor = LoadCursorW(nullptr, (LPCWSTR)MAKEINTRESOURCEW(32512));
    RegisterClassW(&wc);
    RECT rc = { 0, 0, 320, 240 }; AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"ARM64EC D3D9 test", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top,
                                nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) { printf("FAIL  CreateWindowExW err=%lu\n", GetLastError()); d3d->Release(); return 1; }
    ShowWindow(hwnd, SW_SHOW); UpdateWindow(hwnd);

    D3DPRESENT_PARAMETERS pp = {};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferWidth = 320;
    pp.BackBufferHeight = 240;
    pp.hDeviceWindow = hwnd;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    IDirect3DDevice9 *dev = nullptr;
    HRESULT hr = d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd,
                                   D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &dev);
    printf("INFO  CreateDevice(HAL/HWVP) hr=0x%08lx\n", (unsigned long)hr);
    if (FAILED(hr) || !dev) {
        printf("WARN  retry CreateDevice(HAL/SWVP)\n");
        pp.BackBufferFormat = D3DFMT_UNKNOWN;
        hr = d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd,
                               D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &dev);
        printf("INFO  CreateDevice(HAL/SWVP) hr=0x%08lx\n", (unsigned long)hr);
    }
    check("D3D9 CreateDevice", hr);
    if (dev) {
        IDirect3DSurface9 *rt = nullptr;
        hr = dev->CreateRenderTarget(64, 64, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &rt, nullptr);
        check("CreateRenderTarget(64x64 A8R8G8B8)", hr);
        if (rt) {
            hr = dev->SetRenderTarget(0, rt);
            check("SetRenderTarget", hr);
            hr = dev->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_ARGB(255, 64, 128, 191), 0.0f, 0);
            check("Clear(64,128,191)", hr);
            IDirect3DSurface9 *sys = nullptr;
            hr = dev->CreateOffscreenPlainSurface(64, 64, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, nullptr);
            check("CreateOffscreenPlainSurface(sysmem)", hr);
            if (sys) {
                hr = dev->GetRenderTargetData(rt, sys);
                check("GetRenderTargetData", hr);
                D3DLOCKED_RECT lr = {};
                hr = sys->LockRect(&lr, nullptr, D3DLOCK_READONLY);
                check("LockRect", hr);
                if (SUCCEEDED(hr)) {
                    const unsigned char *p = (const unsigned char *)lr.pBits + 32 * lr.Pitch + 32 * 4;
                    printf("PIXEL BGRA=%u,%u,%u,%u (expect 191,128,64,255)\n", p[0], p[1], p[2], p[3]);
                    if (p[0] >= 187 && p[0] <= 195 && p[1] >= 124 && p[1] <= 132 && p[2] >= 60 && p[2] <= 68 && p[3] == 255) { g_pass++; printf("PASS  D3D9 clear/readback\n"); }
                    else { g_fail++; printf("FAIL  D3D9 clear/readback\n"); }
                    sys->UnlockRect();
                }
                sys->Release();
            }
            rt->Release();
        }
        hr = dev->Present(nullptr, nullptr, nullptr, nullptr);
        check("Present(once)", hr);
        dev->Release();
    }
    DestroyWindow(hwnd);
    d3d->Release();
    printf("=== SUMMARY pass=%d fail=%d ===\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
