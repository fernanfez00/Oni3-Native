/* Win32 imports that Oni3.exe links and the Heroes V host did not register.
 * Trivial or failing forms only (same policy as stubs.c). Real work still
 * pending, deliberately NOT faked here: D3DXCreateMesh/Font/Sprite/
 * WeldVertices (see the TODO list at the end). D3DXCreateEffect is d3dx_effect.c. winmm mmio* is in winmm_mmio.c. */
#include "host.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>

#define K32 "kernel32.dll"
#define U32 "user32.dll"
#define GDI "gdi32.dll"
#define ADV "advapi32.dll"
#define SHL "shell32.dll"
#define SHW "shlwapi.dll"
#define IMM "imm32.dll"
#define DX9 "d3dx9_27.dll"

#define E_NOTIMPL_ 0x80004001u
#define ERROR_RESOURCE_DATA_NOT_FOUND_ 1812u
#define ERROR_RESOURCE_NAME_NOT_FOUND_ 1814u

/* --------------------------------------------------- wide string helpers */
static uint32_t wlen(uint32_t va) { return va ? (uint32_t)void_gwcslen(va) : 0; }

/* ------------------------------------------------------------ kernel32 */
WINAPI_EXPORT(K32, lstrlenW, 1) { return wlen(ARG(0)); }

WINAPI_EXPORT(K32, lstrcpynW, 3)
{
    uint32_t dst = ARG(0), src = ARG(1), max = ARG(2);
    if (!dst || !max) return 0;
    uint32_t n = wlen(src);
    if (n > max - 1) n = max - 1;
    if (!void_vm_writable(dst, (n + 1) * 2)) return 0;
    if (n) memmove(GPTR(dst), GPTR(src), n * 2);
    MEM16(dst + n * 2) = 0;
    return dst;
}

WINAPI_EXPORT(K32, GetVersionExW, 1)
{
    uint32_t out = ARG(0), size = MEM32(out);
    if (size != 276 && size != 284) { void_set_last_error(122u); return 0; }
    memset(GPTR(out + 4), 0, size - 4);
    MEM32(out + 4) = 6;        /* 6.2 build 9200, as GetVersionExA */
    MEM32(out + 8) = 2;
    MEM32(out + 12) = 9200;
    MEM32(out + 16) = 2;       /* VER_PLATFORM_WIN32_NT */
    if (size == 284) MEM8(out + 282) = 1;
    return 1;
}

WINAPI_EXPORT(K32, GetVolumeInformationW, 8)
{
    /* Disc/serial checks: report a plain fixed volume. */
    uint32_t name = ARG(1), name_size = ARG(2), serial = ARG(3), fs = ARG(6), fs_size = ARG(7);
    if (name && name_size && void_vm_writable(name, 2)) MEM16(name) = 0;
    if (serial && void_vm_writable(serial, 4)) MEM32(serial) = 0x4F4E4933u;
    if (ARG(4) && void_vm_writable(ARG(4), 4)) MEM32(ARG(4)) = 255;
    if (ARG(5) && void_vm_writable(ARG(5), 4)) MEM32(ARG(5)) = 0x1;
    if (fs && fs_size >= 5 && void_vm_writable(fs, 10)) {
        static const uint16_t ntfs[5] = { 'N', 'T', 'F', 'S', 0 };
        memcpy(GPTR(fs), ntfs, sizeof ntfs);
    }
    return 1;
}

WINAPI_EXPORT(K32, GetWindowsDirectoryW, 2)
{
    static const uint16_t dir[] = { 'C', ':', '\\', 'W', 'i', 'n', 'd', 'o', 'w', 's', 0 };
    uint32_t out = ARG(0), size = ARG(1), n = 10;
    if (!out || size < n + 1 || !void_vm_writable(out, (n + 1) * 2)) return n + 1;
    memcpy(GPTR(out), dir, (n + 1) * 2);
    return n;
}

