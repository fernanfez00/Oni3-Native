/* Win32 imports that Oni3.exe links and the Heroes V host did not register.
 * Trivial or failing forms only (same policy as stubs.c). Real work still
 * pending, deliberately NOT faked here: D3DXCreateFont/Sprite
 * (see the TODO list at the end). D3DXCreateEffect is d3dx_effect.c. winmm mmio* is in winmm_mmio.c. */
#include "host.h"
#include "com.h"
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
/* ReadFile/WriteFile finish every overlapped request before they return, so the answer is always
 * "done": the byte count the request stored in InternalHigh (offset 4). It used to report
 * ERROR_IO_INCOMPLETE forever, which a streaming loader reads as "this chunk is not here yet". */
WINAPI_EXPORT(K32, GetOverlappedResult, 4)
{
    uint32_t overlapped = ARG(1), transferred = ARG(2);
    if (!overlapped) { void_set_last_error(87u); return 0; }   /* ERROR_INVALID_PARAMETER */
    {
        static unsigned logged;
        if (logged < 20u) { ++logged; void_log("[oni3] GetOverlappedResult #%u ov=%08X transferred=%u", logged, overlapped, MEM32(overlapped + 4)); }
    }
    if (transferred) MEM32(transferred) = MEM32(overlapped + 4);
    return 1;
}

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
/* RegCreateKeyExA lives in system.c: Oni3.exe opens its Language key with it. */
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

/* ---- D3DXCreateMesh -------------------------------------------------
 * Oni3.exe (0041D4A0) builds a temporary system-memory mesh for each model:
 * fill the buffers, weld equal vertices, optimize, copy back, release. It
 * never checks D3DXCreateMesh's result, so a failing stub cannot work. */
#define D3DERR_INVALIDCALL_ 0x8876086Cu
#define MESH_32BIT 1u

typedef struct {
    void_com_object com;
    uint32_t faces, verts, stride, options, device;
    uint32_t vb, ib, ab;                      /* guest buffers */
} mesh_t;

#define MESH ((mesh_t *)void_com_host(THIS_))

static void mesh_destroy(void_com_object *object)
{
    mesh_t *m = (mesh_t *)object;
    void_gfree(m->vb); void_gfree(m->ib); void_gfree(m->ab);
    free(m);
}

COM_METHOD(mesh, QueryInterface, 3) { MEM32(ARG(2)) = 0; return E_NOINTERFACE_; }
COM_METHOD(mesh, AddRef, 1) { return void_com_addref(&MESH->com); }
COM_METHOD(mesh, Release, 1) { return void_com_release(&MESH->com); }
COM_METHOD(mesh, DrawSubset, 2) { return E_NOTIMPL_; }
COM_METHOD(mesh, GetNumFaces, 1) { return MESH->faces; }
COM_METHOD(mesh, GetNumVertices, 1) { return MESH->verts; }
COM_METHOD(mesh, GetFVF, 1) { return 0; }
COM_METHOD(mesh, GetDeclaration, 2) { return E_NOTIMPL_; }
COM_METHOD(mesh, GetNumBytesPerVertex, 1) { return MESH->stride; }
COM_METHOD(mesh, GetOptions, 1) { return MESH->options; }
COM_METHOD(mesh, GetDevice, 2) { return E_NOTIMPL_; }
COM_METHOD(mesh, CloneMeshFVF, 5) { return E_NOTIMPL_; }
COM_METHOD(mesh, CloneMesh, 5) { return E_NOTIMPL_; }
COM_METHOD(mesh, GetVertexBuffer, 2) { return E_NOTIMPL_; }
COM_METHOD(mesh, GetIndexBuffer, 2) { return E_NOTIMPL_; }
COM_METHOD(mesh, LockVertexBuffer, 3) { MEM32(ARG(2)) = MESH->vb; return 0; }
COM_METHOD(mesh, UnlockVertexBuffer, 1) { return 0; }
COM_METHOD(mesh, LockIndexBuffer, 3) { MEM32(ARG(2)) = MESH->ib; return 0; }
COM_METHOD(mesh, UnlockIndexBuffer, 1) { return 0; }
COM_METHOD(mesh, GetAttributeTable, 3) { return E_NOTIMPL_; }
COM_METHOD(mesh, ConvertPointRepsToAdjacency, 3)   /* unknown neighbours: -1 */
{
    if (ARG(2)) memset(GPTR(ARG(2)), 0xFF, (size_t)MESH->faces * 12);
    return 0;
}
COM_METHOD(mesh, ConvertAdjacencyToPointReps, 3) { return E_NOTIMPL_; }
COM_METHOD(mesh, GenerateAdjacency, 3) { return E_NOTIMPL_; }
COM_METHOD(mesh, UpdateSemantics, 2) { return E_NOTIMPL_; }
COM_METHOD(mesh, LockAttributeBuffer, 3) { MEM32(ARG(2)) = MESH->ab; return 0; }
COM_METHOD(mesh, UnlockAttributeBuffer, 1) { return 0; }
COM_METHOD(mesh, Optimize, 7) { return E_NOTIMPL_; }
/* Only reorders for the vertex cache; the original order draws the same. */
COM_METHOD(mesh, OptimizeInplace, 6) { return 0; }
COM_METHOD(mesh, SetAttributeTable, 3) { return E_NOTIMPL_; }

