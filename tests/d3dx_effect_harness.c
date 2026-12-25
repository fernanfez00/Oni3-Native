/* Host test for android/host/d3dx_effect.c: the real Oni3 FX blob, a mock IDirect3DDevice9.
 *
 *   d3dx_effect_harness <fx blob file>
 *
 * The harness includes the source file itself and replaces what com.h / host.h would supply (guest memory,
 * COM objects, void_call_guest) with a flat 32 MB array and a device whose vtable thunks record their calls. */
#define VOID_COM_H
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void (*void_fn)(void);
typedef struct void_com_class { const char *name; int count; const void_fn *methods; uint32_t vtable; } void_com_class;
typedef struct void_com_object { void_com_class *cls; uint32_t guest; int refs; void (*destroy)(struct void_com_object *); } void_com_object;

static uint8_t mem[32u << 20];
static uint32_t heap = 0x10000;
static uint32_t g_esp, g_eax, g_cur_func;
#define GPTR(a) ((void *)(mem + (uint32_t)(a)))
#define MEM32(a) (*(uint32_t *)GPTR(a))
#define MEM16(a) (*(uint16_t *)GPTR(a))
#define ARG(i) MEM32(g_esp + 4u + 4u * (uint32_t)(i))
#define THIS_ ARG(0)
#define COM_METHOD(prefix, name, nargs) \
    static uint32_t prefix##_##name##_impl(void); \
    static void prefix##_##name(void) { uint32_t _r = prefix##_##name##_impl(); g_eax = _r; g_esp += 4u + 4u * (nargs); } \
    static uint32_t prefix##_##name##_impl(void)
#define WINAPI_EXPORT(dll, name, nargs) static uint32_t name##_impl(void)

static void void_log(const char *fmt, ...) { (void)fmt; }
static uint32_t void_galloc(uint32_t n) { uint32_t a = heap; heap += (n + 15u) & ~15u; assert(heap < sizeof mem); return a; }
static void void_gfree(uint32_t a) { (void)a; }
static uint32_t void_gstrdup(const char *s) { uint32_t a = void_galloc((uint32_t)strlen(s) + 1); strcpy((char *)GPTR(a), s); return a; }
static int void_vm_readable(uint32_t a, uint32_t n) { return a >= 0x100 && (uint64_t)a + n <= sizeof mem; }
static int void_guid_equal(uint32_t va, const uint8_t g[16]) { return !memcmp(GPTR(va), g, 16); }

static void_com_object *objects[64];
static uint32_t void_com_wrap(void_com_object *o, void_com_class *cls, uint32_t extra)
{
    static int n = 1;
    uint32_t g = void_galloc(8 + extra);
    MEM32(g) = 0xE0000000u;
    MEM32(g + 4) = (uint32_t)n;
    objects[n++] = o;
    o->cls = cls; o->guest = g; o->refs = 1;
    return g;
}
static void *void_com_host(uint32_t g) { return objects[MEM32(g + 4)]; }
static uint32_t void_com_addref(void_com_object *o) { return (uint32_t)++o->refs; }
static uint32_t void_com_release(void_com_object *o) { int r = --o->refs; if (!r && o->destroy) o->destroy(o); return (uint32_t)r; }

/* ---------------------------------------------------------------- mock device */
#define THUNK_DEV 0xF0000000u      /* + slot */
#define THUNK_OBJ 0xF1000000u      /* + 0 QI, 1 AddRef, 2 Release */
static int obj_addrefs[256], obj_releases[256];
static uint32_t obj_vtable, dev, next_obj_id = 1;

static uint32_t make_obj(void)                 /* a guest COM object that counts AddRef / Release */
{
    uint32_t g = void_galloc(8);
    MEM32(g) = obj_vtable;
    MEM32(g + 4) = next_obj_id++;
    return g;
}
#define OBJ_ID(g) MEM32((g) + 4)

static uint32_t dev_vs, dev_ps;                /* what the device has bound */
static uint32_t created[128], created_ids_n;   /* shader objects: guest object -> bytecode */
struct created_shader { uint32_t obj; uint32_t code; int pixel; uint32_t first, size; } shaders[128];
static int n_created, n_create_vs, n_create_ps;
static uint32_t tex[16], sstate[16][8];

