// A stand-in for a Windows port with GTA VI in it: a window, a phone and a games console that are drawn like GTA's, and
// a player who does what a script says. It loads mods\rock-hard.dll. Runs on Windows, or under Wine (run.sh).
//   fake_port <script>    a line is a step: see step() below
#define NOMINMAX
#include <windows.h>
#include <directx/d3d12.h>
#include <dxgi1_4.h>
#include <d3dcompiler.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include "fake_phone.h"
#include "../../mod/src/win/gpu.h"          // only for the ids and small helpers
__CRT_UUID_DECL(ID3D12DescriptorHeap, 0x8efb471d, 0x616c, 0x4f49, 0x90, 0xf7, 0x12, 0x7b, 0xb7, 0x63, 0xfa, 0x51)
__CRT_UUID_DECL(ID3D12RootSignature, 0xc54a6b66, 0x72df, 0x4ee8, 0x8b, 0xe5, 0xa9, 0x46, 0xa1, 0x42, 0x92, 0x14)
__CRT_UUID_DECL(ID3D12PipelineState, 0x765a30f3, 0xf624, 0x4c6f, 0xa8, 0x28, 0xac, 0xe9, 0x48, 0x62, 0x24, 0x45)
#define OK(x) do { HRESULT h_ = (x); if (FAILED(h_)) { std::printf("FAIL %s: %08lx\n", #x, (unsigned long)h_); std::exit(1); } } while (0)
extern "C" __declspec(dllimport) HRESULT GameInputCreate(void**);

static UINT W = 1280, H = 720;
static ID3D12Device* dev; static ID3D12CommandQueue* q; static IDXGISwapChain3* sc;
static bool phone_out = false, console_on = false, old_barriers = false; static int chosen = 0;
static double sway = 0; static bool across = false; static int pause = std::getenv("RH_PAUSE") ? std::atoi(std::getenv("RH_PAUSE")) : 12;   // ms between two frames
static std::string now_log;
static std::string mod_log() { std::ifstream f("mods\\rock-hard.log", std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }
static int passed = 0, failed = 0; static size_t from = 0;
static void check(const std::string& what, bool ok) { ok ? ++passed : ++failed; std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what.c_str()); }

static uint8_t console_px(uint32_t x, uint32_t y) {      // the console's menu: white over "Games", around the chosen game and under it
    const int c = chosen; if (c < 0) return 60;
    if (y < 7 && x >= 100 && x < 232) return 250;
    const uint32_t a = 28 + uint32_t(c) * 667, b = a + 658;
    if (x >= a && x < b && (y >= 2040 || (y >= 1588 && y < 1596) || (y >= 1998 && y < 2004))) return 250;
    return uint8_t(30 + (x / 9 + y / 7) % 90);
}
struct Tex { ID3D12Resource *t, *up; uint8_t* at; UINT w, h; D3D12_CPU_DESCRIPTOR_HANDLE rtv; D3D12_GPU_DESCRIPTOR_HANDLE srv; int made = -100; };
static std::vector<uint8_t> grab(ID3D12Resource* r, UINT w, UINT h, D3D12_RESOURCE_STATES was) {      // waits for the card
    ID3D12CommandAllocator* a; ID3D12GraphicsCommandList* l; ID3D12Fence* f; ID3D12Resource* b;
    OK(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&a))); OK(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, a, nullptr, IID_PPV_ARGS(&l))); OK(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&f)));
    D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_READBACK; D3D12_RESOURCE_DESC d{}; d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; const UINT p = gpu::pitch_of(w); d.Width = UINT64(p) * h; d.Height = d.DepthOrArraySize = d.MipLevels = 1; d.SampleDesc.Count = 1; d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    OK(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&b)));
    D3D12_RESOURCE_BARRIER m{}; m.Transition = {r, 0, was, D3D12_RESOURCE_STATE_COPY_SOURCE}; l->ResourceBarrier(1, &m);
    D3D12_TEXTURE_COPY_LOCATION to{}, fr{}; to.pResource = b; to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; to.PlacedFootprint.Footprint = {DXGI_FORMAT_R8G8B8A8_UNORM, w, h, 1, p}; fr.pResource = r;
    l->CopyTextureRegion(&to, 0, 0, 0, &fr, nullptr); std::swap(m.Transition.StateBefore, m.Transition.StateAfter); l->ResourceBarrier(1, &m); OK(l->Close());
    ID3D12CommandList* go[] = {l}; q->ExecuteCommandLists(1, go); q->Signal(f, 1); while (f->GetCompletedValue() < 1) Sleep(1);
    uint8_t* at; OK(b->Map(0, nullptr, reinterpret_cast<void**>(&at))); std::vector<uint8_t> px(size_t(w) * h * 4); for (UINT y = 0; y < h; ++y) std::memcpy(&px[size_t(y) * w * 4], at + size_t(y) * p, size_t(w) * 4);
    b->Release(); l->Release(); a->Release(); f->Release(); return px;
}
static void save(const std::string& name, const std::vector<uint8_t>& px, UINT w, UINT h) { if (FILE* f = std::fopen((name + ".ppm").c_str(), "wb")) { std::fprintf(f, "P6 %u %u 255\n", w, h); for (size_t i = 0; i < px.size(); i += 4) std::fwrite(&px[i], 1, 3, f); std::fclose(f); } }

