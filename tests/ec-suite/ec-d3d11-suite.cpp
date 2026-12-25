// EC test suite: x64 Direct3D 11 tests on an ARM64 Windows host.
// Build (x64, static): x86_64-w64-mingw32-clang++ -O2 -static -o ec-d3d11-suite.exe ec-d3d11-suite.cpp -ld3d11 -ldxgi -lpsapi -luser32 -lgdi32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#include <d3d11.h>
#include <dxgi.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "ec_vs.h"
#include "ec_vs_vb.h"
#include "ec_ps_solid.h"
#include "ec_ps_tex.h"
#include "ec_cs.h"

static int g_fail = 0;
static int g_pass = 0;

static void check_hr(const char *what, HRESULT hr)
{
    if (SUCCEEDED(hr)) { g_pass++; printf("PASS  %s hr=0x%08lx\n", what, (unsigned long)hr); }
    else { g_fail++; printf("FAIL  %s hr=0x%08lx\n", what, (unsigned long)hr); }
}

static void print_loaded_modules(void)
{
    HMODULE mods[1024]; DWORD need = 0;
    if (!EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &need)) return;
    unsigned n = need / sizeof(HMODULE);
    for (unsigned i = 0; i < n; i++) {
        wchar_t path[MAX_PATH] = {};
        if (!GetModuleFileNameExW(GetCurrentProcess(), mods[i], path, MAX_PATH)) continue;
        const wchar_t *base = wcsrchr(path, L'\\'); base = base ? base + 1 : path;
        if (wcsstr(base, L"TegraGpu") || wcsstr(base, L"libvulkan") || wcsstr(base, L"d3d11") || wcsstr(base, L"dxgi"))
            printf("LOAD  %ls\n", path);
    }
}

struct AdapterChoice {
    IDXGIAdapter1 *adapter = nullptr;
    DXGI_ADAPTER_DESC1 desc = {};
};

static AdapterChoice pick_adapter(void)
{
    AdapterChoice out;
    IDXGIFactory1 *factory = nullptr;
    HRESULT hr = CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void **)&factory);
    printf("DXGI  CreateDXGIFactory1 hr=0x%08lx\n", (unsigned long)hr);
    if (FAILED(hr) || !factory) return out;
    for (UINT i = 0; ; i++) {
        IDXGIAdapter1 *a = nullptr;
        if (factory->EnumAdapters1(i, &a) == DXGI_ERROR_NOT_FOUND) break;
        if (!a) break;
        DXGI_ADAPTER_DESC1 d = {};
        if (SUCCEEDED(a->GetDesc1(&d))) {
            printf("ADAPTER %u luid=%08lx:%08lx flags=0x%08lx vram=%lluMB  %ls\n", i,
                   (unsigned long)d.AdapterLuid.HighPart, (unsigned long)d.AdapterLuid.LowPart,
                   (unsigned long)d.Flags, (unsigned long long)(d.DedicatedVideoMemory >> 20), d.Description);
            if (!out.adapter && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                out.adapter = a; out.desc = d; continue;
            }
        }
        a->Release();
    }
    factory->Release();
    if (out.adapter)
        printf("SELECTED luid=%08lx:%08lx  %ls\n",
               (unsigned long)out.desc.AdapterLuid.HighPart, (unsigned long)out.desc.AdapterLuid.LowPart,
               out.desc.Description);
    return out;
}

static HRESULT create_hw_device(IDXGIAdapter1 *adapter, ID3D11Device **dev, ID3D11DeviceContext **ctx,
                                D3D_FEATURE_LEVEL *got)
{
    D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    D3D_FEATURE_LEVEL local = D3D_FEATURE_LEVEL_1_0_CORE;
    HRESULT hr = D3D11CreateDevice((IDXGIAdapter *)adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0,
                                   levels, 3, D3D11_SDK_VERSION, dev, &local, ctx);
    if (got) *got = local;
    return hr;
}