enum { EV_SETVS = 1, EV_SETPS, EV_CONSTF, EV_CONSTI, EV_CONSTB, EV_SETTEX, EV_SETSAMP };
static struct { int kind; uint32_t a, b, c; float f[16]; int pixel; } ev[512];
static int nev;
static void record(int kind, uint32_t a, uint32_t b, uint32_t c) { ev[nev].kind = kind; ev[nev].a = a; ev[nev].b = b; ev[nev].c = c; ++nev; }

static uint32_t guest_call_device(int slot, const uint32_t *a)    /* a[0] is this */
{
    switch (slot) {
    case 91: case 106: {                       /* Create{Vertex,Pixel}Shader(this, pFunction, ppShader) */
        uint32_t code = a[1], size_words = 0;
        for (const uint32_t *p = (const uint32_t *)GPTR(code);; ++p) { ++size_words; if ((*p & 0xFFFFu) == 0xFFFFu && (*p >> 16) == 0) break; }
        uint32_t o = make_obj();
        struct created_shader *s = &shaders[n_created++];
        s->obj = o; s->code = code; s->pixel = slot == 106; s->first = MEM32(code); s->size = size_words * 4;
        if (slot == 106) ++n_create_ps; else ++n_create_vs;
        MEM32(a[2]) = o;
        return 0;
    }
    case 92: dev_vs = a[1]; record(EV_SETVS, a[1], 0, 0); return 0;
    case 107: dev_ps = a[1]; record(EV_SETPS, a[1], 0, 0); return 0;
    case 93: MEM32(a[1]) = dev_vs; return 0;
    case 108: MEM32(a[1]) = dev_ps; return 0;
    case 94: case 109: case 96: case 111: case 98: case 113: {
        int pixel = slot >= 107, kind = (slot == 94 || slot == 109) ? EV_CONSTF : (slot == 96 || slot == 111) ? EV_CONSTI : EV_CONSTB;
        record(kind, a[1], a[3], 0);
        ev[nev - 1].pixel = pixel;
        uint32_t words = a[3] * (kind == EV_CONSTB ? 1u : 4u);
        for (uint32_t i = 0; i < words && i < 16; ++i) memcpy(&ev[nev - 1].f[i], (uint8_t *)GPTR(a[2]) + 4 * i, 4);
        return 0;
    }
    case 65: tex[a[1]] = a[2]; record(EV_SETTEX, a[1], a[2], 0); return 0;
    case 64: MEM32(a[2]) = tex[a[1]]; return 0;
    case 69: sstate[a[1]][a[2]] = a[3]; record(EV_SETSAMP, a[1], a[2], a[3]); return 0;
    case 68: MEM32(a[3]) = sstate[a[1]][a[2]]; return 0;
    case 1: case 2: return 1;
    default: fprintf(stderr, "mock device: slot %d is not implemented\n", slot); exit(2);
    }
}

static uint32_t void_call_guest(uint32_t va, int nargs, const uint32_t *args, int pops)
{
    (void)nargs; (void)pops;
    if (va >= THUNK_DEV && va < THUNK_DEV + 200) return guest_call_device((int)(va - THUNK_DEV), args);
    if (va >= THUNK_OBJ && va < THUNK_OBJ + 3) {
        uint32_t id = OBJ_ID(args[0]);
        if (va == THUNK_OBJ + 1) ++obj_addrefs[id];
        if (va == THUNK_OBJ + 2) ++obj_releases[id];
        return 1;
    }
    fprintf(stderr, "unexpected guest call %08X\n", va);
    exit(2);
}

#include "../android/host/d3dx_effect.c"