/* No %VAR% expansion: copy through (documented behaviour for unknown names). */
WINAPI_EXPORT(K32, ExpandEnvironmentStringsW, 3)
{
    uint32_t src = ARG(0), dst = ARG(1), size = ARG(2), n = wlen(src);
    if (dst && size >= n + 1 && void_vm_writable(dst, (n + 1) * 2)) {
        memmove(GPTR(dst), GPTR(src), (n + 1) * 2);
    }
    return n + 1;
}

/* .rsrc is 5 KB (version/icons): resources report "not found". */
WINAPI_EXPORT(K32, FindResourceW, 3) { void_set_last_error(ERROR_RESOURCE_NAME_NOT_FOUND_); return 0; }
WINAPI_EXPORT(K32, LoadResource, 2)  { void_set_last_error(ERROR_RESOURCE_DATA_NOT_FOUND_); return 0; }
WINAPI_EXPORT(K32, LockResource, 1)  { return 0; }
WINAPI_EXPORT(K32, SizeofResource, 2) { return 0; }

WINAPI_EXPORT(K32, OpenMutexW, 3)      { void_set_last_error(2u); return 0; }   /* no other instance */
WINAPI_EXPORT(K32, DebugBreak, 0)      { return 0; }
WINAPI_EXPORT(K32, SuspendThread, 1)   { return 0; }                              /* previous count */
WINAPI_EXPORT(K32, GetOverlappedResult, 4) { void_set_last_error(996u); return 0; } /* ERROR_IO_INCOMPLETE */

/* ------------------------------------------------------------- user32 */
WINAPI_EXPORT(U32, GetWindowLongW, 2)  { return 0; }
WINAPI_EXPORT(U32, GetClassLongW, 2)   { return 0; }
WINAPI_EXPORT(U32, SetWindowsHookExW, 4) { return 0; }   /* NULL: hook not installed */
WINAPI_EXPORT(U32, UnhookWindowsHookEx, 1) { return 1; }
WINAPI_EXPORT(U32, CallNextHookEx, 4)  { return 0; }
WINAPI_EXPORT(U32, SystemParametersInfoW, 4) { return 1; }
WINAPI_EXPORT(U32, SystemParametersInfoA, 4) { return 1; }
WINAPI_EXPORT(U32, GetIconInfo, 2)     { return 0; }
WINAPI_EXPORT(U32, IsZoomed, 1)        { return 0; }
WINAPI_EXPORT(U32, SetWindowPlacement, 2) { return 1; }
WINAPI_EXPORT(U32, GetWindowPlacement, 2)
{
    uint32_t p = ARG(1);
    if (p && void_vm_writable(p, 44)) { memset(GPTR(p), 0, 44); MEM32(p) = 44; MEM32(p + 8) = 1; }
    return 1;
}
WINAPI_EXPORT(U32, SetMenu, 2)         { return 1; }
WINAPI_EXPORT(U32, DestroyMenu, 1)     { return 1; }
WINAPI_EXPORT(U32, SetRect, 5)
{
    uint32_t r = ARG(0);
    if (!r || !void_vm_writable(r, 16)) return 0;
    MEM32(r) = ARG(1); MEM32(r + 4) = ARG(2); MEM32(r + 8) = ARG(3); MEM32(r + 12) = ARG(4);
    return 1;
}
WINAPI_EXPORT(U32, PostThreadMessageW, 4) { return 1; }
WINAPI_EXPORT(U32, RegisterWindowMessageW, 1) { return 0xC000u; }
WINAPI_EXPORT(U32, DestroyAcceleratorTable, 1) { return 1; }
WINAPI_EXPORT(U32, TranslateAcceleratorW, 3) { return 0; }

