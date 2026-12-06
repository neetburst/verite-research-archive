#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#define DIRECTDRAW_VERSION 0x0700
#define DIRECT3D_VERSION 0x0700
#include <windows.h>
#include <objbase.h>
#include <ddraw.h>
#include <d3d.h>

static void write_line(HANDLE log, const char *line)
{
    DWORD written;
    WriteFile(log, line, lstrlenA(line), &written, NULL);
}

static HRESULT WINAPI enum_device(GUID *guid, char *description, char *name,
                                  D3DDEVICEDESC *hardware, D3DDEVICEDESC *software,
                                  void *context)
{
    HANDLE log = context;
    char line[256];
    (void)guid;
    wsprintfA(line, "%.32s (%.64s): hardware flags=%08lx color=%08lx depth=%08lx; software flags=%08lx\r\n",
              name, description, hardware->dwFlags, hardware->dwDeviceRenderBitDepth,
              hardware->dwDeviceZBufferBitDepth, software->dwFlags);
    write_line(log, line);
    return D3DENUMRET_OK;
}

static void check_interfaces(HANDLE log, IDirectDraw *draw)
{
    IDirectDraw4 *draw4 = NULL;
    IDirect3D3 *d3d = NULL;
    char line[256];
    HRESULT hr = IDirectDraw_QueryInterface(draw, &IID_IDirectDraw4, (void **)&draw4);
    wsprintfA(line, "QueryInterface IDirectDraw4: %08lx\r\n", hr);
    write_line(log, line);
    if (SUCCEEDED(hr)) {
        DDSURFACEDESC2 mode = {0};
        mode.dwSize = sizeof(mode);
        hr = IDirectDraw4_GetDisplayMode(draw4, &mode);
        wsprintfA(line, "GetDisplayMode: %08lx, %lu x %lu x %lu\r\n",
                hr, mode.dwWidth, mode.dwHeight, mode.ddpfPixelFormat.dwRGBBitCount);
        write_line(log, line);
        IDirectDraw4_Release(draw4);
    }

    hr = IDirectDraw_QueryInterface(draw, &IID_IDirect3D3, (void **)&d3d);
    wsprintfA(line, "QueryInterface IDirect3D3: %08lx\r\n", hr);
    write_line(log, line);
    if (SUCCEEDED(hr)) {
        hr = IDirect3D3_EnumDevices(d3d, enum_device, log);
        wsprintfA(line, "EnumDevices: %08lx\r\n", hr);
        write_line(log, line);
        IDirect3D3_Release(d3d);
    }
}

void entry(void)
{
    HANDLE log = CreateFileA("DXPROBE.TXT", GENERIC_WRITE, FILE_SHARE_READ,
                             NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (log == INVALID_HANDLE_VALUE)
        ExitProcess(1);
    char line[256];
    HRESULT com = CoInitialize(NULL);
    wsprintfA(line, "CoInitialize: %08lx\r\n", com);
    write_line(log, line);
    IDirectDraw *draw = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_DirectDraw, NULL, CLSCTX_INPROC_SERVER,
                                  &IID_IDirectDraw, (void **)&draw);
    wsprintfA(line, "CoCreateInstance: %08lx\r\n", hr);
    write_line(log, line);
    if (SUCCEEDED(hr)) {
        hr = IDirectDraw_Initialize(draw, NULL);
        wsprintfA(line, "IDirectDraw::Initialize: %08lx\r\n", hr);
        write_line(log, line);
        if (SUCCEEDED(hr))
            check_interfaces(log, draw);
        IDirectDraw_Release(draw);
    }
    hr = DirectDrawCreate(NULL, &draw, NULL);
    wsprintfA(line, "DirectDrawCreate: %08lx\r\n", hr);
    write_line(log, line);
    if (SUCCEEDED(hr)) {
        check_interfaces(log, draw);
        IDirectDraw_Release(draw);
    }
    if (SUCCEEDED(com))
        CoUninitialize();
    CloseHandle(log);
    ExitProcess(0);
}