/* ---------------------------------------------------------------- helpers */
static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { ++failures; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint32_t effect;
static uint32_t call(int slot, int nargs, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    g_esp = 0x8000;
    MEM32(g_esp) = 0;
    ARG(0) = effect; ARG(1) = a1; ARG(2) = a2; ARG(3) = a3; ARG(4) = a4;
    (void)nargs;
    fx_methods[slot]();
    return g_eax;
}
static uint32_t f2u(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static uint32_t gstr(const char *s) { return void_gstrdup(s); }
static uint32_t pbyname(const char *n) { return call(9, 3, 0, gstr(n), 0, 0); }

enum { M_SetValue = 20, M_SetInt = 26, M_SetFloat = 30, M_SetFloatArray = 32, M_SetVector = 34, M_SetMatrix = 38,
       M_SetMatrixArray = 40, M_SetTexture = 52, M_Begin = 63 + 0, M_BeginPass, M_CommitChanges, M_EndPass, M_End };

static void set_matrix(const char *name, const float *m)   /* 16 floats, row-major D3DXMATRIX */
{
    uint32_t g = void_galloc(64);
    memcpy(GPTR(g), m, 64);
    CHECK(call(M_SetMatrix, 3, pbyname(name), g, 0, 0) == 0, "SetMatrix(%s)", name);
}
static void set_int(const char *name, int v) { CHECK(call(M_SetInt, 3, pbyname(name), (uint32_t)v, 0, 0) == 0, "SetInt(%s)", name); }

static int count_events(int kind) { int n = 0; for (int i = 0; i < nev; ++i) n += ev[i].kind == kind; return n; }
static const struct created_shader *shader_of(uint32_t obj) { for (int i = 0; i < n_created; ++i) if (shaders[i].obj == obj) return &shaders[i]; return NULL; }

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: %s fx.bin\n", argv[0]); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    uint32_t blob = void_galloc(0x10000), len = (uint32_t)fread(GPTR(blob), 1, 0x10000, f);
    fclose(f);

    static void_fn objvt_dummy[3];
    (void)objvt_dummy;
    obj_vtable = void_galloc(16);
    for (int i = 0; i < 3; ++i) MEM32(obj_vtable + 4u * (uint32_t)i) = THUNK_OBJ + (uint32_t)i;
    uint32_t dev_vtable = void_galloc(119 * 4);
    for (int i = 0; i < 119; ++i) MEM32(dev_vtable + 4u * (uint32_t)i) = THUNK_DEV + (uint32_t)i;
    dev = void_galloc(8);
    MEM32(dev) = dev_vtable;
    MEM32(dev + 4) = 0;

    /* D3DXCreateEffect(dev, data, len, NULL, NULL, 0, NULL, &effect, &errors) */
    uint32_t out = void_galloc(8);
    g_esp = 0x8000; MEM32(g_esp) = 0;
    ARG(0) = dev; ARG(1) = blob; ARG(2) = len; ARG(3) = 0; ARG(4) = 0; ARG(5) = 0; ARG(6) = 0; ARG(7) = out; ARG(8) = out + 4;
    uint32_t hr = D3DXCreateEffect_impl();
    CHECK(hr == 0, "D3DXCreateEffect = %08X", hr);
    if (hr) return 1;
    effect = MEM32(out);
    fx_t *e = (fx_t *)void_com_host(effect);
    CHECK(e->nparams == 33 && e->ntechs == 1 && e->npasses == 1, "counts %d/%d/%d", e->nparams, e->ntechs, e->npasses);
    CHECK(e->nshaders == 53, "%d shader objects", e->nshaders);
    CHECK(e->passes[0].has_vs && e->passes[0].has_ps, "pass assigns both shaders");
    CHECK(e->passes[0].vs_index == 0 && e->passes[0].ps_index == 1 && e->passes[0].vs_array == 31 && e->passes[0].ps_array == 32,
          "selectors vs %d/%d ps %d/%d", e->passes[0].vs_index, e->passes[0].vs_array, e->passes[0].ps_index, e->passes[0].ps_array);
    CHECK(n_created == 0, "shaders are created lazily (%d)", n_created);

    /* handles, descriptions */
    uint32_t hv = pbyname("g_iVertexShader"), hw = pbyname("matWorld");
    CHECK(hv && hw && hv != hw, "handles");
    CHECK(pbyname("nope") == 0, "unknown parameter name");
    uint32_t tech = call(13, 2, gstr("WithTex"), 0, 0, 0);
    CHECK(tech && call(14, 3, tech, 0, 0, 0), "technique / pass handles");
    CHECK(call(58, 2, tech, 0, 0, 0) == 0, "SetTechnique");
    uint32_t desc = void_galloc(64);
    CHECK(call(4, 3, pbyname("g_LocalMatrixArray"), desc, 0, 0) == 0 && MEM32(desc + 8) == 2 /*MATRIX_ROWS*/ && MEM32(desc + 12) == 3 /*FLOAT*/ &&
          MEM32(desc + 16) == 4 && MEM32(desc + 20) == 4 && MEM32(desc + 24) == 50, "GetParameterDesc(g_LocalMatrixArray)");

    /* values */
    set_int("g_iVertexShader", 3);                             /* vsArray[3] = object 14 */
    set_int("g_iPixelShader", 5);                              /* psArray[5] = object 36 */
    static const float world[16] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
    set_matrix("matSpriteProjection", world);
    uint32_t t0 = make_obj(), t_nm = make_obj();
    CHECK(call(M_SetTexture, 3, pbyname("Tex0"), t0, 0, 0) == 0 && obj_addrefs[OBJ_ID(t0)] == 1, "SetTexture addrefs");
    CHECK(call(M_SetTexture, 3, pbyname("NormalMap"), t_nm, 0, 0) == 0, "SetTexture(NormalMap)");
    CHECK(call(M_SetTexture, 3, pbyname("matWorld"), t0, 0, 0) != 0, "SetTexture on a matrix fails");
    uint32_t gi = void_galloc(4);
    CHECK(call(27, 3, pbyname("g_iVertexShader"), gi, 0, 0) == 0 && MEM32(gi) == 3, "GetInt round trip");

    /* Begin: the device's current shaders are kept */
    uint32_t keep_vs = make_obj(), keep_ps = make_obj();
    dev_vs = keep_vs; dev_ps = keep_ps;
    uint32_t passes = void_galloc(4);
    CHECK(call(M_Begin, 3, passes, 0, 0, 0) == 0 && MEM32(passes) == 1, "Begin passes = %u", MEM32(passes));
    nev = 0;
    CHECK(call(M_BeginPass, 2, 0, 0, 0, 0) == 0, "BeginPass");
    CHECK(n_create_vs == 1 && n_create_ps == 1, "created %d vs / %d ps", n_create_vs, n_create_ps);
    const struct created_shader *vs = shader_of(dev_vs), *ps = shader_of(dev_ps);
    CHECK(vs && !vs->pixel && ps && ps->pixel, "BeginPass bound a vs and a ps");
    if (vs && ps) {
        CHECK(vs->first == 0xFFFE0101u && ps->first == 0xFFFF0200u, "versions %08X %08X", vs->first, ps->first);
        for (int s = 0; s < e->nshaders; ++s)
            if (e->shaders[s].id == 14) CHECK(vs->size == e->shaders[s].size && !memcmp(GPTR(vs->code), e->shaders[s].code, vs->size), "vs is object 14");
            else if (e->shaders[s].id == 36) CHECK(ps->size == e->shaders[s].size && !memcmp(GPTR(ps->code), e->shaders[s].code, ps->size), "ps is object 36");
    }
    /* vs 14: matSpriteProjection float4 c0..c2, column-major (CTAB class 3): register k is column k */
    int found = 0;
    for (int i = 0; i < nev; ++i)
        if (ev[i].kind == EV_CONSTF && !ev[i].pixel && ev[i].a == 0) {
            found = 1;
            CHECK(ev[i].b == 3, "matSpriteProjection uploads %u registers", ev[i].b);
            for (int k = 0; k < 3; ++k)
                for (int c = 0; c < 4; ++c)
                    CHECK(ev[i].f[4 * k + c] == world[c * 4 + k], "c%d.%d = %g, want %g", k, c, ev[i].f[4 * k + c], world[c * 4 + k]);
        }
    CHECK(found, "matSpriteProjection was uploaded to c0");
    /* ps 36: Samp0 (stage 0) takes Tex0, NormalMapSampler (stage 1) takes NormalMap; AddressU/V of Samp0 come from g_AddressU/V (0 = WRAP) */
    CHECK(tex[0] == t0 && tex[1] == t_nm, "textures bound: %08X %08X", tex[0], tex[1]);
    CHECK(sstate[0][1] == 1 && sstate[0][2] == 1 && sstate[0][5] == 2 && sstate[0][6] == 2 && sstate[0][7] == 2, "stage 0 sampler states");
    CHECK(sstate[1][1] == 1 && sstate[1][2] == 1, "stage 1 address WRAP");

    /* CommitChanges with nothing changed: no shader bind, no constants */
    nev = 0;
    CHECK(call(M_CommitChanges, 1, 0, 0, 0, 0) == 0, "CommitChanges");
    CHECK(nev == 0, "an unchanged CommitChanges did %d device calls", nev);

    /* a changed matrix re-uploads only that constant */
    static const float other[16] = { 16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1 };
    set_matrix("matSpriteProjection", other);
    CHECK(call(M_CommitChanges, 1, 0, 0, 0, 0) == 0, "CommitChanges");
    CHECK(nev == 1 && ev[0].kind == EV_CONSTF && ev[0].f[0] == other[0] && ev[0].f[1] == other[4], "only c0..c2 re-uploaded (%d calls)", nev);

    /* a changed selector switches the shader (created on first use) and re-uploads its constants */
    nev = 0;
    set_int("g_iVertexShader", 6);
    CHECK(call(M_CommitChanges, 1, 0, 0, 0, 0) == 0, "CommitChanges");
    CHECK(count_events(EV_SETVS) == 1 && count_events(EV_SETPS) == 0, "vs rebind only (%d/%d)", count_events(EV_SETVS), count_events(EV_SETPS));
    CHECK(n_create_vs == 2, "second vs created (%d)", n_create_vs);
    set_int("g_iVertexShader", 3);                             /* back: already created, constants re-uploaded */
    nev = 0;
    call(M_CommitChanges, 1, 0, 0, 0, 0);
    CHECK(n_create_vs == 2 && count_events(EV_SETVS) == 1 && count_events(EV_CONSTF) >= 1, "switch back reuses the shader and re-uploads");

    /* an out-of-range selector binds nothing instead of reading past the array */
    set_int("g_iPixelShader", 99);
    nev = 0;
    call(M_CommitChanges, 1, 0, 0, 0, 0);
    CHECK(dev_ps == 0, "a bad pixel shader index unbinds the ps");
    set_int("g_iPixelShader", 5);
    call(M_CommitChanges, 1, 0, 0, 0, 0);

    /* g_LocalMatrixArray: 50 matrices, column-major, register 0..199 of a skinned vs */
    uint32_t arr = void_galloc(64 * 50);
    for (int i = 0; i < 50 * 16; ++i) { float v = (float)i; memcpy((uint8_t *)GPTR(arr) + 4 * i, &v, 4); }
    CHECK(call(M_SetMatrixArray, 4, pbyname("g_LocalMatrixArray"), arr, 50, 0) == 0, "SetMatrixArray");
    CHECK(call(M_SetMatrixArray, 4, pbyname("g_LocalMatrixArray"), arr, 50, 0) == 0, "SetMatrixArray again");
    uint32_t back = void_galloc(64);
    CHECK(call(39, 3, call(11, 3, pbyname("g_LocalMatrixArray"), 7, 0, 0), back, 0, 0) == 0 && *(float *)GPTR(back) == 7 * 16.0f &&
          *(float *)GPTR(back + 60) == 7 * 16.0f + 15, "GetMatrix of element 7");

    /* SetVector / SetValue / SetFloat on the other parameter classes */
    uint32_t v4 = void_galloc(16);
    float vec[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
    memcpy(GPTR(v4), vec, 16);
    CHECK(call(M_SetVector, 3, pbyname("ShadowAlpha"), v4, 0, 0) == 0, "SetVector");
    uint32_t gv = void_galloc(16);
    CHECK(call(35, 3, pbyname("ShadowAlpha"), gv, 0, 0) == 0 && !memcmp(GPTR(gv), vec, 16), "GetVector round trip");
    CHECK(call(M_SetFloat, 3, pbyname("TexScale"), f2u(2.5f), 0, 0) == 0, "SetFloat");
    CHECK(call(26 + 0, 3, pbyname("TexScale"), 3, 0, 0) == 0, "SetInt on a float parameter converts");
    uint32_t gf = void_galloc(4);
    CHECK(call(31, 3, pbyname("TexScale"), gf, 0, 0) == 0 && *(float *)GPTR(gf) == 3.0f, "float holds the converted int");
    CHECK(call(22, 3, pbyname("p_bBump"), 1, 0, 0) == 0, "SetBool");

    /* End puts the device's shaders back and releases what Begin took */
    nev = 0;
    CHECK(call(M_EndPass, 1, 0, 0, 0, 0) == 0, "EndPass");
    CHECK(call(M_End, 1, 0, 0, 0, 0) == 0, "End");
    CHECK(dev_vs == keep_vs && dev_ps == keep_ps, "End restored the device's shaders");
    CHECK(obj_releases[OBJ_ID(keep_vs)] == 1 && obj_releases[OBJ_ID(keep_ps)] == 1, "End released the saved shaders");
    CHECK(tex[0] == 0 && tex[1] == 0, "End restored the sampler textures");
    CHECK(call(M_End, 1, 0, 0, 0, 0) != 0, "End without Begin fails");

    /* DONOTSAVESTATE: the device is left as the pass set it */
    dev_vs = keep_vs; dev_ps = keep_ps;
    CHECK(call(M_Begin, 3, passes, 1, 0, 0) == 0, "Begin(DONOTSAVESTATE)");
    call(M_BeginPass, 2, 0, 0, 0, 0);
    call(M_EndPass, 1, 0, 0, 0, 0);
    call(M_End, 1, 0, 0, 0, 0);
    CHECK(dev_vs != keep_vs && dev_ps != keep_ps, "with DONOTSAVESTATE the effect's shaders stay bound");

    /* QueryInterface / Release / destruction releases the device shaders and the texture */
    uint32_t qi_out = void_galloc(4);
    static const uint8_t iid_effect[16] = {0xB3,0xB4,0xCE,0xF6,0x4C,0x4E,0xDD,0x40,0xB8,0x83,0x8D,0x8D,0xE5,0xEA,0x0C,0xD5};
    uint32_t guid = void_galloc(16);
    memcpy(GPTR(guid), iid_effect, 16);
    CHECK(call(0, 3, guid, qi_out, 0, 0) == 0 && MEM32(qi_out) == effect, "QueryInterface(ID3DXEffect)");
    memset(GPTR(guid), 0x11, 16);
    CHECK(call(0, 3, guid, qi_out, 0, 0) == FX_NOINTERFACE && MEM32(qi_out) == 0, "QueryInterface of something else");
    CHECK(call(2, 1, 0, 0, 0, 0) == 1 && call(2, 1, 0, 0, 0, 0) == 0, "Release twice destroys");
    CHECK(obj_releases[OBJ_ID(t0)] == 1 && obj_releases[OBJ_ID(t_nm)] == 1, "textures released by the effect");
    int shader_releases = 0;
    for (int i = 0; i < n_created; ++i) shader_releases += obj_releases[OBJ_ID(shaders[i].obj)];
    CHECK(shader_releases == n_created, "every created device shader released (%d of %d)", shader_releases, n_created);

    /* a blob that is not an FX */
    uint32_t junk = void_galloc(64);
    memset(GPTR(junk), 0x41, 64);
    g_esp = 0x8000; MEM32(g_esp) = 0;
    ARG(0) = dev; ARG(1) = junk; ARG(2) = 64; ARG(3) = 0; ARG(4) = 0; ARG(5) = 0; ARG(6) = 0; ARG(7) = out; ARG(8) = 0;
    CHECK(D3DXCreateEffect_impl() == FX_INVALIDDATA && MEM32(out) == 0, "garbage is rejected");
    /* truncated: every prefix of the real blob must fail cleanly, never crash */
    for (uint32_t cut = 0; cut < len; cut += 97) {
        ARG(2) = cut ? cut : 1; ARG(1) = blob;
        uint32_t r = D3DXCreateEffect_impl();
        if (r == 0) { effect = MEM32(out); call(2, 1, 0, 0, 0, 0); }
    }

    printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