/* ----------------------------------------- gdi32 / advapi32 / shell32 / imm32 / comctl32 */
WINAPI_EXPORT(GDI, GetObjectW, 3)      { return 0; }
WINAPI_EXPORT(GDI, GetDIBits, 7)       { return 0; }
WINAPI_EXPORT(ADV, RegCreateKeyExA, 9) { return 5u; }   /* ERROR_ACCESS_DENIED: no registry */
WINAPI_EXPORT(SHL, ExtractIconW, 3)    { return 0; }
WINAPI_EXPORT(SHL, ShellExecuteW, 6)   { return 2u; }   /* <= 32: failure (file not found) */
/* LPWSTR *CommandLineToArgvW(LPCWSTR cmd, int *argc): the game's command-line parser (sub_0069D2C0)
 * indexes argv[1..] straight away, so returning NULL dereferenced guest address 4. One guest block:
 * argv[] pointers, a NULL terminator, then the UTF-16 strings (Windows quoting/backslash rules). */
WINAPI_EXPORT(SHL, CommandLineToArgvW, 2)
{
    uint32_t cmd = ARG(0), pargc = ARG(1);
    if (!cmd) return 0;
    uint32_t n = wlen(cmd);
    uint16_t *buf = (uint16_t *)malloc((size_t)(n + 2) * 2);   /* strings, at most n chars + NULs */
    uint32_t *off = (uint32_t *)malloc((size_t)(n + 2) * 4);
    if (!buf || !off) { free(buf); free(off); return 0; }
    uint32_t o = 0, argc = 0, i = 0;
    while (i < n) {
        while (i < n && (MEM16(cmd + i * 2) == ' ' || MEM16(cmd + i * 2) == '\t')) i++;
        if (i >= n) break;
        off[argc++] = o;
        int q = 0;
        while (i < n) {
            uint16_t c = MEM16(cmd + i * 2);
            if (!q && (c == ' ' || c == '\t')) break;
            if (c == '\\') {
                uint32_t bs = 0;
                while (i < n && MEM16(cmd + i * 2) == '\\') { bs++; i++; }
                if (i < n && MEM16(cmd + i * 2) == '"') {
                    for (uint32_t k = 0; k < bs / 2; k++) buf[o++] = '\\';
                    if (bs & 1) { buf[o++] = '"'; i++; }
                } else {
                    for (uint32_t k = 0; k < bs; k++) buf[o++] = '\\';
                }
                continue;
            }
            if (c == '"') { q = !q; i++; continue; }
            buf[o++] = c; i++;
        }
        buf[o++] = 0;
    }
    if (!argc) {   /* empty command line: argv[0] is the program name (here empty) */
        off[argc++] = 0; buf[o++] = 0;
    }
    uint32_t table = (argc + 1) * 4;
    uint32_t base = void_galloc(table + o * 2);
    if (!base) { free(buf); free(off); return 0; }
    for (uint32_t k = 0; k < argc; k++) MEM32(base + k * 4) = base + table + off[k] * 2;
    MEM32(base + argc * 4) = 0;
    memcpy(GPTR(base + table), buf, (size_t)o * 2);
    if (pargc && void_vm_writable(pargc, 4)) MEM32(pargc) = argc;
    free(buf); free(off);
    return base;
}
WINAPI_EXPORT(IMM, ImmAssociateContext, 2) { return 0; }
WINAPI_ORDINAL("comctl32.dll", InitCommonControls, 17, 0) { return 0; }

/* ------------------------------------------------------------- shlwapi */
WINAPI_EXPORT(SHW, PathRemoveBackslashW, 1)
{
    uint32_t p = ARG(0), n = wlen(p);
    if (!p || !n) return p;
    uint32_t last = p + (n - 1) * 2;
    if (MEM16(last) == '\\' && !(n == 3 && MEM16(p + 2) == ':')) { MEM16(last) = 0; return last; }
    return p + n * 2;
}