static HRESULT make_rt(ID3D11Device *dev, UINT w, UINT h, ID3D11Texture2D **tex, ID3D11RenderTargetView **rtv)
{
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = w; td.Height = h; td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_RENDER_TARGET;
    HRESULT hr = dev->CreateTexture2D(&td, nullptr, tex);
    if (FAILED(hr)) return hr;
    hr = dev->CreateRenderTargetView(*tex, nullptr, rtv);
    if (FAILED(hr)) { (*tex)->Release(); *tex = nullptr; }
    return hr;
}

static HRESULT read_center(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex,
                           unsigned char out[4])
{
    D3D11_TEXTURE2D_DESC td = {};
    tex->GetDesc(&td);
    D3D11_TEXTURE2D_DESC sd = td;
    sd.Usage = D3D11_USAGE_STAGING; sd.BindFlags = 0; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    sd.MiscFlags = 0;
    ID3D11Texture2D *stage = nullptr;
    HRESULT hr = dev->CreateTexture2D(&sd, nullptr, &stage);
    if (FAILED(hr)) return hr;
    ctx->CopyResource(stage, tex);
    ctx->Flush();
    D3D11_MAPPED_SUBRESOURCE m = {};
    hr = ctx->Map(stage, 0, D3D11_MAP_READ, 0, &m);
    if (SUCCEEDED(hr)) {
        const unsigned char *src = (const unsigned char *)m.pData + (td.Height / 2) * m.RowPitch + (td.Width / 2) * 4;
        memcpy(out, src, 4);
        ctx->Unmap(stage, 0);
    }
    stage->Release();
    return hr;
}

static bool approx(int actual, int expected, int tol = 4)
{
    return abs(actual - expected) <= tol;
}

struct TestVertex { float pos[2]; float col[4]; float uv[2]; };

