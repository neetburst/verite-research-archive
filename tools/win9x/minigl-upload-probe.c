#include <windows.h>
#include <stdint.h>

/* Preserve the binary upload-trace format used by the map-entry comparison. */
static uint32_t pending[16 * 64];
static unsigned pending_words;
static unsigned frame, bound, alignment = 4, row_length;

static void flush(void) {
    if (!pending_words)
        return;
    HANDLE trace = CreateFileA("HLGL.BIN", GENERIC_WRITE, FILE_SHARE_READ, NULL,
                               OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD written;
    if (trace != INVALID_HANDLE_VALUE) {
        SetFilePointer(trace, 0, NULL, FILE_END);
        WriteFile(trace, pending, pending_words * sizeof pending[0], &written, NULL);
        CloseHandle(trace);
    }
    pending_words = 0;
}

static void record(const uint32_t *words, DWORD size) {
    if (pending_words + size / sizeof pending[0] > sizeof pending / sizeof pending[0])
        flush();
    for (unsigned i = 0; i < size / sizeof pending[0]; ++i)
        pending[pending_words++] = words[i];
}

#define IMPORT(name) extern FARPROC ptr_##name __asm__("__imp__" #name)
#define ORIGINAL(name, type) ((type)(uintptr_t)ptr_##name)
IMPORT(glBindTexture);
IMPORT(glPixelStorei);
IMPORT(glTexImage2D);
IMPORT(glTexSubImage2D);
IMPORT(glBlendFunc);
IMPORT(wglGetProcAddress);
IMPORT(wglSwapBuffers);
IMPORT(SwapBuffers);

void WINAPI trace_bind(unsigned target, unsigned texture) {
    if (target == 0x0de1)
        bound = texture;
    ORIGINAL(glBindTexture, void (WINAPI *)(unsigned, unsigned))(target, texture);
}

void WINAPI trace_store(unsigned name, int value) {
    if (name == 0x0cf5 && (value == 1 || value == 2 || value == 4 || value == 8))
        alignment = (unsigned)value;
    if (name == 0x0cf2 && value >= 0)
        row_length = (unsigned)value;
    ORIGINAL(glPixelStorei, void (WINAPI *)(unsigned, int))(name, value);
}

static void upload(unsigned kind, unsigned target, int level, int internal, int x, int y,
                   int w, int h, unsigned format, unsigned type, const void *buf, uintptr_t caller) {
    uint32_t hash = 2166136261u, sum = 0, bytes = 0;
    if (buf && w > 0 && h > 0 && w <= 1024 && h <= 1024 && type == 0x1401) {
        const unsigned channels = format == 0x1907 || format == 0x80e0 ? 3 :
                                  format == 0x1908 || format == 0x80e1 ? 4 :
                                  format == 0x190a ? 2 : 1;
        const unsigned width = (unsigned)w * channels;
        const unsigned stride = ((row_length ? row_length * channels : width) + alignment - 1) &
                                ~(alignment - 1);
        for (int j = 0; j < h; ++j) {
            const uint8_t *row = (const uint8_t *)buf + (unsigned)j * stride;
            for (unsigned i = 0; i < width; ++i) {
                hash = (hash ^ row[i]) * 16777619u;
                sum += row[i];
            }
        }
        bytes = width * (unsigned)h;
    }
    const uint32_t words[16] = {kind, frame, bound, target, level, internal, x, y,
                                 w, h, format, type, hash, sum, bytes, caller};
    record(words, sizeof words);
}

void WINAPI trace_image(unsigned target, int level, int internal, int w, int h,
                        int border, unsigned format, unsigned type, const void *buf) {
    upload(1, target, level, internal, 0, 0, w, h, format, type, buf,
           (uintptr_t)__builtin_return_address(0));
    ORIGINAL(glTexImage2D, void (WINAPI *)(unsigned,int,int,int,int,int,unsigned,unsigned,const void *))
        (target, level, internal, w, h, border, format, type, buf);
}

void WINAPI trace_subimage(unsigned target, int level, int x, int y, int w, int h,
                           unsigned format, unsigned type, const void *buf) {
    upload(2, target, level, 0, x, y, w, h, format, type, buf,
           (uintptr_t)__builtin_return_address(0));
    ORIGINAL(glTexSubImage2D, void (WINAPI *)(unsigned,int,int,int,int,int,unsigned,unsigned,const void *))
        (target, level, x, y, w, h, format, type, buf);
}

static uint32_t blend_counts[6];

void WINAPI trace_blend(unsigned src, unsigned dst) {
    if (src == 0 && dst == 0x0300) ++blend_counts[0];
    else if (src == 0x0306 && dst == 0x0300) ++blend_counts[1];
    else if (src == 0x0306 && dst == 0) ++blend_counts[2];
    else if (src == 0x0302 && dst == 0x0303) ++blend_counts[3];
    else if (src == 0 && dst == 0x0301) ++blend_counts[4];
    else ++blend_counts[5];
    ORIGINAL(glBlendFunc, void (WINAPI *)(unsigned,unsigned))(src, dst);
}

static void next_frame(void) {
    if (++frame % 8 == 1) {
        const uint32_t words[16] = {3, frame, blend_counts[0], blend_counts[1], blend_counts[2],
                                     blend_counts[3], blend_counts[4], blend_counts[5]};
        record(words, sizeof words);
        if (frame % 64 == 1)
            flush();
        for (unsigned i = 0; i < 6; ++i)
            blend_counts[i] = 0;
    }
}

BOOL WINAPI trace_swap(HDC dc) {
    next_frame();
    return ORIGINAL(wglSwapBuffers, BOOL (WINAPI *)(HDC))(dc);
}

BOOL WINAPI trace_gdi_swap(HDC dc) {
    next_frame();
    return ORIGINAL(SwapBuffers, BOOL (WINAPI *)(HDC))(dc);
}

static FARPROC set_gamma_ext, set_gamma_nvidia, set_gamma_3dfx;

static BOOL set_gamma(FARPROC proc, HDC dc, const void *lut, uint32_t extension) {
    uint32_t hash = 2166136261u;
    if (lut) {
        const uint16_t *values = lut;
        for (unsigned i = 0; i < 768; ++i)
            hash = (hash ^ values[i]) * 16777619u;
    }
    const BOOL success = ((BOOL (WINAPI *)(HDC,const void *))(uintptr_t)proc)(dc, lut);
    const uint32_t words[16] = {5, frame, extension, hash, (uint32_t) success};
    record(words, sizeof words);
    return success;
}

static BOOL WINAPI gamma_ext(HDC dc, const void *lut) { return set_gamma(set_gamma_ext, dc, lut, 1); }
static BOOL WINAPI gamma_nvidia(HDC dc, const void *lut) { return set_gamma(set_gamma_nvidia, dc, lut, 2); }
static BOOL WINAPI gamma_3dfx(HDC dc, const void *lut) { return set_gamma(set_gamma_3dfx, dc, lut, 3); }

PROC WINAPI trace_proc(LPCSTR name) {
    FARPROC original = ORIGINAL(wglGetProcAddress, FARPROC (WINAPI *)(LPCSTR))(name);
    uint32_t words[16] = {4, frame, original != NULL};
    for (unsigned i = 0; i < 48 && name[i]; ++i)
        ((char *)(words + 3))[i] = name[i];
    record(words, sizeof words);
    if (original && !lstrcmpA(name, "wglSetDeviceGammaRampEXT")) {
        set_gamma_ext = original;
        return (PROC)gamma_ext;
    }
    if (original && !lstrcmpA(name, "wglSetDeviceGammaRampNVIDIA")) {
        set_gamma_nvidia = original;
        return (PROC)gamma_nvidia;
    }
    if (original && !lstrcmpA(name, "wglSetDeviceGammaRamp3DFX")) {
        set_gamma_3dfx = original;
        return (PROC)gamma_3dfx;
    }
    return original;
}

BOOL WINAPI DllMain(HINSTANCE dll, DWORD reason, LPVOID unused) {
    (void)dll;
    (void)unused;
    if (reason == DLL_PROCESS_DETACH)
        flush();
    return TRUE;
}