// VODKA's way with the mouse: raw input, to a hidden window on a thread of its own. Nothing of it passes GTA's window.
static std::atomic<int> raw_moved{0}, raw_down{0}, raw_up{0};
static void raw_mouse() {
    std::thread([] {
        WNDCLASSW wc{}; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"raw";
        wc.lpfnWndProc = [](HWND w, UINT m, WPARAM a, LPARAM b) -> LRESULT {
            if (m == WM_INPUT) { RAWINPUT r; UINT n = sizeof r; if (GetRawInputData(HRAWINPUT(b), RID_INPUT, &r, &n, sizeof(RAWINPUTHEADER)) != UINT(-1) && r.header.dwType == RIM_TYPEMOUSE) { raw_moved += std::abs(int(r.data.mouse.lLastX)) + std::abs(int(r.data.mouse.lLastY)); if (r.data.mouse.usButtonFlags & 0x155) ++raw_down; if (r.data.mouse.usButtonFlags & 0x2AA) ++raw_up; } }
            return DefWindowProcW(w, m, a, b); };
        RegisterClassW(&wc); const HWND w = CreateWindowW(L"raw", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
        RAWINPUTDEVICE d{1, 2, RIDEV_INPUTSINK, w}; if (!RegisterRawInputDevices(&d, 1, sizeof d)) std::printf("FAIL raw input\n");
        MSG m; while (GetMessageW(&m, nullptr, 0, 0) > 0) DispatchMessageW(&m);
    }).detach();
}

int main(int argc, char** argv) {
    fake_phone::make_image(std::getenv("RH_BUILD") ? uint32_t(std::atoi(std::getenv("RH_BUILD"))) : natives::BUILD); fake_phone::script();
    raw_mouse();
    setvbuf(stdout, nullptr, _IONBF, 0);
    old_barriers = std::getenv("RH_OLD") != nullptr;
    void* title_input = nullptr; GameInputCreate(&title_input);
    const auto fake_pad = reinterpret_cast<void (*)(const Pad*)>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleA("gameinput.dll"), "fake_pad")));
    HMODULE vise = std::getenv("RH_NOVISE") ? nullptr : LoadLibraryA("vise_core.dll");
    if (vise) LoadLibraryA("ViceHook.dll");
    const auto fake_phone = vise ? reinterpret_cast<void (*)(int)>(reinterpret_cast<void*>(GetProcAddress(vise, "fake_phone"))) : nullptr;
    const auto fake_tap = vise ? reinterpret_cast<void (*)()>(reinterpret_cast<void*>(GetProcAddress(vise, "fake_tap"))) : nullptr;
    if (!LoadLibraryW(L"mods\\rock-hard.dll")) { std::printf("FAIL the mod does not load: %lu\n", GetLastError()); return 1; }
    WNDCLASSW wc{}; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"port"; wc.hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_CROSS);
    static int keys_seen = 0, clicks_seen = 0;
    wc.lpfnWndProc = [](HWND w, UINT m, WPARAM a, LPARAM b) -> LRESULT { if (m == WM_KEYDOWN) ++keys_seen; if (m == WM_LBUTTONDOWN) ++clicks_seen; return DefWindowProcW(w, m, a, b); };
    RegisterClassW(&wc);
    HWND win = CreateWindowW(L"port", L"port", WS_POPUP | WS_VISIBLE, 0, 0, int(W), int(H), nullptr, nullptr, wc.hInstance, nullptr); SetForegroundWindow(win); SetFocus(win);
    OK(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev)));
    D3D12_COMMAND_QUEUE_DESC qd{}; OK(dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&q)));
    IDXGIFactory2* fac; OK(CreateDXGIFactory2(0, __uuidof(IDXGIFactory2), reinterpret_cast<void**>(&fac)));
    DXGI_SWAP_CHAIN_DESC1 sd{}; sd.Width = W; sd.Height = H; sd.Format = std::getenv("RH_TEN") ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 3; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    IDXGISwapChain1* s1; OK(fac->CreateSwapChainForHwnd(q, win, &sd, nullptr, nullptr, &s1)); OK(s1->QueryInterface(__uuidof(IDXGISwapChain3), reinterpret_cast<void**>(&sc)));
    ID3D12DescriptorHeap *rh, *sh; D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 8, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0}; OK(dev->CreateDescriptorHeap(&hd, __uuidof(ID3D12DescriptorHeap), reinterpret_cast<void**>(&rh)));
    hd = {D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0}; OK(dev->CreateDescriptorHeap(&hd, __uuidof(ID3D12DescriptorHeap), reinterpret_cast<void**>(&sh)));
    const auto cpu = [](ID3D12DescriptorHeap* h) { D3D12_CPU_DESCRIPTOR_HANDLE r; using F = void*(STDMETHODCALLTYPE*)(void*, D3D12_CPU_DESCRIPTOR_HANDLE*); reinterpret_cast<F>(gpu::table(h)[9])(h, &r); return r; };
    const auto gpuh = [](ID3D12DescriptorHeap* h) { D3D12_GPU_DESCRIPTOR_HANDLE r; using F = void*(STDMETHODCALLTYPE*)(void*, D3D12_GPU_DESCRIPTOR_HANDLE*); reinterpret_cast<F>(gpu::table(h)[10])(h, &r); return r; };
    const UINT rs = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV), ss = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    ID3D12Resource* bb[3]; for (UINT i = 0; i < 3; ++i) { OK(sc->GetBuffer(i, IID_PPV_ARGS(&bb[i]))); dev->CreateRenderTargetView(bb[i], nullptr, {cpu(rh).ptr + i * rs}); }
    Tex tex[2] = {{nullptr, nullptr, nullptr, 512, 1024, {}, {}}, {nullptr, nullptr, nullptr, 2048, 2048, {}, {}}};
    for (UINT i = 0; i < 2; ++i) {
        Tex& t = tex[i]; D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_DEFAULT; D3D12_RESOURCE_DESC d{}; d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; d.Width = t.w; d.Height = t.h; d.DepthOrArraySize = d.MipLevels = 1; d.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; d.SampleDesc.Count = 1; d.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        OK(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&t.t)));
        t.rtv = {cpu(rh).ptr + (3 + i) * rs}; dev->CreateRenderTargetView(t.t, nullptr, t.rtv); dev->CreateShaderResourceView(t.t, nullptr, {cpu(sh).ptr + i * ss}); t.srv = {gpuh(sh).ptr + i * ss};
        hp.Type = D3D12_HEAP_TYPE_UPLOAD; D3D12_RESOURCE_DESC b{}; b.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; b.Width = UINT64(t.w) * 4 * t.h; b.Height = b.DepthOrArraySize = b.MipLevels = 1; b.SampleDesc.Count = 1; b.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        OK(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &b, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&t.up))); OK(t.up->Map(0, nullptr, reinterpret_cast<void**>(&t.at)));
    }
    // One shader: a picture on four corners, as seen in perspective.
    // (No array of corners: root constants can't be indexed, and AMD's driver then draws nothing.)
    const char* hlsl = "cbuffer C:register(b0){float4 c0,c1,c2,c3;};Texture2D t:register(t0);SamplerState s:register(s0);struct V{float4 p:SV_Position;float2 u:TEXCOORD;};"
                       "V vs(uint i:SV_VertexID){V o;float4 c=i==0?c0:i==1?c1:i==2?c2:c3;float w=c.z;o.p=float4(c.xy*w,0,w);o.u=float2(i&1,i>>1);return o;}float4 ps(V v):SV_Target{float3 x=t.Sample(s,v.u).rgb;return float4(pow(x,1/2.2)*0.92+0.02,1);}";
    ID3DBlob *vs, *ps, *sig, *err = nullptr;
    if (FAILED(D3DCompile(hlsl, std::strlen(hlsl), nullptr, nullptr, nullptr, "vs", "vs_5_0", 0, 0, &vs, &err)) || FAILED(D3DCompile(hlsl, std::strlen(hlsl), nullptr, nullptr, nullptr, "ps", "ps_5_0", 0, 0, &ps, &err))) { std::printf("FAIL shader %s\n", err ? (char*)err->GetBufferPointer() : ""); return 1; }
    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0}; D3D12_ROOT_PARAMETER rp[2]{}; rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[0].Constants = {0, 0, 16}; rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp[1].DescriptorTable = {1, &range};
    D3D12_STATIC_SAMPLER_DESC sm{}; sm.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR; sm.AddressU = sm.AddressV = sm.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP; sm.MaxLOD = 9; D3D12_ROOT_SIGNATURE_DESC rd{2, rp, 1, &sm, D3D12_ROOT_SIGNATURE_FLAG_NONE};
    OK(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err)); ID3D12RootSignature* root; OK(dev->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), __uuidof(ID3D12RootSignature), reinterpret_cast<void**>(&root)));
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{}; pd.pRootSignature = root; pd.VS = {vs->GetBufferPointer(), vs->GetBufferSize()}; pd.PS = {ps->GetBufferPointer(), ps->GetBufferSize()}; pd.SampleMask = ~0u; pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; pd.BlendState.RenderTarget[0].RenderTargetWriteMask = 15; pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; pd.NumRenderTargets = 1; pd.RTVFormats[0] = sd.Format; pd.SampleDesc.Count = 1;
    ID3D12PipelineState* pso; OK(dev->CreateGraphicsPipelineState(&pd, __uuidof(ID3D12PipelineState), reinterpret_cast<void**>(&pso)));
    ID3D12CommandAllocator* al[3]; ID3D12GraphicsCommandList* list[3]; ID3D12Fence* fence; UINT64 value = 0, at[3]{};
    for (int i = 0; i < 3; ++i) { OK(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&al[i]))); OK(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, al[i], nullptr, IID_PPV_ARGS(&list[i]))); OK(list[i]->Close()); }
    OK(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
    enum { COMMON, TARGET, DEST, READ };
    const auto change = [&](ID3D12GraphicsCommandList* l, ID3D12Resource* r, int a, int b) {
        if (old_barriers || a == COMMON || b == COMMON) { const D3D12_RESOURCE_STATES s[] = {D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE}; D3D12_RESOURCE_BARRIER m{}; m.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, s[a], s[b]}; l->ResourceBarrier(1, &m); return; }
        const D3D12_BARRIER_LAYOUT y[] = {D3D12_BARRIER_LAYOUT_COMMON, D3D12_BARRIER_LAYOUT_RENDER_TARGET, D3D12_BARRIER_LAYOUT_COPY_DEST, D3D12_BARRIER_LAYOUT_SHADER_RESOURCE}; const D3D12_BARRIER_ACCESS c[] = {D3D12_BARRIER_ACCESS_COMMON, D3D12_BARRIER_ACCESS_RENDER_TARGET, D3D12_BARRIER_ACCESS_COPY_DEST, D3D12_BARRIER_ACCESS_SHADER_RESOURCE};
        D3D12_TEXTURE_BARRIER m{D3D12_BARRIER_SYNC_ALL, D3D12_BARRIER_SYNC_ALL, c[a], c[b], y[a], y[b], r, {0xffffffff, 0, 0, 0, 0, 0}, D3D12_TEXTURE_BARRIER_FLAG_NONE}; D3D12_BARRIER_GROUP g{}; g.Type = D3D12_BARRIER_TYPE_TEXTURE; g.NumBarriers = 1; g.pTextureBarriers = &m; ID3D12GraphicsCommandList7* l7; if (SUCCEEDED(l->QueryInterface(IID_PPV_ARGS(&l7)))) { l7->Barrier(1, &g); l7->Release(); } };

    std::ifstream script(argc > 1 ? argv[1] : "script.txt"); std::string line; Pad hands{}; ULONGLONG until = 0, deadline = 0; std::string wanted; bool done = false, leaked = false, pad_leaked = false; std::vector<std::pair<std::string, int>> grabs; const ULONGLONG t0 = GetTickCount64(); UINT64 frame = 0, counted = 0; ULONGLONG counted_at = t0; double fps = 0;
    const auto step = [&] {                 // true: on to the next at once
        std::istringstream in(line); std::string what; in >> what; std::string rest; std::getline(in, rest); if (!rest.empty()) rest.erase(0, 1); const int n = std::atoi(rest.c_str());
        if (what.empty() || what[0] == '#') return true;
        std::printf("%7.1f  %s\n", double(GetTickCount64() - t0) / 1000, line.c_str());
        if (what == "wait") { until = GetTickCount64() + ULONGLONG(n); return false; }
        if (what == "log") { wanted = rest; deadline = GetTickCount64() + (std::getenv("RH_PATIENCE") ? std::atoi(std::getenv("RH_PATIENCE")) : 60) * 1000; return false; }        // until the mod's log says so, after the last one found
        if (what == "phone") { phone_out = n; if (fake_phone) fake_phone(n); return true; }
        if (what == "console") { console_on = n; return true; }
        if (what == "choose") { chosen = n; tex[1].made = -100; return true; }
        if (what == "tap" && fake_tap) { fake_tap(); return true; }
        if (what == "sway") { sway = n; across = false; return true; }
        if (what == "across") { sway = n; across = true; return true; }     // the same, but only sideways
        if (what == "down" || what == "up") { keybd_event(BYTE(std::strtol(rest.c_str(), nullptr, 16)), 0, what == "up" ? KEYEVENTF_KEYUP : 0, 0); return true; }
        if (what == "nudge") { mouse_event(MOUSEEVENTF_MOVE, DWORD(n), 0, 0, 0); return true; }
        if (what == "raw") { static int m0, d0, u0; if (rest == "from here") { m0 = raw_moved; d0 = raw_down; u0 = raw_up; } else if (rest == "still") check("GTA's camera stays where it is", raw_moved == m0 && raw_down == d0); else if (rest == "moves") check("GTA's camera follows the mouse", raw_moved > m0); else check("GTA hears that a button was let go", raw_up > u0); return true; }
        if (what == "home") { fake_phone::home = n != 0; return true; }
        if (what == "focus") { fake_phone::focus = n; return true; }
        if (what == "apps") { fake_phone::apps = n; return true; }
        if (what == "icon") {                   // icon <place, or 0 for none>, of how many
            const int at = fake_phone::ours() + 1, c = fake_phone::count(); check("Rock Hard's place on the phone is " + rest + " (" + std::to_string(at) + " of " + std::to_string(c) + ")", at == n);
            check("the game's own functions were used as they should be, and all calls came through", !fake_phone::wrong && !fake_phone::locks && fake_phone::calls[0] && fake_phone::calls[3] && fake_phone::calls[4]); return true; }
        if (what == "hold" || what == "again" || what == "let") { const WPARAM k = WPARAM(std::strtol(rest.c_str(), nullptr, 16)); PostMessageW(win, what == "let" ? WM_KEYUP : WM_KEYDOWN, k, what == "hold" ? 1 : what == "again" ? 0x40000001 : LPARAM(0xC0000001)); return true; }
        if (what == "times") { const std::string t = rest.substr(rest.find(' ') + 1), l = mod_log(); int c = 0; for (size_t i = 0; (i = l.find(t, i)) != std::string::npos; i += t.size()) ++c; check("\"" + t + "\" " + std::to_string(c) + " times, not other than " + std::to_string(n), c == n); return true; }
        if (what == "press") { const WPARAM k = WPARAM(std::strtol(rest.c_str(), nullptr, 16)); PostMessageW(win, WM_KEYDOWN, k, 1); PostMessageW(win, WM_KEYUP, k, LPARAM(0xC0000001)); return true; }     // to this window alone, whoever has the focus
        if (what == "pad") { hands = {}; hands.buttons = uint32_t(n); fake_pad(&hands); return true; }
        if (what == "mouse") { int x, y; std::sscanf(rest.c_str(), "%d %d", &x, &y); mouse_event(MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE, DWORD((x * 65536 + 32768) / GetSystemMetrics(SM_CXSCREEN)), DWORD((y * 65536 + 32768) / GetSystemMetrics(SM_CYSCREEN)), 0, 0); return true; }      // as the player: the mod keeps SetCursorPos from the port
        if (what == "click") { mouse_event(n ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP, 0, 0, 0, 0); return true; }
        if (what == "save") { grabs.push_back({rest, 0}); return true; }
        if (what == "gta") { static int k0, c0; if (rest == "from here") { leaked = pad_leaked = false; k0 = keys_seen; c0 = clicks_seen; } else if (rest == "hears nothing") { check("GTA hears no key, click or button", !leaked && !pad_leaked && k0 == keys_seen && c0 == clicks_seen); if (leaked || pad_leaked || k0 != keys_seen || c0 != clicks_seen) std::printf("      keys asked for %d, pad %d, messages %d, clicks %d\n", leaked, pad_leaked, keys_seen - k0, clicks_seen - c0); } else check("GTA hears keys again", leaked); return true; }
        if (what == "shot") { std::printf("SHOT %s\n", rest.c_str()); until = GetTickCount64() + 1500; return false; }     // run.sh takes a picture of the screen
        if (what == "fps") { std::printf("      %.1f frames a second\n", fps); return true; }
        std::printf("      what?\n"); return true;
    };
    // RH_LOAD: how many times 64 MiB the card copies for each frame, as from a game that keeps it busy.
    const int load = std::getenv("RH_LOAD") ? std::atoi(std::getenv("RH_LOAD")) : 0; ID3D12Resource* heavy[2]{};
    if (load) for (auto& r : heavy) { D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_DEFAULT; D3D12_RESOURCE_DESC d{}; d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; d.Width = 64 << 20; d.Height = d.DepthOrArraySize = d.MipLevels = 1; d.SampleDesc.Count = 1; d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR; OK(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&r))); }
    // RH_BUSY: threads above the usual priority that keep the processor at work for most of each frame, as a port's do.
    for (int k = std::getenv("RH_BUSY") ? std::atoi(std::getenv("RH_BUSY")) : 0; k > 0; --k) std::thread([] { SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL); while (true) { const ULONGLONG until = GetTickCount64() + 32; while (GetTickCount64() < until) { volatile int x = 0; for (int i = 0; i < 1000; ++i) x = x + i; } Sleep(4); } }).detach();
    while (!done) {
        MSG m; while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        if (until && GetTickCount64() >= until) until = 0;
        if (!wanted.empty()) { const std::string l = mod_log(); const size_t i = l.find(wanted, from); if (i != std::string::npos) { from = i + wanted.size(); check("log: " + wanted, true); wanted.clear(); } else if (GetTickCount64() > deadline) { check("log: " + wanted, false); wanted.clear(); } }
        while (!until && wanted.empty() && grabs.empty()) { if (!std::getline(script, line)) { done = true; break; } if (!line.empty() && line.back() == '\r') line.pop_back(); step(); }
        // As a port does: the keys, by asking, and the pad through GameInput.
        for (int vk = 8; vk < 255; ++vk) if (GetAsyncKeyState(vk) & 0x8000) leaked = true;
        { void* r = nullptr; using C = HRESULT(WINAPI*)(void*, uint32_t, void*, void**); if (SUCCEEDED(reinterpret_cast<C>(gpu::table(title_input)[4])(title_input, 0x40000, nullptr, &r)) && r) { Pad p{}; reinterpret_cast<bool(WINAPI*)(void*, Pad*)>(gpu::table(r)[22])(r, &p); if (p.buttons || p.left_x != 0) pad_leaked = true; reinterpret_cast<ULONG(WINAPI*)(void*)>(gpu::table(r)[2])(r); } }
        const int i = int(frame % 3); while (fence->GetCompletedValue() < at[i]) Sleep(1);
        OK(al[i]->Reset()); OK(list[i]->Reset(al[i], nullptr)); auto* l = list[i];
        for (int k = 0; k < load; ++k) l->CopyBufferRegion(heavy[1], 0, heavy[0], 0, 64 << 20);
        const bool shown[2] = {phone_out, console_on};
        for (int k = 0; k < 2; ++k) if (shown[k]) {
            Tex& t = tex[k];
            if (k == 1 && t.made < 0) { t.made = 1; for (uint32_t y = 0; y < t.h; ++y) for (uint32_t x = 0; x < t.w; ++x) { uint8_t* o = t.at + (size_t(y) * t.w + x) * 4; o[0] = o[1] = o[2] = console_px(x, y); o[3] = 255; } }
            if (k == 0 && t.made < 0) { t.made = 1; for (uint32_t y = 0; y < t.h; ++y) for (uint32_t x = 0; x < t.w; ++x) { uint8_t* o = t.at + (size_t(y) * t.w + x) * 4; const bool app = y > 140 && x % 128 > 20 && x % 128 < 108 && y % 170 > 30 && y % 170 < 118; o[0] = app ? uint8_t(x / 3 + 60) : 40; o[1] = app ? uint8_t(y / 6 + 60) : 70; o[2] = app ? 160 : 90; o[3] = 255; } }
            change(l, t.t, frame && t.made == 2 ? READ : COMMON, DEST); D3D12_TEXTURE_COPY_LOCATION to{}, fr{}; to.pResource = t.t; fr.pResource = t.up; fr.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; fr.PlacedFootprint.Footprint = {DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, t.w, t.h, 1, t.w * 4}; l->CopyTextureRegion(&to, 0, 0, 0, &fr, nullptr); change(l, t.t, DEST, TARGET);
            const float dot[4] = {float(frame % 60) / 60, 0, 0, 1}; const D3D12_RECT spot{4, 20, 20, 36}; l->ClearRenderTargetView(t.rtv, dot, 1, &spot); change(l, t.t, TARGET, old_barriers ? COMMON : READ); if (!old_barriers) t.made = 2;
        }
        const UINT b = sc->GetCurrentBackBufferIndex(); change(l, bb[b], COMMON, TARGET); const float sky[4] = {0.45f, 0.5f, 0.42f, 1}; const D3D12_CPU_DESCRIPTOR_HANDLE rt{cpu(rh).ptr + b * rs}; l->ClearRenderTargetView(rt, sky, 0, nullptr);
        l->OMSetRenderTargets(1, &rt, FALSE, nullptr); const D3D12_VIEWPORT vp{0, 0, float(W), float(H), 0, 1}; const D3D12_RECT sr{0, 0, LONG(W), LONG(H)}; l->RSSetViewports(1, &vp); l->RSSetScissorRects(1, &sr); l->SetGraphicsRootSignature(root); l->SetPipelineState(pso); l->SetDescriptorHeaps(1, &sh); l->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        static const auto began = std::chrono::steady_clock::now(); const double tt = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(), dx = sway * std::sin(tt * 1.7), dy = across ? 0 : sway * 0.5 * std::sin(tt * 2.3);
        const float at_[2][4][3] = {{{560, 60, 1.0f}, {860, 90, 1.03f}, {520, 640, 1.0f}, {840, 690, 1.04f}}, {{140, 90, 1.0f}, {1130, 70, 1.05f}, {150, 640, 1.0f}, {1120, 660, 1.05f}}};
        for (int k = 1; k >= 0; --k) if (shown[k]) { float c[16]; for (int v = 0; v < 4; ++v) { c[v * 4] = float((at_[k][v][0] + (k ? 0 : dx)) / W * 2 - 1); c[v * 4 + 1] = float(1 - (at_[k][v][1] + (k ? 0 : dy)) / H * 2); c[v * 4 + 2] = at_[k][v][2]; c[v * 4 + 3] = 0; } l->SetGraphicsRoot32BitConstants(0, 16, c, 0); l->SetGraphicsRootDescriptorTable(1, tex[k].srv); l->DrawInstanced(4, 1, 0, 0); }
        change(l, bb[b], TARGET, COMMON); OK(l->Close()); ID3D12CommandList* go[] = {l}; q->ExecuteCommandLists(1, go); 
        for (auto& [name, k] : grabs) { save(name + "-frame", grab(bb[b], W, H, D3D12_RESOURCE_STATE_COMMON), W, H); if (phone_out) save(name + "-phone", grab(tex[0].t, 512, 1024, old_barriers ? D3D12_RESOURCE_STATE_COMMON : D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE), 512, 1024); if (console_on) save(name + "-console", grab(tex[1].t, 2048, 2048, old_barriers ? D3D12_RESOURCE_STATE_COMMON : D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE), 2048, 2048); }
        grabs.clear();
        OK(sc->Present(0, 0)); at[i] = ++value; OK(q->Signal(fence, value)); ++frame; Sleep(DWORD(pause));
        if (GetTickCount64() - counted_at > 2000) { fps = double(frame - counted) * 1000 / double(GetTickCount64() - counted_at); counted = frame; counted_at = GetTickCount64(); }
    }
    const HRESULT gone = dev->GetDeviceRemovedReason(); if (FAILED(gone)) check("the device is still there", false);
    std::printf("%d passed, %d failed\n", passed, failed); ExitProcess(failed ? 1 : 0);
}