static HRESULT make_vb_layout(ID3D11Device *dev, ID3D11InputLayout **layout, ID3D11Buffer **vb)
{
    D3D11_INPUT_ELEMENT_DESC elems[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    HRESULT hr = dev->CreateInputLayout(elems, 3, g_ec_vs_vb, sizeof(g_ec_vs_vb), layout);
    if (FAILED(hr)) return hr;
    TestVertex verts[3] = {
        { { -1.0f, -1.0f }, { 0.25f, 0.5f, 0.75f, 1.0f }, { 0.0f, 1.0f } },
        { {  3.0f, -1.0f }, { 0.25f, 0.5f, 0.75f, 1.0f }, { 2.0f, 1.0f } },
        { { -1.0f,  3.0f }, { 0.25f, 0.5f, 0.75f, 1.0f }, { 0.0f, -1.0f } },
    };
    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = sizeof(verts); bd.Usage = D3D11_USAGE_IMMUTABLE; bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA init = {}; init.pSysMem = verts;
    hr = dev->CreateBuffer(&bd, &init, vb);
    if (FAILED(hr)) { (*layout)->Release(); *layout = nullptr; }
    return hr;
}

static void report_pixel(const char *tag, const unsigned char p[4], int b, int g, int r)
{
    bool ok = approx(p[0], b) && approx(p[1], g) && approx(p[2], r) && p[3] == 255;
    if (ok) { g_pass++; printf("PASS  %s BGRA=%u,%u,%u,%u (expect %d,%d,%d,255)\n", tag, p[0], p[1], p[2], p[3], b, g, r); }
    else { g_fail++; printf("FAIL  %s BGRA=%u,%u,%u,%u (expect %d,%d,%d,255)\n", tag, p[0], p[1], p[2], p[3], b, g, r); }
}

static void test_info(void)
{
    printf("\n=== info ===\n");
    AdapterChoice c = pick_adapter();
    if (!c.adapter) { g_fail++; printf("FAIL  no hardware adapter\n"); return; }
    ID3D11Device *dev = nullptr; ID3D11DeviceContext *ctx = nullptr; D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_1_0_CORE;
    HRESULT hr = create_hw_device(c.adapter, &dev, &ctx, &fl);
    check_hr("D3D11CreateDevice(info)", hr);
    if (dev) {
        printf("INFO  feature=0x%04x\n", (unsigned)fl);
        IDXGIDevice *dxdev = nullptr;
        if (SUCCEEDED(dev->QueryInterface(__uuidof(IDXGIDevice), (void **)&dxdev)) && dxdev) {
            IDXGIAdapter *ad = nullptr;
            if (SUCCEEDED(dxdev->GetAdapter(&ad)) && ad) {
                DXGI_ADAPTER_DESC d = {};
                ad->GetDesc(&d);
                printf("INFO  device adapter: %ls  vendor=0x%04x device=0x%04x\n", d.Description, d.VendorId, d.DeviceId);
                ad->Release();
            }
            dxdev->Release();
        }
        dev->Release();
    }
    if (ctx) ctx->Release();
    print_loaded_modules();
}

static void test_basic(void)
{
    printf("\n=== basic (device + RT clear + readback) ===\n");
    AdapterChoice c = pick_adapter();
    if (!c.adapter) { g_fail++; printf("FAIL  no hardware adapter\n"); return; }
    ID3D11Device *dev = nullptr; ID3D11DeviceContext *ctx = nullptr; D3D_FEATURE_LEVEL fl;
    HRESULT hr = create_hw_device(c.adapter, &dev, &ctx, &fl);
    check_hr("D3D11CreateDevice(basic)", hr);
    if (!dev || !ctx) { if (dev) dev->Release(); if (ctx) ctx->Release(); c.adapter->Release(); return; }
    printf("INFO  feature=0x%04x\n", (unsigned)fl);
    ID3D11Texture2D *tex = nullptr; ID3D11RenderTargetView *rtv = nullptr;
    hr = make_rt(dev, 256, 256, &tex, &rtv);
    check_hr("CreateTexture2D(256x256 BGRA8)", hr);
    if (SUCCEEDED(hr)) {
        const float color[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
        ctx->ClearRenderTargetView(rtv, color);
        ctx->Flush();
        unsigned char p[4] = {};
        hr = read_center(dev, ctx, tex, p);
        check_hr("readback(basic)", hr);
        report_pixel("clear(0.25,0.5,0.75)", p, 191, 128, 64);
        rtv->Release();
        tex->Release();
    }
    dev->Release(); ctx->Release(); c.adapter->Release();
}

static void test_draw(void)
{
    printf("\n=== draw (VS/PS shader, fullscreen triangle) ===\n");
    AdapterChoice c = pick_adapter();
    if (!c.adapter) { g_fail++; printf("FAIL  no hardware adapter\n"); return; }
    ID3D11Device *dev = nullptr; ID3D11DeviceContext *ctx = nullptr; D3D_FEATURE_LEVEL fl;
    HRESULT hr = create_hw_device(c.adapter, &dev, &ctx, &fl);
    check_hr("D3D11CreateDevice(draw)", hr);
    if (!dev || !ctx) { if (dev) dev->Release(); if (ctx) ctx->Release(); c.adapter->Release(); return; }
    printf("INFO  feature=0x%04x\n", (unsigned)fl);
    ID3D11VertexShader *vs = nullptr; ID3D11PixelShader *ps = nullptr;
    ID3D11InputLayout *layout = nullptr; ID3D11Buffer *vb = nullptr;
    D3D11_RASTERIZER_DESC rsd = {};
    rsd.FillMode = D3D11_FILL_SOLID; rsd.CullMode = D3D11_CULL_NONE; rsd.DepthClipEnable = TRUE;
    ID3D11RasterizerState *rs = nullptr;
    hr = dev->CreateVertexShader(g_ec_vs_vb, sizeof(g_ec_vs_vb), nullptr, &vs);
    check_hr("CreateVertexShader(vs_5_0 VB)", hr);
    hr = dev->CreatePixelShader(g_ec_ps_solid, sizeof(g_ec_ps_solid), nullptr, &ps);
    check_hr("CreatePixelShader(ps_5_0 solid)", hr);
    check_hr("CreateInputLayout", make_vb_layout(dev, &layout, &vb));
    check_hr("CreateRasterizerState(cull none)", dev->CreateRasterizerState(&rsd, &rs));
    ID3D11Texture2D *tex = nullptr; ID3D11RenderTargetView *rtv = nullptr;
    hr = make_rt(dev, 256, 256, &tex, &rtv);
    check_hr("CreateTexture2D(draw RT)", hr);
    if (SUCCEEDED(hr) && vs && ps && layout && vb) {
        const float black[4] = { 0, 0, 0, 1 };
        ctx->ClearRenderTargetView(rtv, black);
        ID3D11RenderTargetView *rtvs[1] = { rtv };
        ctx->OMSetRenderTargets(1, rtvs, nullptr);
        D3D11_VIEWPORT vp = { 0, 0, 256, 256, 0, 1 };
        ctx->RSSetViewports(1, &vp);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetInputLayout(layout);
        if (rs) ctx->RSSetState(rs);
        UINT stride = sizeof(TestVertex), offset = 0;
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        ctx->VSSetShader(vs, nullptr, 0);
        ctx->PSSetShader(ps, nullptr, 0);
        ctx->Draw(3, 0);
        ctx->Flush();
        unsigned char p[4] = {};
        hr = read_center(dev, ctx, tex, p);
        check_hr("readback(draw)", hr);
        report_pixel("draw solid color", p, 191, 128, 64);
    }
    if (vb) vb->Release(); if (layout) layout->Release();
    if (rs) rs->Release();
    if (vs) vs->Release(); if (ps) ps->Release();
    if (rtv) rtv->Release(); if (tex) tex->Release();
    dev->Release(); ctx->Release(); c.adapter->Release();
}

static void test_texture(void)
{
    printf("\n=== texture (SRV + sampler + pixel shader sample) ===\n");
    AdapterChoice c = pick_adapter();
    if (!c.adapter) { g_fail++; printf("FAIL  no hardware adapter\n"); return; }
    ID3D11Device *dev = nullptr; ID3D11DeviceContext *ctx = nullptr; D3D_FEATURE_LEVEL fl;
    HRESULT hr = create_hw_device(c.adapter, &dev, &ctx, &fl);
    check_hr("D3D11CreateDevice(texture)", hr);
    if (!dev || !ctx) { if (dev) dev->Release(); if (ctx) ctx->Release(); c.adapter->Release(); return; }
    printf("INFO  feature=0x%04x\n", (unsigned)fl);
    ID3D11VertexShader *vs = nullptr; ID3D11PixelShader *ps = nullptr;
    ID3D11InputLayout *layout = nullptr; ID3D11Buffer *vb = nullptr;
    D3D11_RASTERIZER_DESC rsd = {};
    rsd.FillMode = D3D11_FILL_SOLID; rsd.CullMode = D3D11_CULL_NONE; rsd.DepthClipEnable = TRUE;
    ID3D11RasterizerState *rs = nullptr;
    check_hr("CreateVertexShader(texture VB)", dev->CreateVertexShader(g_ec_vs_vb, sizeof(g_ec_vs_vb), nullptr, &vs));
    check_hr("CreatePixelShader(ps_5_0 tex)", dev->CreatePixelShader(g_ec_ps_tex, sizeof(g_ec_ps_tex), nullptr, &ps));
    check_hr("CreateInputLayout(texture)", make_vb_layout(dev, &layout, &vb));
    check_hr("CreateRasterizerState(texture cull none)", dev->CreateRasterizerState(&rsd, &rs));

    unsigned char pixels[4 * 4 * 4];
    for (int i = 0; i < 16; i++) { pixels[i * 4 + 0] = 64; pixels[i * 4 + 1] = 128; pixels[i * 4 + 2] = 191; pixels[i * 4 + 3] = 255; }
    D3D11_TEXTURE2D_DESC id = {};
    id.Width = 4; id.Height = 4; id.MipLevels = 1; id.ArraySize = 1;
    id.Format = DXGI_FORMAT_R8G8B8A8_UNORM; id.SampleDesc.Count = 1;
    id.Usage = D3D11_USAGE_IMMUTABLE; id.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init = {}; init.pSysMem = pixels; init.SysMemPitch = 4 * 4;
    ID3D11Texture2D *src = nullptr;
    check_hr("CreateTexture2D(RGBA8 4x4)", dev->CreateTexture2D(&id, &init, &src));
    ID3D11ShaderResourceView *srv = nullptr;
    if (src) check_hr("CreateShaderResourceView", dev->CreateShaderResourceView(src, nullptr, &srv));

    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    ID3D11SamplerState *samp = nullptr;
    check_hr("CreateSamplerState", dev->CreateSamplerState(&sd, &samp));

    ID3D11Texture2D *tex = nullptr; ID3D11RenderTargetView *rtv = nullptr;
    hr = make_rt(dev, 256, 256, &tex, &rtv);
    check_hr("CreateTexture2D(texture RT)", hr);
    if (SUCCEEDED(hr) && vs && ps && srv && samp && layout && vb) {
        const float black[4] = { 0, 0, 0, 1 };
        ctx->ClearRenderTargetView(rtv, black);
        ID3D11RenderTargetView *rtvs[1] = { rtv };
        ctx->OMSetRenderTargets(1, rtvs, nullptr);
        D3D11_VIEWPORT vp = { 0, 0, 256, 256, 0, 1 };
        ctx->RSSetViewports(1, &vp);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetInputLayout(layout);
        if (rs) ctx->RSSetState(rs);
        UINT stride = sizeof(TestVertex), offset = 0;
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        ctx->VSSetShader(vs, nullptr, 0);
        ctx->PSSetShader(ps, nullptr, 0);
        ctx->PSSetShaderResources(0, 1, &srv);
        ctx->PSSetSamplers(0, 1, &samp);
        ctx->Draw(3, 0);
        ctx->Flush();
        unsigned char p[4] = {};
        hr = read_center(dev, ctx, tex, p);
        check_hr("readback(texture)", hr);
        report_pixel("texture sample solid", p, 191, 128, 64);
    }
    if (samp) samp->Release(); if (srv) srv->Release(); if (src) src->Release();
    if (vb) vb->Release(); if (layout) layout->Release();
    if (rs) rs->Release();
    if (vs) vs->Release(); if (ps) ps->Release();
    if (rtv) rtv->Release(); if (tex) tex->Release();
    dev->Release(); ctx->Release(); c.adapter->Release();
}

static void test_compute(void)
{
    printf("\n=== compute (RWStructuredBuffer CS 5.0) ===\n");
    AdapterChoice c = pick_adapter();
    if (!c.adapter) { g_fail++; printf("FAIL  no hardware adapter\n"); return; }
    ID3D11Device *dev = nullptr; ID3D11DeviceContext *ctx = nullptr; D3D_FEATURE_LEVEL fl;
    HRESULT hr = create_hw_device(c.adapter, &dev, &ctx, &fl);
    check_hr("D3D11CreateDevice(compute)", hr);
    if (!dev || !ctx) { if (dev) dev->Release(); if (ctx) ctx->Release(); c.adapter->Release(); return; }
    printf("INFO  feature=0x%04x\n", (unsigned)fl);
    ID3D11ComputeShader *cs = nullptr;
    check_hr("CreateComputeShader(cs_5_0)", dev->CreateComputeShader(g_ec_cs, sizeof(g_ec_cs), nullptr, &cs));
    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = 4; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED; bd.StructureByteStride = 4;
    ID3D11Buffer *buf = nullptr, *stage = nullptr;
    check_hr("CreateBuffer(UAV structured)", dev->CreateBuffer(&bd, nullptr, &buf));
    D3D11_BUFFER_DESC stb = bd; stb.Usage = D3D11_USAGE_STAGING; stb.BindFlags = 0; stb.CPUAccessFlags = D3D11_CPU_ACCESS_READ; stb.MiscFlags = 0;
    if (buf) check_hr("CreateBuffer(staging)", dev->CreateBuffer(&stb, nullptr, &stage));
    ID3D11UnorderedAccessView *uav = nullptr;
    if (buf) {
        D3D11_UNORDERED_ACCESS_VIEW_DESC ud = {};
        ud.Format = DXGI_FORMAT_UNKNOWN; ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER; ud.Buffer.NumElements = 1;
        check_hr("CreateUnorderedAccessView", dev->CreateUnorderedAccessView(buf, &ud, &uav));
    }
    if (cs && buf && stage && uav) {
        ID3D11UnorderedAccessView *uavs[1] = { uav };
        ctx->CSSetShader(cs, nullptr, 0);
        ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
        ctx->Dispatch(1, 1, 1);
        ctx->Flush();
        ctx->CopyResource(stage, buf);
        D3D11_MAPPED_SUBRESOURCE m = {};
        hr = ctx->Map(stage, 0, D3D11_MAP_READ, 0, &m);
        check_hr("Map(compute result)", hr);
        if (SUCCEEDED(hr)) {
            unsigned int value = *(const unsigned int *)m.pData;
            ctx->Unmap(stage, 0);
            if (value == 0x12345678u) { g_pass++; printf("PASS  compute value=0x%08x\n", value); }
            else { g_fail++; printf("FAIL  compute value=0x%08x (expect 0x12345678)\n", value); }
        }
    }
    if (uav) uav->Release(); if (buf) buf->Release(); if (stage) stage->Release();
    if (cs) cs->Release();
    dev->Release(); ctx->Release(); c.adapter->Release();
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcW(hwnd, msg, w, l);
}

static void test_present(void)
{
    printf("\n=== present (HWND + DXGI swapchain) ===\n");
    AdapterChoice c = pick_adapter();
    if (!c.adapter) { g_fail++; printf("FAIL  no hardware adapter\n"); return; }

    WNDCLASSW wc = {};
    wc.lpfnWndProc = wnd_proc; wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"EcD3D11TestWnd"; wc.hCursor = LoadCursorW(nullptr, (LPCWSTR)MAKEINTRESOURCEW(32512));
    RegisterClassW(&wc);
    RECT rc = { 0, 0, 480, 270 };
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"ARM64EC D3D11 test", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top,
                                nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) { g_fail++; printf("FAIL  CreateWindowExW err=%lu\n", GetLastError()); c.adapter->Release(); return; }
    ShowWindow(hwnd, SW_SHOW); UpdateWindow(hwnd);

    DXGI_SWAP_CHAIN_DESC scd = {};
    scd.BufferCount = 2;
    scd.BufferDesc.Width = 480; scd.BufferDesc.Height = 270;
    scd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    scd.BufferDesc.RefreshRate.Numerator = 60; scd.BufferDesc.RefreshRate.Denominator = 1;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.OutputWindow = hwnd;
    scd.SampleDesc.Count = 1;
    scd.Windowed = TRUE;
    scd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    ID3D11Device *dev = nullptr; ID3D11DeviceContext *ctx = nullptr; IDXGISwapChain *sc = nullptr;
    D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_1_0_CORE;
    HRESULT hr = D3D11CreateDeviceAndSwapChain((IDXGIAdapter *)c.adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0,
                                               levels, 3, D3D11_SDK_VERSION, &scd, &sc, &dev, &fl, &ctx);
    check_hr("D3D11CreateDeviceAndSwapChain", hr);
    if (SUCCEEDED(hr) && dev && ctx && sc) {
        printf("INFO  feature=0x%04x\n", (unsigned)fl);
        ID3D11Texture2D *bb = nullptr;
        hr = sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void **)&bb);
        check_hr("SwapChain::GetBuffer(0)", hr);
        ID3D11RenderTargetView *rtv = nullptr;
        if (bb) { hr = dev->CreateRenderTargetView(bb, nullptr, &rtv); check_hr("CreateRenderTargetView(backbuffer)", hr); }
        D3D11_VIEWPORT vp = { 0, 0, 480, 270, 0, 1 };
        ctx->RSSetViewports(1, &vp);
        LARGE_INTEGER freq, t0, t1;
        QueryPerformanceFrequency(&freq); QueryPerformanceCounter(&t0);
        const int frames = 90;
        HRESULT last = S_OK;
        for (int i = 0; i < frames; i++) {
            float t = (float)i / (float)frames;
            const float color[4] = { 0.1f + 0.5f * t, 0.2f, 0.7f - 0.4f * t, 1.0f };
            if (rtv) {
                ID3D11RenderTargetView *rtvs[1] = { rtv };
                ctx->OMSetRenderTargets(1, rtvs, nullptr);
                ctx->ClearRenderTargetView(rtv, color);
            }
            last = sc->Present(1, 0);
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
            if (FAILED(last)) break;
        }
        QueryPerformanceCounter(&t1);
        double sec = (double)(t1.QuadPart - t0.QuadPart) / (double)freq.QuadPart;
        if (SUCCEEDED(last)) { g_pass++; printf("PASS  present %d frames in %.2fs (%.1f fps) last=0x%08lx\n", frames, sec, frames / (sec > 0.001 ? sec : 0.001), (unsigned long)last); }
        else { g_fail++; printf("FAIL  present last=0x%08lx after %.2fs\n", (unsigned long)last, sec); }
        if (rtv) rtv->Release();
        if (bb) bb->Release();
    }
    if (sc) sc->Release();
    if (dev) dev->Release();
    if (ctx) ctx->Release();
    DestroyWindow(hwnd);
    c.adapter->Release();
}