WINAPI_EXPORT(SHW, PathStripPathW, 1)
{
    uint32_t p = ARG(0), n = wlen(p), start = 0;
    if (!p) return 0;
    for (uint32_t i = 0; i < n; i++) {
        uint16_t c = MEM16(p + i * 2);
        if (c == '\\' || c == '/') start = i + 1;
    }
    if (start) memmove(GPTR(p), GPTR(p + start * 2), (n - start + 1) * 2);
    return 0;
}

WINAPI_EXPORT(SHW, PathAppendW, 2)
{
    uint32_t path = ARG(0), more = ARG(1);
    if (!path || !more) return 0;
    uint32_t n = wlen(path), m = wlen(more);
    while (m && (MEM16(more) == '\\' || MEM16(more) == '/')) { more += 2; m--; }
    uint32_t sep = (n && MEM16(path + (n - 1) * 2) != '\\' && MEM16(path + (n - 1) * 2) != '/') ? 1 : 0;
    if (n + sep + m + 1 > 260 || !void_vm_writable(path, (n + sep + m + 1) * 2)) return 0;
    if (sep) MEM16(path + n * 2) = '\\';
    memmove(GPTR(path + (n + sep) * 2), GPTR(more), (m + 1) * 2);
    return 1;
}

/* Collapses "." and ".." segments; keeps the drive/root prefix. */
WINAPI_EXPORT(SHW, PathCanonicalizeW, 2)
{
    uint32_t dst = ARG(0), src = ARG(1), n = wlen(src);
    if (!dst || !src || n >= 260 || !void_vm_writable(dst, 520)) return 0;
    uint16_t out[262]; uint32_t o = 0, i = 0;
    while (i < n) {
        uint32_t j = i;
        while (j < n && MEM16(src + j * 2) != '\\' && MEM16(src + j * 2) != '/') j++;
        uint32_t seglen = j - i;
        int dot = seglen == 1 && MEM16(src + i * 2) == '.';
        int dotdot = seglen == 2 && MEM16(src + i * 2) == '.' && MEM16(src + i * 2 + 2) == '.';
        if (dot) {
            /* skip */
        } else if (dotdot) {
            if (o && out[o - 1] == '\\') o--;
            while (o && out[o - 1] != '\\') { if (out[o - 1] == ':') break; o--; }
        } else {
            for (uint32_t k = i; k < j; k++) out[o++] = MEM16(src + k * 2);
            if (j < n) out[o++] = '\\';
        }
        i = j + 1;
        if (dot || dotdot) { if (j < n && o && out[o - 1] != '\\') out[o++] = '\\'; }
    }
    if (!o) out[o++] = '\\';
    out[o] = 0;
    memcpy(GPTR(dst), out, (o + 1) * 2);
    return 1;
}

/* PathFileExistsW / PathIsDirectoryW live in files.c (they need the guest path resolver). */

/* -------------------------------------------------------------- d3dx9_27 */
WINAPI_EXPORT(DX9, D3DXCheckVersion, 2) { return 1; }   /* D3D_SDK_VERSION / D3DX_SDK_VERSION accepted */

WINAPI_EXPORT(DX9, D3DXVec3Normalize, 2)
{
    uint32_t out = ARG(0), in = ARG(1);
    float v[3];
    memcpy(v, GPTR(in), 12);
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 0.0f) { v[0] /= l; v[1] /= l; v[2] /= l; } else { v[0] = v[1] = v[2] = 0.0f; }
    memcpy(GPTR(out), v, 12);
    return out;
}

/* TODO (real implementations needed, failing HRESULT for now so the game reports it): */
/* D3DXCreateEffect: d3dx_effect.c */
WINAPI_EXPORT(DX9, D3DXCreateMesh, 7)       { return E_NOTIMPL_; }
WINAPI_EXPORT(DX9, D3DXWeldVertices, 7)     { return E_NOTIMPL_; }
WINAPI_EXPORT(DX9, D3DXCreateFontW, 12)     { return E_NOTIMPL_; }
WINAPI_EXPORT(DX9, D3DXCreateSprite, 2)     { return E_NOTIMPL_; }
