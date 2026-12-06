#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#define DIRECTDRAW_VERSION 0x0700
#define DIRECT3D_VERSION 0x0700
#include <windows.h>
#include <objbase.h>
#include <ddraw.h>
#include <d3d.h>

static HANDLE log_file;
static DDPIXELFORMAT z_format;
static unsigned int texture_count;

static HRESULT report(const char *name, HRESULT value)
{
    char line[150];
    DWORD written;
    wsprintfA(line, "%s -> %08lX\r\n", name, value);
    WriteFile(log_file, line, lstrlenA(line), &written, NULL);
    return value;
}

static HRESULT WINAPI inspect_depth(DDPIXELFORMAT *format, void *unused)
{
    (void)unused;
    report("Depth format flags", format->dwFlags);
    report("Depth format bits", format->dwZBufferBitDepth);
    if (!z_format.dwSize && (format->dwFlags & DDPF_ZBUFFER) && format->dwZBufferBitDepth == 16)
        z_format = *format;
    return D3DENUMRET_OK;
}

static HRESULT WINAPI inspect_texture(DDPIXELFORMAT *format, void *unused)
{
    (void)unused;
    ++texture_count;
    report("Texture format flags", format->dwFlags);
    report("Texture format bit count", format->dwRGBBitCount);
    return D3DENUMRET_OK;
}

static void test_mode(HWND window, BOOL split_cooperation)
{
    IDirectDraw *draw = NULL;
    IDirectDraw4 *draw4 = NULL;
    IDirect3D3 *d3d = NULL;
    IDirect3DDevice3 *device = NULL;
    IDirectDrawSurface4 *primary = NULL, *back = NULL, *depth = NULL;
    DDSURFACEDESC2 desc;
    DDSCAPS2 caps;
    DWORD cooperation = DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN;
    ZeroMemory(&desc, sizeof(desc));
    ZeroMemory(&caps, sizeof(caps));
    z_format.dwSize = 0;
    texture_count = 0;

    report("Split cooperation test", split_cooperation);
    if (FAILED(report("CoCreateInstance", CoCreateInstance(
            &CLSID_DirectDraw, NULL, CLSCTX_INPROC_SERVER, &IID_IDirectDraw, (void **)&draw))))
        goto cleanup;
    if (FAILED(report("Initialize", IDirectDraw_Initialize(draw, NULL))))
        goto cleanup;
    if (FAILED(report("QueryInterface DD4", IDirectDraw_QueryInterface(draw, &IID_IDirectDraw4, (void **)&draw4))))
        goto cleanup;
    if (FAILED(report("QueryInterface D3D3", IDirectDraw_QueryInterface(draw, &IID_IDirect3D3, (void **)&d3d))))
        goto cleanup;
    if (split_cooperation) {
        if (FAILED(report("SetCooperativeLevel focus", IDirectDraw4_SetCooperativeLevel(draw4, window, DDSCL_SETFOCUSWINDOW))))
            goto cleanup;
        if (FAILED(report("SetCooperativeLevel device window", IDirectDraw4_SetCooperativeLevel(draw4, NULL, cooperation | DDSCL_CREATEDEVICEWINDOW))))
            goto cleanup;
    } else if (FAILED(report("SetCooperativeLevel fullscreen", IDirectDraw4_SetCooperativeLevel(draw4, window, cooperation)))) {
        goto cleanup;
    }
    if (FAILED(report("SetDisplayMode 640x480x16", IDirectDraw4_SetDisplayMode(draw4, 640, 480, 16, 0, 0))))
        goto cleanup;

    desc.dwSize = sizeof(desc);
    desc.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    desc.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_COMPLEX | DDSCAPS_FLIP | DDSCAPS_3DDEVICE;
    desc.dwBackBufferCount = 1;
    if (FAILED(report("CreateSurface primary flip chain", IDirectDraw4_CreateSurface(draw4, &desc, &primary, NULL))))
        goto cleanup;
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    if (FAILED(report("GetAttachedSurface back buffer", IDirectDrawSurface4_GetAttachedSurface(primary, &caps, &back))))
        goto cleanup;

    report("EnumZBufferFormats HAL", IDirect3D3_EnumZBufferFormats(d3d, &IID_IDirect3DHALDevice, inspect_depth, NULL));
    if (z_format.dwSize) {
        ZeroMemory(&desc, sizeof(desc));
        desc.dwSize = sizeof(desc);
        desc.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
        desc.dwWidth = 640;
        desc.dwHeight = 480;
        desc.ddsCaps.dwCaps = DDSCAPS_ZBUFFER | DDSCAPS_VIDEOMEMORY;
        desc.ddpfPixelFormat = z_format;
        if (SUCCEEDED(report("CreateSurface 16-bit depth", IDirectDraw4_CreateSurface(draw4, &desc, &depth, NULL))))
            report("AddAttachedSurface depth", IDirectDrawSurface4_AddAttachedSurface(back, depth));
    }
    if (SUCCEEDED(report("IDirect3D3::CreateDevice HAL",
                        IDirect3D3_CreateDevice(d3d, &IID_IDirect3DHALDevice, back, &device, NULL)))) {
        report("EnumTextureFormats", IDirect3DDevice3_EnumTextureFormats(device, inspect_texture, NULL));
        report("Texture format count", texture_count);
    }

cleanup:
    if (device)
        IDirect3DDevice3_Release(device);
    if (depth)
        IDirectDrawSurface4_Release(depth);
    if (back)
        IDirectDrawSurface4_Release(back);
    if (primary)
        IDirectDrawSurface4_Release(primary);
    if (d3d)
        IDirect3D3_Release(d3d);
    if (draw4) {
        IDirectDraw4_RestoreDisplayMode(draw4);
        IDirectDraw4_SetCooperativeLevel(draw4, window, DDSCL_NORMAL);
        IDirectDraw4_Release(draw4);
    }
    if (draw)
        IDirectDraw_Release(draw);
}

void entry(void)
{
    log_file = CreateFileA("DXMODE.TXT", GENERIC_WRITE, FILE_SHARE_READ, NULL,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (log_file == INVALID_HANDLE_VALUE)
        ExitProcess(1);
    HWND window = CreateWindowA("STATIC", "Direct3D Mode Probe", WS_POPUP | WS_VISIBLE,
                                0, 0, 640, 480, NULL, NULL, GetModuleHandleA(NULL), NULL);
    report("CreateWindow", window ? 0 : (HRESULT)GetLastError());
    HRESULT com = report("CoInitialize", CoInitialize(NULL));
    if (window && SUCCEEDED(com)) {
        SetForegroundWindow(window);
        test_mode(window, TRUE);
        test_mode(window, FALSE);
    }
    if (SUCCEEDED(com))
        CoUninitialize();
    if (window)
        DestroyWindow(window);
    CloseHandle(log_file);
    ExitProcess(0);
}