static void test_stress(void)
{
    printf("\n=== stress (resource create/clear/readback loop) ===\n");
    AdapterChoice c = pick_adapter();
    if (!c.adapter) { g_fail++; printf("FAIL  no hardware adapter\n"); return; }
    ID3D11Device *dev = nullptr; ID3D11DeviceContext *ctx = nullptr; D3D_FEATURE_LEVEL fl;
    HRESULT hr = create_hw_device(c.adapter, &dev, &ctx, &fl);
    check_hr("D3D11CreateDevice(stress)", hr);
    if (!dev || !ctx) { if (dev) dev->Release(); if (ctx) ctx->Release(); c.adapter->Release(); return; }
    int ok = 0, bad = 0;
    LARGE_INTEGER freq, t0, t1; QueryPerformanceFrequency(&freq); QueryPerformanceCounter(&t0);
    for (int i = 0; i < 24; i++) {
        ID3D11Texture2D *tex = nullptr; ID3D11RenderTargetView *rtv = nullptr;
        hr = make_rt(dev, 512, 512, &tex, &rtv);
        if (SUCCEEDED(hr)) {
            const float color[4] = { (i % 4) * 0.25f, ((i / 4) % 4) * 0.25f, 0.5f, 1.0f };
            ctx->ClearRenderTargetView(rtv, color);
            ctx->Flush();
            unsigned char p[4] = {};
            hr = read_center(dev, ctx, tex, p);
            if (SUCCEEDED(hr)) ok++; else bad++;
            rtv->Release(); tex->Release();
        } else bad++;
    }
    QueryPerformanceCounter(&t1);
    double sec = (double)(t1.QuadPart - t0.QuadPart) / (double)freq.QuadPart;
    if (bad == 0) { g_pass++; printf("PASS  stress %d/24 iterations in %.2fs (%.1f iter/s)\n", ok, sec, ok / (sec > 0.001 ? sec : 0.001)); }
    else { g_fail++; printf("FAIL  stress ok=%d bad=%d in %.2fs\n", ok, bad, sec); }
    dev->Release(); ctx->Release(); c.adapter->Release();
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    const char *mode = argc > 1 ? argv[1] : "all";
    printf("=== EC D3D11 suite (x64) mode=%s ===\n", mode);
    if (!strcmp(mode, "info")) test_info();
    else if (!strcmp(mode, "basic")) test_basic();
    else if (!strcmp(mode, "draw")) test_draw();
    else if (!strcmp(mode, "texture")) test_texture();
    else if (!strcmp(mode, "compute")) test_compute();
    else if (!strcmp(mode, "present")) test_present();
    else if (!strcmp(mode, "stress")) test_stress();
    else if (!strcmp(mode, "all")) {
        test_info(); test_basic(); test_draw(); test_texture(); test_compute(); test_present(); test_stress();
    } else { printf("unknown mode\n"); return 2; }
    printf("=== SUMMARY pass=%d fail=%d ===\n", g_pass, g_fail);
    print_loaded_modules();
    return g_fail ? 1 : 0;
}