static const void_fn mesh_methods[] = {
    mesh_QueryInterface, mesh_AddRef, mesh_Release, mesh_DrawSubset, mesh_GetNumFaces,
    mesh_GetNumVertices, mesh_GetFVF, mesh_GetDeclaration, mesh_GetNumBytesPerVertex, mesh_GetOptions,
    mesh_GetDevice, mesh_CloneMeshFVF, mesh_CloneMesh, mesh_GetVertexBuffer, mesh_GetIndexBuffer,
    mesh_LockVertexBuffer, mesh_UnlockVertexBuffer, mesh_LockIndexBuffer, mesh_UnlockIndexBuffer,
    mesh_GetAttributeTable, mesh_ConvertPointRepsToAdjacency, mesh_ConvertAdjacencyToPointReps,
    mesh_GenerateAdjacency, mesh_UpdateSemantics, mesh_LockAttributeBuffer, mesh_UnlockAttributeBuffer,
    mesh_Optimize, mesh_OptimizeInplace, mesh_SetAttributeTable,
};
static void_com_class mesh_class = { "ID3DXMesh", 29, mesh_methods, 0 };

/* (faces, vertices, options, declaration, device, out mesh): six arguments. */
WINAPI_EXPORT(DX9, D3DXCreateMesh, 6)
{
    static const uint8_t type_size[17] = { 4, 8, 12, 16, 4, 4, 4, 8, 4, 4, 8, 4, 8, 4, 4, 4, 8 };
    uint32_t faces = ARG(0), verts = ARG(1), options = ARG(2), decl = ARG(3), out = ARG(5);
    if (!out) return D3DERR_INVALIDCALL_;
    MEM32(out) = 0;
    uint32_t stride = 0;
    for (int i = 0; decl && i < 64 && MEM16(decl + i * 8) != 0xFF; ++i) {
        uint32_t type = MEM8(decl + i * 8 + 4), end = MEM16(decl + i * 8 + 2);
        if (type < 17 && end + type_size[type] > stride) stride = end + type_size[type];
    }
    if (!faces || !verts || !stride || faces > 1000000u || verts > 3000000u) return D3DERR_INVALIDCALL_;
    mesh_t *m = (mesh_t *)calloc(1, sizeof *m);
    m->faces = faces; m->verts = verts; m->stride = stride; m->options = options; m->device = ARG(4);
    m->vb = void_galloc(verts * stride);
    m->ib = void_galloc(faces * 3u * ((options & MESH_32BIT) ? 4u : 2u));
    m->ab = void_galloc(faces * 4u);
    m->com.destroy = mesh_destroy;
    MEM32(out) = void_com_wrap(&m->com, &mesh_class, 0);
    return 0;
}

static uint32_t vertex_hash(const uint8_t *v, uint32_t n)
{
    uint32_t h = 2166136261u;
    while (n--) h = (h ^ *v++) * 16777619u;
    return h;
}

/* (mesh, flags, epsilons, adjacency in, adjacency out, face remap, vertex remap).
 * The game passes FLT_EPSILON everywhere: merge byte-identical vertices. */
WINAPI_EXPORT(DX9, D3DXWeldVertices, 7)
{
    mesh_t *m = (mesh_t *)void_com_host(ARG(0));
    uint32_t size = 16;
    while (size < m->verts * 2u) size *= 2;
    uint32_t *table = (uint32_t *)calloc(size, 4);          /* new index + 1 */
    uint32_t *remap = (uint32_t *)malloc((size_t)m->verts * 4);
    if (!table || !remap) { free(table); free(remap); return 0x8007000Eu; }
    uint8_t *vb = (uint8_t *)GPTR(m->vb);
    uint32_t kept = 0, stride = m->stride;
    for (uint32_t i = 0; i < m->verts; ++i) {
        const uint8_t *v = vb + (size_t)i * stride;
        uint32_t slot = vertex_hash(v, stride) & (size - 1);
        while (table[slot] && memcmp(vb + (size_t)(table[slot] - 1) * stride, v, stride))
            slot = (slot + 1) & (size - 1);
        if (!table[slot]) {
            memmove(vb + (size_t)kept * stride, v, stride);
            table[slot] = ++kept;
        }
        remap[i] = table[slot] - 1;
    }
    for (uint32_t i = 0; i < m->faces * 3u; ++i) {
        if (m->options & MESH_32BIT) {
            uint32_t x = MEM32(m->ib + i * 4);
            if (x < m->verts) MEM32(m->ib + i * 4) = remap[x];
        } else {
            uint32_t x = MEM16(m->ib + i * 2);
            if (x < m->verts) MEM16(m->ib + i * 2) = (uint16_t)remap[x];
        }
    }
    m->verts = kept;
    if (ARG(4)) memset(GPTR(ARG(4)), 0xFF, (size_t)m->faces * 12);
    free(table); free(remap);
    return 0;
}

/* TODO (real implementations needed, failing HRESULT for now so the game reports it): */
/* D3DXCreateEffect: d3dx_effect.c */
WINAPI_EXPORT(DX9, D3DXCreateFontW, 12)     { return E_NOTIMPL_; }
WINAPI_EXPORT(DX9, D3DXCreateSprite, 2)     { return E_NOTIMPL_; }
