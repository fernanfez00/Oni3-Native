/* d3dx9_27.dll: D3DXCreateEffect and ID3DXEffect, for Onimusha 3.
 *
 * Oni3.exe embeds one binary FX 2.0 effect (magic 0xFEFF0901, see tools/oni3_fx_parse.py) and hands it to
 * D3DXCreateEffect. It has a single technique ("WithTex") with a single pass ("P0") whose two states are
 *
 *      VertexShader = vsArray[g_iVertexShader];     // 20 x vs_1_1, object ids 11..30
 *      PixelShader  = psArray[g_iPixelShader];      // 33 x ps_2_0, object ids 31..63
 *
 * so the game picks its shader permutation with two integer parameters and the effect does the rest:
 * BeginPass / CommitChanges read the two indices, bind the chosen shader pair on the device and upload every
 * constant of those shaders (named in each shader's CTAB) from the effect parameters, plus the sampler
 * stages (texture, address modes, filters).
 *
 * Only the guest-visible Direct3D 9 interface is used (the device's COM vtable), so the same file works with
 * the GLES device, the DXVK bridge and the native renderers.
 *
 * What is decoded from the blob:   parameters (type, size, default), techniques, passes, pass states
 *                                  (146 = VertexShader, 147 = PixelShader), sampler states, shader objects.
 * What is inferred (checked against this one effect, see the notes at fx_pick_selectors and sampler_texture):
 *                                  the index parameters are the int parameters g_iVertexShader/g_iPixelShader,
 *                                  a sampler samples the texture parameter of the same name stem. */
#define _GNU_SOURCE
#include "com.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define D3DX "d3dx9_27.dll"

#define FX_OK 0u
#define FX_INVALIDCALL 0x8876086Cu
#define FX_NOTFOUND 0x88760866u
#define FX_INVALIDDATA 0x88760B59u
#define FX_OUTOFMEMORY 0x8007000Eu
#define FX_NOINTERFACE 0x80004002u
#define FX_FAIL 0x80004005u

#define FX_MAGIC 0xFEFF0901u

/* D3DXPARAMETER_TYPE / CLASS */
enum { PT_VOID, PT_BOOL, PT_INT, PT_FLOAT, PT_STRING, PT_TEXTURE, PT_TEXTURE1D, PT_TEXTURE2D, PT_TEXTURE3D,
       PT_TEXTURECUBE, PT_SAMPLER, PT_SAMPLER1D, PT_SAMPLER2D, PT_SAMPLER3D, PT_SAMPLERCUBE, PT_PIXELSHADER,
       PT_VERTEXSHADER };
enum { PC_SCALAR, PC_VECTOR, PC_MATRIX_ROWS, PC_MATRIX_COLUMNS, PC_OBJECT, PC_STRUCT };

/* Pass state operations (d3dx9 effect state table) */
#define FXO_VERTEXSHADER 146u
#define FXO_PIXELSHADER 147u
#define FXO_SAMP_TEXTURE 164u
#define FXO_SAMP_ADDRESSU 165u
#define FXO_SAMP_ADDRESSV 166u
#define FXO_SAMP_MAGFILTER 169u
#define FXO_SAMP_MINFILTER 170u
#define FXO_SAMP_MIPFILTER 171u

/* IDirect3DDevice9 vtable slots */
#define DEV_ADDREF 1
#define DEV_RELEASE 2
#define DEV_GETTEXTURE 64
#define DEV_SETTEXTURE 65
#define DEV_GETSAMPLERSTATE 68
#define DEV_SETSAMPLERSTATE 69
#define DEV_CREATEVERTEXSHADER 91
#define DEV_SETVERTEXSHADER 92
#define DEV_GETVERTEXSHADER 93
#define DEV_SETVSCONSTANTF 94
#define DEV_SETVSCONSTANTI 96
#define DEV_SETVSCONSTANTB 98
#define DEV_CREATEPIXELSHADER 106
#define DEV_SETPIXELSHADER 107
#define DEV_GETPIXELSHADER 108
#define DEV_SETPSCONSTANTF 109
#define DEV_SETPSCONSTANTI 111
#define DEV_SETPSCONSTANTB 113

/* D3DSAMPLERSTATETYPE (the five a sampler block sets) */
static const uint32_t samp_types[5] = { 1 /*ADDRESSU*/, 2 /*ADDRESSV*/, 5 /*MAGFILTER*/, 6 /*MINFILTER*/, 7 /*MIPFILTER*/ };
enum { SS_ADDRU, SS_ADDRV, SS_MAG, SS_MIN, SS_MIP };

/* D3DXFX_ flags of Begin */
#define FXF_DONOTSAVESTATE 0x1u
#define FXF_DONOTSAVESHADERSTATE 0x2u
#define FXF_DONOTSAVESAMPLERSTATE 0x4u

#define MAX_STAGES 16
#define MAX_CONSTS 96

typedef struct {
    char *name;
    uint16_t set, reg, regs;        /* CTAB register set (0 bool, 1 int4, 2 float4, 3 sampler), start, count */
    uint16_t cls, rows, cols, elements;
    int param;                      /* effect parameter of that name, -1 if none */
} fx_const;

typedef struct {
    uint32_t id;
    int pixel;
    const uint8_t *code;            /* into fx_t.blob */
    uint32_t size;
    fx_const *consts;
    int nconst;
    uint32_t *ugen;                 /* per constant: signature last uploaded */
    fx_const *pconsts;              /* preshader inputs (its own CTAB) */
    int npconst;
    const uint8_t *clit, *fxlc;     /* preshader literals (count, doubles) and instructions (count, tokens) */
    uint32_t clit_size, fxlc_size;
    uint32_t guest_code, handle;    /* guest bytecode copy, device shader object */
    int create_failed;
} fx_shader;

typedef struct {
    char *name, *semantic;
    uint32_t gname, gsemantic;      /* guest copies, made on demand for the Desc calls */
    uint32_t type, cls, cols, rows, elements;
    uint32_t count;                 /* max(1, elements) */
    uint32_t per;                   /* numeric slots per element: rows * cols */
    uint32_t nvals;                 /* numeric slots in all: per * count (0 for object parameters) */
    uint32_t *val;                  /* numeric value: floats as bits, ints and bools as integers */
    uint32_t gen;                   /* bumped by every Set */
    uint32_t guest_tex;             /* texture parameters: the bound IDirect3DBaseTexture9 */
    uint32_t nobj, *obj_ids;        /* shader array parameters: object ids of the elements */
    /* sampler parameters */
    int samp_tex;                   /* texture parameter sampled, -1 */
    int samp_addr[2];               /* parameter that gives AddressU / V when the state is "0", else -1 */
    uint32_t samp_state[5];         /* constants from the blob, indexed by SS_ */
} fx_param;

typedef struct {
    char *name;
    int has_vs, has_ps;             /* the pass assigns VertexShader / PixelShader */
    int vs_array, ps_array;         /* parameter index of the shader arrays */
    int vs_index, ps_index;         /* parameter index of the selectors */
} fx_pass;

typedef struct {
    char *name;
    int first_pass, npass;          /* into fx_t.passes */
} fx_tech;

typedef struct {
    uint32_t saved;
    uint32_t tex;
    uint32_t v[5];
} fx_saved_stage;

typedef struct {
    void_com_object com;
    uint32_t device;                /* guest IDirect3DDevice9, AddRef'd */
    uint8_t *blob;
    uint32_t blob_size;
    fx_param *params; int nparams;
    fx_tech *techs; int ntechs;
    fx_pass *passes; int npasses;
    fx_shader *shaders; int nshaders;
    uint32_t hbase, nh;             /* guest block of 8-byte handle cookies: params, techniques, passes */
    uint32_t ebase, nelem;          /* element handles of array parameters */
    struct { int param; uint32_t elem; } *elem_map;
    uint32_t scratch;               /* guest scratch: 4096 bytes of constants + out slots */
    int cur_tech;
    int in_begin, in_pass, cur_pass;
    uint32_t begin_flags;
    int saved_shaders;
    uint32_t saved_vs, saved_ps;
    fx_saved_stage stage[MAX_STAGES];
    fx_shader *bound_vs, *bound_ps; /* what BeginPass / CommitChanges last bound */
    fx_shader *active_vs, *active_ps;
    int bound_valid;
} fx_t;

#define FX ((fx_t *)void_com_host(THIS_))

/* ============================================================ blob access */
typedef struct { const uint8_t *b; uint32_t n; int bad; } blobr;

static uint32_t rd32(blobr *r, uint32_t off)
{
    if ((uint64_t)off + 4 > r->n) { r->bad = 1; return 0; }
    uint32_t v;
    memcpy(&v, r->b + off, 4);
    return v;
}

/* FX offsets are relative to the byte after the 8-byte header. */
#define FXB(off) (8u + (off))

static char *rd_string(blobr *r, uint32_t off)
{
    uint32_t p = FXB(off), n = rd32(r, p);
    if (r->bad || (uint64_t)p + 4 + n > r->n) { r->bad = 1; return NULL; }
    char *s = (char *)calloc(1, (size_t)n + 1);
    if (!s) { r->bad = 1; return NULL; }
    memcpy(s, r->b + p + 4, n);
    s[n] = 0;                       /* the stored length includes its terminator; the copy is zero-ended anyway */
    return s;
}

/* ============================================================= shader CTAB */
static uint16_t rd16(const uint8_t *code, uint32_t size, uint32_t off)
{
    uint16_t v = 0;
    if ((uint64_t)off + 2 <= size) memcpy(&v, code + off, 2);
    return v;
}

static uint32_t rd32c(const uint8_t *code, uint32_t size, uint32_t off)
{
    uint32_t v = 0;
    if ((uint64_t)off + 4 <= size) memcpy(&v, code + off, 4);
    return v;
}

static void parse_ctab(fx_shader *s)
{
    const uint8_t *c = s->code;
    uint32_t n = s->size, at = UINT32_MAX;
    for (uint32_t i = 4; i + 4 <= n; i += 4)
        if (!memcmp(c + i, "CTAB", 4)) { at = i + 4; break; }       /* fixed-size comment token, dword aligned */
    if (at == UINT32_MAX) return;
    uint32_t count = rd32c(c, n, at + 12), info = rd32c(c, n, at + 16);
    if (count > MAX_CONSTS) count = MAX_CONSTS;
    s->consts = (fx_const *)calloc(count ? count : 1, sizeof(fx_const));
    if (!s->consts) return;
    for (uint32_t k = 0; k < count; ++k) {
        uint32_t e = at + info + 20u * k;
        uint32_t name = rd32c(c, n, e), type = rd32c(c, n, e + 12);
        fx_const *k_ = &s->consts[s->nconst];
        if ((uint64_t)at + name >= n) continue;
        k_->name = strndup((const char *)c + at + name, n - (at + name));
        k_->set = rd16(c, n, e + 4);
        k_->reg = rd16(c, n, e + 6);
        k_->regs = rd16(c, n, e + 8);
        k_->cls = rd16(c, n, at + type);
        k_->rows = rd16(c, n, at + type + 4);
        k_->cols = rd16(c, n, at + type + 6);
        k_->elements = rd16(c, n, at + type + 8);
        k_->param = -1;
        ++s->nconst;
    }
    s->ugen = (uint32_t *)calloc(s->nconst ? (size_t)s->nconst : 1, sizeof(uint32_t));
}

/* ========================================================== preshader */
/* The 'PRES' comment of a D3DX shader: CPU code that derives constant registers from effect parameters. */
static void parse_preshader(fx_shader *s)
{
    const uint8_t *c = s->code;
    uint32_t i = 4;
    while (i + 8 <= s->size) {
        uint32_t token = rd32c(c, s->size, i);
        uint32_t len = (token & 0xFFFFu) == 0xFFFEu ? 4u * ((token >> 16) & 0x7FFFu) : 0;
        if (len >= 8 && i + 4 + len <= s->size && rd32c(c, s->size, i + 4) == 0x53455250u) break;   /* "PRES" */
        i += 4 + len;
    }
    if (i + 8 > s->size) return;
    uint32_t end = i + 4 + 4u * ((rd32c(c, s->size, i) >> 16) & 0x7FFFu);
    for (uint32_t at = i + 12; at + 8 <= end; ) {                  /* past "PRES" and its version token */
        uint32_t token = rd32c(c, s->size, at);
        uint32_t len = (token & 0xFFFFu) == 0xFFFEu ? 4u * ((token >> 16) & 0x7FFFu) : 0;
        if (len >= 4 && at + 4 + len <= end) {
            uint32_t tag = rd32c(c, s->size, at + 4);
            if (tag == 0x42415443u) {                              /* "CTAB" */
                fx_shader t;
                memset(&t, 0, sizeof t);
                t.code = c + at - 4;                               /* parse_ctab starts at offset 4 */
                t.size = len + 8;
                parse_ctab(&t);
                s->pconsts = t.consts;
                s->npconst = t.nconst;
                free(t.ugen);
            } else if (tag == 0x54494C43u) {                       /* "CLIT" */
                s->clit = c + at + 8;
                s->clit_size = len - 4;
            } else if (tag == 0x434C5846u) {                       /* "FXLC" */
                s->fxlc = c + at + 8;
                s->fxlc_size = len - 4;
            }
        }
        at += 4 + len;
    }
}

static uint32_t dev_call(const fx_t *e, int slot, int nargs, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4);
static uint32_t scratch_f(fx_t *e, const float *v, uint32_t n);
static uint32_t build_registers(const fx_param *p, const fx_const *c, float *out, uint32_t max_regs);

/* One component of a preshader operand: table 1 literal, 2 constant register. */
static float pres_read(const fx_t *e, const fx_shader *s, uint32_t table, uint32_t off)
{
    if (table == 1) {
        double v = 0;
        if (off < rd32c(s->clit, s->clit_size, 0) && 4 + 8ull * (off + 1) <= s->clit_size)
            memcpy(&v, s->clit + 4 + 8u * off, 8);
        return (float)v;
    }
    for (int i = 0; table == 2 && i < s->npconst; ++i) {
        const fx_const *c = &s->pconsts[i];
        uint32_t reg = off / 4;
        if (c->set != 2 || c->param < 0 || reg < c->reg || reg >= (uint32_t)c->reg + c->regs) continue;
        const fx_param *p = &e->params[c->param];
        float buf[4 * 256];
        uint32_t n = p->val ? build_registers(p, c, buf, 256) : 0;
        return reg - c->reg < n ? buf[4 * (reg - c->reg) + off % 4] : 0.0f;
    }
    return 0.0f;
}

/* Run the instructions and upload each output register.  Only what Onimusha 3's effects use (add, mul) and
 * mov; anything else is logged once. */
static void run_preshader(fx_t *e, fx_shader *s)
{
    if (!s->fxlc) return;
    float out[16][4];
    uint32_t reg[16];
    int nout = 0;
    uint32_t count = rd32c(s->fxlc, s->fxlc_size, 0), at = 4;
    for (uint32_t k = 0; k < count && at + 8 <= s->fxlc_size; ++k) {
        uint32_t op = rd32c(s->fxlc, s->fxlc_size, at), nsrc = rd32c(s->fxlc, s->fxlc_size, at + 4);
        uint32_t code = op >> 16, elements = op & 0xFFFFu, table[3], off[3];
        at += 8;
        if (nsrc > 2 || elements > 4) return;
        for (uint32_t j = 0; j <= nsrc; ++j) {                    /* sources, then the destination */
            if (rd32c(s->fxlc, s->fxlc_size, at)) return;          /* relative addressing */
            table[j] = rd32c(s->fxlc, s->fxlc_size, at + 4);
            off[j] = rd32c(s->fxlc, s->fxlc_size, at + 8);
            at += 12;
        }
        int scalar = (code & 0x8000u) != 0;                       /* first source is one component */
        for (uint32_t i = 0; i < elements; ++i) {
            float a = pres_read(e, s, table[0], off[0] + (scalar ? 0 : i));
            float b = nsrc > 1 ? pres_read(e, s, table[1], off[1] + i) : 0.0f, v;
            if (code == 0x1000u) v = a;
            else if (code == 0x2040u || code == 0xA040u) v = a + b;
            else if (code == 0x2050u || code == 0xA050u) v = a * b;
            else {
                static int logged;
                if (!logged++) void_log("[d3dx-fx] preshader opcode %04X is not supported", code);
                return;
            }
            uint32_t dst = off[nsrc] + i;
            if (table[nsrc] != 4) return;                          /* 4: float constant output */
            int n = 0;
            while (n < nout && reg[n] != dst / 4) ++n;
            if (n == nout) {
                if (nout == 16) return;
                reg[nout] = dst / 4;
                memset(out[nout++], 0, sizeof out[0]);
            }
            out[n][dst % 4] = v;
        }
    }
    for (int n = 0; n < nout; ++n)
        dev_call(e, s->pixel ? DEV_SETPSCONSTANTF : DEV_SETVSCONSTANTF, 3, reg[n], scratch_f(e, out[n], 1), 1, 0);
}

/* ============================================================== parsing */
static int find_param(const fx_t *e, const char *name)
{
    for (int i = 0; i < e->nparams; ++i)
        if (e->params[i].name && !strcmp(e->params[i].name, name)) return i;
    return -1;
}

static int first_param_of_type(const fx_t *e, uint32_t type)
{
    for (int i = 0; i < e->nparams; ++i) if (e->params[i].type == type) return i;
    return -1;
}

/* The pass states say "VertexShader = vsArray[g_iVertexShader]" as an array-selector expression object (ids 64
 * and 65 here) that this host does not decode. The names are the contract of this effect: the one parameter of
 * type vertexshader / pixelshader is the array and g_iVertexShader / g_iPixelShader pick the element. If an
 * effect without those names ever turns up, the first int parameter stands in and the log says so. */
static void fx_pick_selectors(fx_t *e, fx_pass *p)
{
    p->vs_array = first_param_of_type(e, PT_VERTEXSHADER);
    p->ps_array = first_param_of_type(e, PT_PIXELSHADER);
    p->vs_index = find_param(e, "g_iVertexShader");
    p->ps_index = find_param(e, "g_iPixelShader");
    if (p->vs_index < 0 && p->has_vs) { p->vs_index = first_param_of_type(e, PT_INT); void_log("[d3dx-fx] no g_iVertexShader: using int parameter %d", p->vs_index); }
    if (p->ps_index < 0 && p->has_ps) { p->ps_index = first_param_of_type(e, PT_INT); void_log("[d3dx-fx] no g_iPixelShader: using int parameter %d", p->ps_index); }
}

/* Sampler "Texture" states hold an object id this host does not resolve. HLSL source for this effect names them
 * by stem (Samp0 -> Tex0, Samp1 -> Tex1, NormalMapSampler -> NormalMap, SampMulti -> TexMulti). */
static int sampler_texture(const fx_t *e, const char *sampler)
{
    char want[64];
    if (!strncmp(sampler, "Samp", 4)) snprintf(want, sizeof want, "Tex%s", sampler + 4);
    else if (!strcmp(sampler + (strlen(sampler) > 7 ? strlen(sampler) - 7 : 0), "Sampler")) snprintf(want, sizeof want, "%.*s", (int)(strlen(sampler) - 7), sampler);
    else return -1;
    int i = find_param(e, want);
    if (i >= 0 && e->params[i].type >= PT_TEXTURE && e->params[i].type <= PT_TEXTURECUBE) return i;
    return -1;
}

static void parse_sampler(fx_t *e, fx_param *p, blobr *r, uint32_t value_off)
{
    p->samp_tex = -1;
    p->samp_addr[0] = p->samp_addr[1] = -1;
    p->samp_state[SS_ADDRU] = p->samp_state[SS_ADDRV] = 1;                       /* WRAP */
    p->samp_state[SS_MAG] = p->samp_state[SS_MIN] = p->samp_state[SS_MIP] = 2;   /* LINEAR */
    uint32_t n = rd32(r, FXB(value_off));
    if (r->bad || n > 32) return;
    for (uint32_t k = 0; k < n; ++k) {
        uint32_t at = FXB(value_off) + 4 + 16u * k;
        uint32_t op = rd32(r, at), voff = rd32(r, at + 12);
        uint32_t v = rd32(r, FXB(voff));
        if (r->bad) return;
        switch (op) {
        case FXO_SAMP_ADDRESSU: p->samp_state[SS_ADDRU] = v; break;
        case FXO_SAMP_ADDRESSV: p->samp_state[SS_ADDRV] = v; break;
        case FXO_SAMP_MAGFILTER: p->samp_state[SS_MAG] = v; break;
        case FXO_SAMP_MINFILTER: p->samp_state[SS_MIN] = v; break;
        case FXO_SAMP_MIPFILTER: p->samp_state[SS_MIP] = v; break;
        default: break;
        }
    }
    /* An address of 0 is not a D3DTEXTUREADDRESS value: that state reads a parameter (g_AddressU / V). */
    if (!p->samp_state[SS_ADDRU]) { p->samp_addr[0] = find_param(e, "g_AddressU"); p->samp_state[SS_ADDRU] = 1; }
    if (!p->samp_state[SS_ADDRV]) { p->samp_addr[1] = find_param(e, "g_AddressV"); p->samp_state[SS_ADDRV] = 1; }
    p->samp_tex = sampler_texture(e, p->name);
}

static void fx_free(fx_t *e);

static int fx_parse(fx_t *e, const uint8_t *data, uint32_t size)
{
    blobr r = { data, size, 0 };
    if (size < 16 || rd32(&r, 0) != FX_MAGIC) { void_log("[d3dx-fx] not a binary FX 2.0 effect (magic %08X, %u bytes)", size >= 4 ? rd32(&r, 0) : 0, size); return 0; }
    e->blob = (uint8_t *)malloc(size);
    if (!e->blob) return 0;
    memcpy(e->blob, data, size);
    e->blob_size = size;
    r.b = e->blob;

    uint32_t pos = FXB(rd32(&r, 4));
    uint32_t np = rd32(&r, pos), nt = rd32(&r, pos + 4);
    pos += 16;                                       /* counts: params, techniques, unknown, objects */
    if (r.bad || np > 1024 || nt > 64) return 0;
    e->params = (fx_param *)calloc(np ? np : 1, sizeof(fx_param));
    e->techs = (fx_tech *)calloc(nt ? nt : 1, sizeof(fx_tech));
    if (!e->params || !e->techs) return 0;
    e->nparams = (int)np;
    e->ntechs = (int)nt;

    /* all the parameter headers come first, then the annotation words of every parameter (as oni3_fx_parse.py) */
    struct { uint32_t toff, voff, nann; } hdr[1024];
    for (uint32_t i = 0; i < np; ++i) {
        hdr[i].toff = rd32(&r, pos);
        hdr[i].voff = rd32(&r, pos + 4);
        hdr[i].nann = rd32(&r, pos + 12);
        pos += 16;
    }
    for (uint32_t i = 0; i < np && !r.bad; ++i) {
        if (hdr[i].nann > 4096) { r.bad = 1; break; }
        pos += 8 * hdr[i].nann;                       /* annotations: not used */
    }
    if (r.bad) return 0;

    for (uint32_t i = 0; i < np; ++i) {
        fx_param *p = &e->params[i];
        uint32_t t = FXB(hdr[i].toff);
        p->type = rd32(&r, t);
        p->cls = rd32(&r, t + 4);
        uint32_t nameo = rd32(&r, t + 8), semo = rd32(&r, t + 12);
        p->elements = rd32(&r, t + 16);
        p->name = nameo ? rd_string(&r, nameo) : strdup("");
        p->semantic = semo ? rd_string(&r, semo) : strdup("");
        p->samp_tex = -1;
        p->samp_addr[0] = p->samp_addr[1] = -1;
        if (p->cls <= PC_MATRIX_COLUMNS) {            /* typedesc: ..., elements, columns, rows */
            p->cols = rd32(&r, t + 20);
            p->rows = rd32(&r, t + 24);
        }
        p->count = p->elements ? p->elements : 1;
        if (r.bad || p->count > 4096 || p->cols > 4 || p->rows > 4) { r.bad = 1; break; }
        if (p->cls <= PC_MATRIX_COLUMNS && (p->type == PT_BOOL || p->type == PT_INT || p->type == PT_FLOAT)) {
            p->per = p->rows * p->cols;
            p->nvals = p->per * p->count;
            p->val = (uint32_t *)calloc(p->nvals ? p->nvals : 1, 4);
            if (!p->val) return 0;
            for (uint32_t k = 0; k < p->nvals; ++k) {      /* default values */
                uint32_t off = FXB(hdr[i].voff) + 4 * k;
                if ((uint64_t)off + 4 <= size) memcpy(&p->val[k], e->blob + off, 4);
            }
        } else if (p->type == PT_VERTEXSHADER || p->type == PT_PIXELSHADER) {
            p->nobj = p->count;
            p->obj_ids = (uint32_t *)calloc(p->nobj, 4);
            if (!p->obj_ids) return 0;
            for (uint32_t k = 0; k < p->nobj; ++k) p->obj_ids[k] = rd32(&r, FXB(hdr[i].voff) + 4 * k);
        }
        p->gen = 1;
    }
    if (r.bad) return 0;
    for (uint32_t i = 0; i < np; ++i)                  /* samplers last: they look other parameters up by name */
        if (e->params[i].type >= PT_SAMPLER && e->params[i].type <= PT_SAMPLERCUBE) parse_sampler(e, &e->params[i], &r, hdr[i].voff);

    /* techniques, passes, states (counts are small; passes are collected as they come) */
    uint32_t cap = 0;
    for (uint32_t t = 0; t < nt && !r.bad; ++t) {
        uint32_t name = rd32(&r, pos), nann = rd32(&r, pos + 4), npass = rd32(&r, pos + 8);
        pos += 12;
        if (nann > 4096 || npass > 64) { r.bad = 1; break; }
        pos += 8 * nann;
        fx_tech *tc = &e->techs[t];
        tc->name = rd_string(&r, name);
        tc->first_pass = e->npasses;
        tc->npass = (int)npass;
        if (e->npasses + (int)npass > (int)cap) {
            cap = (uint32_t)(e->npasses + (int)npass) + 8;
            fx_pass *np2 = (fx_pass *)realloc(e->passes, cap * sizeof(fx_pass));
            if (!np2) return 0;
            e->passes = np2;
        }
        for (uint32_t k = 0; k < npass && !r.bad; ++k) {
            uint32_t pname = rd32(&r, pos), pann = rd32(&r, pos + 4), nst = rd32(&r, pos + 8);
            pos += 12;
            if (pann > 4096 || nst > 256) { r.bad = 1; break; }
            pos += 8 * pann;
            fx_pass *ps = &e->passes[e->npasses++];
            memset(ps, 0, sizeof *ps);
            ps->name = pname ? rd_string(&r, pname) : strdup("");
            for (uint32_t s = 0; s < nst; ++s) {
                uint32_t op = rd32(&r, pos);
                pos += 16;                              /* op, index, type offset, value offset */
                if (op == FXO_VERTEXSHADER) ps->has_vs = 1;
                else if (op == FXO_PIXELSHADER) ps->has_ps = 1;
                else void_log("[d3dx-fx] pass %s: state %u is not applied", ps->name ? ps->name : "?", op);
            }
            fx_pick_selectors(e, ps);
        }
    }
    if (r.bad) return 0;

    /* shader objects: [id][size][bytecode ... 0x0000FFFF], found as tools/oni3_fx_parse.py does */
    uint32_t nsh = 0, shcap = 0;
    for (uint32_t p = 8; p + 12 <= size; p += 4) {
        uint32_t sz = rd32(&r, p), tok = rd32(&r, p + 4);
        uint32_t hi = tok >> 16;
        if (!((hi == 0xFFFE || hi == 0xFFFF) && sz > 8 && sz < 16384 && (uint64_t)p + 4 + sz <= size)) continue;
        if (rd32(&r, p + 4 + sz - 4) != 0xFFFFu) continue;
        if (nsh == shcap) {
            shcap = shcap ? shcap * 2 : 64;
            fx_shader *ns = (fx_shader *)realloc(e->shaders, shcap * sizeof(fx_shader));
            if (!ns) return 0;
            e->shaders = ns;
        }
        fx_shader *s = &e->shaders[nsh++];
        memset(s, 0, sizeof *s);
        s->id = rd32(&r, p - 4);
        s->pixel = hi == 0xFFFF;
        s->code = e->blob + p + 4;
        s->size = sz;
        parse_ctab(s);
        parse_preshader(s);
        for (int c = 0; c < s->nconst; ++c) s->consts[c].param = find_param(e, s->consts[c].name);
        for (int c = 0; c < s->npconst; ++c) s->pconsts[c].param = find_param(e, s->pconsts[c].name);
        p += 4 + sz - 4;                                /* the loop's += 4 steps past the end token */
    }
    e->nshaders = (int)nsh;
    if (r.bad) return 0;
    for (int i = 0; i < e->nparams; ++i) {
        const fx_param *a = &e->params[i];
        if (a->type != PT_VERTEXSHADER && a->type != PT_PIXELSHADER) continue;
        for (uint32_t k = 0; k < a->nobj; ++k) {
            int found = 0;
            for (int s = 0; s < e->nshaders; ++s) if (e->shaders[s].id == a->obj_ids[k]) found = 1;
            if (!found) void_log("[d3dx-fx] %s[%u]: object %u has no shader", a->name, k, a->obj_ids[k]);
        }
    }
    return e->ntechs > 0 && e->npasses > 0;
}

/* ================================================================ device */
static uint32_t dev_call(const fx_t *e, int slot, int nargs, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    uint32_t args[5] = { e->device, a1, a2, a3, a4 };
    uint32_t va = MEM32(MEM32(e->device) + 4u * (uint32_t)slot);
    return void_call_guest(va, nargs + 1, args, 1);
}

static void obj_addref(uint32_t o) { if (o) { uint32_t a = o; void_call_guest(MEM32(MEM32(o) + 4), 1, &a, 1); } }
static void obj_release(uint32_t o) { if (o) { uint32_t a = o; void_call_guest(MEM32(MEM32(o) + 8), 1, &a, 1); } }

static uint32_t ensure_handle(fx_t *e, fx_shader *s)
{
    if (!s) return 0;
    if (s->handle || s->create_failed) return s->handle;
    s->guest_code = void_galloc(s->size + 4);
    memcpy(GPTR(s->guest_code), s->code, s->size);
    uint32_t out = e->scratch + 4096;
    MEM32(out) = 0;
    uint32_t hr = dev_call(e, s->pixel ? DEV_CREATEPIXELSHADER : DEV_CREATEVERTEXSHADER, 2, s->guest_code, out, 0, 0);
    if (hr != FX_OK || !MEM32(out)) {
        void_log("[d3dx-fx] Create%sShader(id %u) failed: %08X", s->pixel ? "Pixel" : "Vertex", s->id, hr);
        s->create_failed = 1;
        return 0;
    }
    s->handle = MEM32(out);
    return s->handle;
}

/* The shader a pass assigns: array[selector], or NULL. */
static fx_shader *pick_shader(fx_t *e, const fx_pass *p, int pixel)
{
    int has = pixel ? p->has_ps : p->has_vs, arr = pixel ? p->ps_array : p->vs_array, idx = pixel ? p->ps_index : p->vs_index;
    if (!has || arr < 0 || idx < 0) return NULL;
    const fx_param *a = &e->params[arr], *sel = &e->params[idx];
    if (!sel->val || !sel->nvals) return NULL;
    uint32_t i = sel->type == PT_FLOAT ? (uint32_t)(int32_t)*(const float *)&sel->val[0] : sel->val[0];
    if (i >= a->nobj) { void_log("[d3dx-fx] %s = %u is outside %s[%u]", sel->name, i, a->name, a->nobj); return NULL; }
    for (int s = 0; s < e->nshaders; ++s)
        if (e->shaders[s].id == a->obj_ids[i] && e->shaders[s].pixel == pixel) return &e->shaders[s];
    return NULL;
}

/* ============================================================ parameters */
static float pv(const fx_param *p, uint32_t i)
{
    if (i >= p->nvals) return 0.0f;
    if (p->type == PT_FLOAT) { float f; memcpy(&f, &p->val[i], 4); return f; }
    return (float)(int32_t)p->val[i];
}

static void put_num(fx_param *p, uint32_t i, uint32_t raw, int src)     /* src: 0 float bits, 1 int, 2 bool */
{
    if (i >= p->nvals) return;
    float f; int32_t n;
    if (src == 0) { memcpy(&f, &raw, 4); n = (int32_t)f; } else { n = (int32_t)raw; f = (float)n; }
    if (src == 2) { n = raw != 0; f = (float)n; }
    if (p->type == PT_FLOAT) memcpy(&p->val[i], &f, 4);
    else if (p->type == PT_INT) p->val[i] = (uint32_t)n;
    else if (p->type == PT_BOOL) p->val[i] = src == 0 ? (f != 0.0f) : (n != 0);
}

static uint32_t get_num(const fx_param *p, uint32_t i, int dst)
{
    float f = pv(p, i);
    if (dst == 0) { uint32_t u; memcpy(&u, &f, 4); return u; }
    if (dst == 2) return f != 0.0f;
    return (uint32_t)(int32_t)f;
}

/* Handles: cookies in a guest block (params, techniques, passes, array elements) or a name string. */
enum { H_NONE, H_PARAM, H_TECH, H_PASS };

static int resolve(fx_t *e, uint32_t h, uint32_t *elem)
{
    *elem = 0;
    if (!h) return H_NONE << 16;
    if (h >= e->hbase && h < e->hbase + 8u * e->nh && !((h - e->hbase) & 7)) {
        uint32_t k = (h - e->hbase) / 8;
        if (k < (uint32_t)e->nparams) return (H_PARAM << 16) | (int)k;
        k -= (uint32_t)e->nparams;
        if (k < (uint32_t)e->ntechs) return (H_TECH << 16) | (int)k;
        return (H_PASS << 16) | (int)(k - (uint32_t)e->ntechs);
    }
    if (e->nelem && h >= e->ebase && h < e->ebase + 8u * e->nelem && !((h - e->ebase) & 7)) {
        uint32_t k = (h - e->ebase) / 8;
        *elem = e->elem_map[k].elem;
        return (H_PARAM << 16) | e->elem_map[k].param;
    }
    if (!void_vm_readable(h, 1)) return H_NONE << 16;
    const uint8_t *s = (const uint8_t *)GPTR(h);
    for (int i = 0; i < e->nparams; ++i) {              /* a name: compare up to the first difference only */
        const char *n = e->params[i].name;
        size_t k = 0;
        while (n[k] && s[k] == (uint8_t)n[k]) ++k;
        if (!n[k] && !s[k]) return (H_PARAM << 16) | i;
    }
    for (int i = 0; i < e->ntechs; ++i) {
        const char *n = e->techs[i].name;
        size_t k = 0;
        while (n[k] && s[k] == (uint8_t)n[k]) ++k;
        if (!n[k] && !s[k]) return (H_TECH << 16) | i;
    }
    return H_NONE << 16;
}

#define HKIND(r) ((r) >> 16)
#define HIDX(r) ((r) & 0xFFFF)

static fx_param *param_of(fx_t *e, uint32_t h, uint32_t *elem)
{
    int r = resolve(e, h, elem);
    return HKIND(r) == H_PARAM ? &e->params[HIDX(r)] : NULL;
}

static uint32_t guest_str(uint32_t *cache, const char *s)
{
    if (!*cache) *cache = void_gstrdup(s ? s : "");
    return *cache;
}

/* ================================================================ COM */
COM_METHOD(fx, QueryInterface, 3)
{
    static const uint8_t iid_unknown[16] = {0,0,0,0,0,0,0,0,0xC0,0,0,0,0,0,0,0x46};
    static const uint8_t iid_base[16] = {0xAC,0x18,0x7C,0x01,0x3F,0x10,0x17,0x44,0x8C,0x51,0x6B,0xF6,0xEF,0x1E,0x56,0xBE};
    static const uint8_t iid_effect[16] = {0xB3,0xB4,0xCE,0xF6,0x4C,0x4E,0xDD,0x40,0xB8,0x83,0x8D,0x8D,0xE5,0xEA,0x0C,0xD5};
    if (!ARG(2)) return FX_INVALIDCALL;
    if (void_guid_equal(ARG(1), iid_unknown) || void_guid_equal(ARG(1), iid_base) || void_guid_equal(ARG(1), iid_effect)) {
        void_com_addref(&FX->com);
        MEM32(ARG(2)) = THIS_;
        return FX_OK;
    }
    MEM32(ARG(2)) = 0;
    return FX_NOINTERFACE;
}
COM_METHOD(fx, AddRef, 1) { return void_com_addref(&FX->com); }
COM_METHOD(fx, Release, 1) { return void_com_release(&FX->com); }

#define FX_UNSUPPORTED(name, nargs) \
    COM_METHOD(fx, name, nargs) { void_log("[d3dx-fx] ID3DXEffect::" #name " is not supported (caller %08X)", g_cur_func); return FX_INVALIDCALL; }
#define FX_NULL(name, nargs) COM_METHOD(fx, name, nargs) { return 0; }

COM_METHOD(fx, GetDesc, 2)
{
    uint32_t d = ARG(1);
    if (!d) return FX_INVALIDCALL;
    MEM32(d) = 0;                                       /* Creator */
    MEM32(d + 4) = (uint32_t)FX->nparams;
    MEM32(d + 8) = (uint32_t)FX->ntechs;
    MEM32(d + 12) = 0;                                  /* Functions */
    return FX_OK;
}

COM_METHOD(fx, GetParameterDesc, 3)
{
    fx_t *e = FX;
    uint32_t elem, d = ARG(2);
    fx_param *p = param_of(e, ARG(1), &elem);
    if (!p || !d) return FX_INVALIDCALL;
    MEM32(d) = guest_str(&p->gname, p->name);
    MEM32(d + 4) = p->semantic[0] ? guest_str(&p->gsemantic, p->semantic) : 0;
    MEM32(d + 8) = p->cls;
    MEM32(d + 12) = p->type;
    MEM32(d + 16) = p->rows;
    MEM32(d + 20) = p->cols;
    MEM32(d + 24) = p->elements;
    MEM32(d + 28) = 0;                                  /* Annotations */
    MEM32(d + 32) = 0;                                  /* StructMembers */
    MEM32(d + 36) = 0;                                  /* Flags */
    MEM32(d + 40) = p->nvals * 4;                       /* Bytes */
    return FX_OK;
}

COM_METHOD(fx, GetTechniqueDesc, 3)
{
    fx_t *e = FX;
    uint32_t el, d = ARG(2);
    int r = ARG(1) ? resolve(e, ARG(1), &el) : (H_TECH << 16);
    if (HKIND(r) != H_TECH || !d) return FX_INVALIDCALL;
    static uint32_t names[64];
    MEM32(d) = guest_str(&names[HIDX(r) & 63], e->techs[HIDX(r)].name);
    MEM32(d + 4) = (uint32_t)e->techs[HIDX(r)].npass;
    MEM32(d + 8) = 0;
    return FX_OK;
}

COM_METHOD(fx, GetPassDesc, 3)
{
    fx_t *e = FX;
    uint32_t el, d = ARG(2);
    int r = resolve(e, ARG(1), &el);
    if (HKIND(r) != H_PASS || !d) return FX_INVALIDCALL;
    static uint32_t names[64];
    MEM32(d) = guest_str(&names[HIDX(r) & 63], e->passes[HIDX(r)].name);
    MEM32(d + 4) = 0;
    MEM32(d + 8) = 0;                                   /* pVertexShaderFunction */
    MEM32(d + 12) = 0;                                  /* pPixelShaderFunction */
    return FX_OK;
}

FX_UNSUPPORTED(GetFunctionDesc, 3)

COM_METHOD(fx, GetParameter, 3)
{
    fx_t *e = FX;
    uint32_t i = ARG(2);
    if (ARG(1) || i >= (uint32_t)e->nparams) return 0;     /* struct members are not supported */
    return e->hbase + 8u * i;
}

COM_METHOD(fx, GetParameterByName, 3)
{
    fx_t *e = FX;
    uint32_t el;
    if (ARG(1) || !ARG(2)) return 0;
    int r = resolve(e, ARG(2), &el);
    return HKIND(r) == H_PARAM ? e->hbase + 8u * (uint32_t)HIDX(r) : 0;
}

COM_METHOD(fx, GetParameterBySemantic, 3)
{
    fx_t *e = FX;
    if (ARG(1) || !ARG(2) || !void_vm_readable(ARG(2), 1)) return 0;
    const uint8_t *s = (const uint8_t *)GPTR(ARG(2));
    for (int i = 0; i < e->nparams; ++i) {
        const char *n = e->params[i].semantic;
        size_t k = 0;
        while (n[k] && s[k] == (uint8_t)n[k]) ++k;
        if (n[0] && !n[k] && !s[k]) return e->hbase + 8u * (uint32_t)i;
    }
    return 0;
}

COM_METHOD(fx, GetParameterElement, 3)
{
    fx_t *e = FX;
    uint32_t el, i = ARG(2);
    int r = resolve(e, ARG(1), &el);
    if (HKIND(r) != H_PARAM || i >= e->params[HIDX(r)].count) return 0;
    for (uint32_t k = 0; k < e->nelem; ++k)
        if (e->elem_map[k].param == HIDX(r) && e->elem_map[k].elem == i) return e->ebase + 8u * k;
    return 0;
}

COM_METHOD(fx, GetTechnique, 2) { return ARG(1) < (uint32_t)FX->ntechs ? FX->hbase + 8u * ((uint32_t)FX->nparams + ARG(1)) : 0; }

COM_METHOD(fx, GetTechniqueByName, 2)
{
    fx_t *e = FX;
    uint32_t el;
    int r = resolve(e, ARG(1), &el);
    return HKIND(r) == H_TECH ? e->hbase + 8u * ((uint32_t)e->nparams + (uint32_t)HIDX(r)) : 0;
}

COM_METHOD(fx, GetPass, 3)
{
    fx_t *e = FX;
    uint32_t el, i = ARG(2);
    int r = resolve(e, ARG(1), &el);
    if (HKIND(r) != H_TECH || i >= (uint32_t)e->techs[HIDX(r)].npass) return 0;
    return e->hbase + 8u * ((uint32_t)e->nparams + (uint32_t)e->ntechs + (uint32_t)e->techs[HIDX(r)].first_pass + i);
}

COM_METHOD(fx, GetPassByName, 3)
{
    fx_t *e = FX;
    uint32_t el;
    int r = resolve(e, ARG(1), &el);
    if (HKIND(r) != H_TECH || !ARG(2) || !void_vm_readable(ARG(2), 1)) return 0;
    const uint8_t *s = (const uint8_t *)GPTR(ARG(2));
    fx_tech *t = &e->techs[HIDX(r)];
    for (int i = 0; i < t->npass; ++i) {
        const char *n = e->passes[t->first_pass + i].name;
        size_t k = 0;
        while (n[k] && s[k] == (uint8_t)n[k]) ++k;
        if (!n[k] && !s[k]) return e->hbase + 8u * ((uint32_t)e->nparams + (uint32_t)e->ntechs + (uint32_t)(t->first_pass + i));
    }
    return 0;
}

FX_NULL(GetFunction, 2)
FX_NULL(GetFunctionByName, 2)
FX_NULL(GetAnnotation, 3)
FX_NULL(GetAnnotationByName, 3)

/* ---- values ---- */
#define PARAM_OR_FAIL(var, h) uint32_t el_; fx_param *var = param_of(FX, (h), &el_); if (!var) return FX_INVALIDCALL
#define BUMP(p) do { ++(p)->gen; } while (0)

static uint32_t set_value(fx_param *p, uint32_t elem, uint32_t data, uint32_t byte_off, uint32_t bytes)
{
    uint32_t start = elem * p->per * 4 + byte_off;
    if (!p->val || start > p->nvals * 4 || !data) return FX_INVALIDCALL;
    if (bytes > p->nvals * 4 - start) bytes = p->nvals * 4 - start;
    if (!void_vm_readable(data, bytes ? bytes : 1)) return FX_INVALIDCALL;
    memcpy((uint8_t *)p->val + start, GPTR(data), bytes);
    BUMP(p);
    return FX_OK;
}

COM_METHOD(fx, SetValue, 4) { PARAM_OR_FAIL(p, ARG(1)); return set_value(p, el_, ARG(2), 0, ARG(3)); }
COM_METHOD(fx, SetRawValue, 5) { PARAM_OR_FAIL(p, ARG(1)); return set_value(p, el_, ARG(2), ARG(3), ARG(4)); }

COM_METHOD(fx, GetValue, 4)
{
    PARAM_OR_FAIL(p, ARG(1));
    uint32_t start = el_ * p->per * 4, bytes = ARG(3);
    if (!p->val || start > p->nvals * 4 || !ARG(2)) return FX_INVALIDCALL;
    if (bytes > p->nvals * 4 - start) bytes = p->nvals * 4 - start;
    memcpy(GPTR(ARG(2)), (uint8_t *)p->val + start, bytes);
    return FX_OK;
}

static uint32_t set_scalars(fx_param *p, uint32_t elem, uint32_t data, uint32_t count, int src)
{
    if (!p->val || !data) return FX_INVALIDCALL;
    for (uint32_t i = 0; i < count; ++i) put_num(p, elem * p->per + i, MEM32(data + 4 * i), src);
    BUMP(p);
    return FX_OK;
}

static uint32_t get_scalars(const fx_param *p, uint32_t elem, uint32_t data, uint32_t count, int dst)
{
    if (!p->val || !data) return FX_INVALIDCALL;
    for (uint32_t i = 0; i < count; ++i) MEM32(data + 4 * i) = get_num(p, elem * p->per + i, dst);
    return FX_OK;
}

COM_METHOD(fx, SetBool, 3) { PARAM_OR_FAIL(p, ARG(1)); uint32_t v = ARG(2); if (!p->val) return FX_INVALIDCALL; put_num(p, el_ * p->per, v, 2); BUMP(p); return FX_OK; }
COM_METHOD(fx, GetBool, 3) { PARAM_OR_FAIL(p, ARG(1)); if (!p->val || !ARG(2)) return FX_INVALIDCALL; MEM32(ARG(2)) = get_num(p, el_ * p->per, 2); return FX_OK; }
COM_METHOD(fx, SetBoolArray, 4) { PARAM_OR_FAIL(p, ARG(1)); return set_scalars(p, el_, ARG(2), ARG(3), 2); }
COM_METHOD(fx, GetBoolArray, 4) { PARAM_OR_FAIL(p, ARG(1)); return get_scalars(p, el_, ARG(2), ARG(3), 2); }
COM_METHOD(fx, SetInt, 3) { PARAM_OR_FAIL(p, ARG(1)); uint32_t v = ARG(2); if (!p->val) return FX_INVALIDCALL; put_num(p, el_ * p->per, v, 1); BUMP(p); return FX_OK; }
COM_METHOD(fx, GetInt, 3) { PARAM_OR_FAIL(p, ARG(1)); if (!p->val || !ARG(2)) return FX_INVALIDCALL; MEM32(ARG(2)) = get_num(p, el_ * p->per, 1); return FX_OK; }
COM_METHOD(fx, SetIntArray, 4) { PARAM_OR_FAIL(p, ARG(1)); return set_scalars(p, el_, ARG(2), ARG(3), 1); }
COM_METHOD(fx, GetIntArray, 4) { PARAM_OR_FAIL(p, ARG(1)); return get_scalars(p, el_, ARG(2), ARG(3), 1); }
COM_METHOD(fx, SetFloat, 3) { PARAM_OR_FAIL(p, ARG(1)); uint32_t v = ARG(2); if (!p->val) return FX_INVALIDCALL; put_num(p, el_ * p->per, v, 0); BUMP(p); return FX_OK; }
COM_METHOD(fx, GetFloat, 3) { PARAM_OR_FAIL(p, ARG(1)); if (!p->val || !ARG(2)) return FX_INVALIDCALL; MEM32(ARG(2)) = get_num(p, el_ * p->per, 0); return FX_OK; }
COM_METHOD(fx, SetFloatArray, 4) { PARAM_OR_FAIL(p, ARG(1)); return set_scalars(p, el_, ARG(2), ARG(3), 0); }
COM_METHOD(fx, GetFloatArray, 4) { PARAM_OR_FAIL(p, ARG(1)); return get_scalars(p, el_, ARG(2), ARG(3), 0); }

/* A D3DXVECTOR4 fills the parameter's columns; an array element takes four floats each. */
static uint32_t set_vectors(fx_param *p, uint32_t elem, uint32_t data, uint32_t count)
{
    if (!p->val || !data) return FX_INVALIDCALL;
    for (uint32_t k = 0; k < count && elem + k < p->count; ++k)
        for (uint32_t c = 0; c < 4 && c < p->per; ++c) put_num(p, (elem + k) * p->per + c, MEM32(data + 16 * k + 4 * c), 0);
    BUMP(p);
    return FX_OK;
}

static uint32_t get_vectors(const fx_param *p, uint32_t elem, uint32_t data, uint32_t count)
{
    if (!p->val || !data) return FX_INVALIDCALL;
    for (uint32_t k = 0; k < count && elem + k < p->count; ++k)
        for (uint32_t c = 0; c < 4; ++c) MEM32(data + 16 * k + 4 * c) = c < p->per ? get_num(p, (elem + k) * p->per + c, 0) : 0;
    return FX_OK;
}

COM_METHOD(fx, SetVector, 3) { PARAM_OR_FAIL(p, ARG(1)); return set_vectors(p, el_, ARG(2), 1); }
COM_METHOD(fx, GetVector, 3) { PARAM_OR_FAIL(p, ARG(1)); return get_vectors(p, el_, ARG(2), 1); }
COM_METHOD(fx, SetVectorArray, 4) { PARAM_OR_FAIL(p, ARG(1)); return set_vectors(p, el_, ARG(2), ARG(3)); }
COM_METHOD(fx, GetVectorArray, 4) { PARAM_OR_FAIL(p, ARG(1)); return get_vectors(p, el_, ARG(2), ARG(3)); }

/* A D3DXMATRIX is 16 floats, row-major. The parameter keeps rows x cols of it, row-major too. */
static uint32_t set_matrices(fx_param *p, uint32_t elem, uint32_t data, uint32_t count, int transpose)
{
    if (!p->val || !data) return FX_INVALIDCALL;
    for (uint32_t k = 0; k < count && elem + k < p->count; ++k)
        for (uint32_t r = 0; r < p->rows; ++r)
            for (uint32_t c = 0; c < p->cols; ++c)
                put_num(p, (elem + k) * p->per + r * p->cols + c, MEM32(data + 64 * k + 4 * (transpose ? c * 4 + r : r * 4 + c)), 0);
    BUMP(p);
    return FX_OK;
}

static uint32_t get_matrices(const fx_param *p, uint32_t elem, uint32_t data, uint32_t count, int transpose)
{
    if (!p->val || !data) return FX_INVALIDCALL;
    for (uint32_t k = 0; k < count && elem + k < p->count; ++k) {
        for (uint32_t i = 0; i < 16; ++i) MEM32(data + 64 * k + 4 * i) = 0;
        for (uint32_t r = 0; r < p->rows; ++r)
            for (uint32_t c = 0; c < p->cols; ++c)
                MEM32(data + 64 * k + 4 * (transpose ? c * 4 + r : r * 4 + c)) = get_num(p, (elem + k) * p->per + r * p->cols + c, 0);
    }
    return FX_OK;
}

COM_METHOD(fx, SetMatrix, 3) { PARAM_OR_FAIL(p, ARG(1)); return set_matrices(p, el_, ARG(2), 1, 0); }
COM_METHOD(fx, GetMatrix, 3) { PARAM_OR_FAIL(p, ARG(1)); return get_matrices(p, el_, ARG(2), 1, 0); }
COM_METHOD(fx, SetMatrixArray, 4) { PARAM_OR_FAIL(p, ARG(1)); return set_matrices(p, el_, ARG(2), ARG(3), 0); }
COM_METHOD(fx, GetMatrixArray, 4) { PARAM_OR_FAIL(p, ARG(1)); return get_matrices(p, el_, ARG(2), ARG(3), 0); }
COM_METHOD(fx, SetMatrixTranspose, 3) { PARAM_OR_FAIL(p, ARG(1)); return set_matrices(p, el_, ARG(2), 1, 1); }
COM_METHOD(fx, GetMatrixTranspose, 3) { PARAM_OR_FAIL(p, ARG(1)); return get_matrices(p, el_, ARG(2), 1, 1); }
COM_METHOD(fx, SetMatrixTransposeArray, 4) { PARAM_OR_FAIL(p, ARG(1)); return set_matrices(p, el_, ARG(2), ARG(3), 1); }
COM_METHOD(fx, GetMatrixTransposeArray, 4) { PARAM_OR_FAIL(p, ARG(1)); return get_matrices(p, el_, ARG(2), ARG(3), 1); }

/* An array of D3DXMATRIX pointers: each element is read through its pointer. */
static uint32_t set_matrix_pointers(fx_param *p, uint32_t elem, uint32_t ptrs, uint32_t count, int transpose)
{
    if (!p->val || !ptrs) return FX_INVALIDCALL;
    for (uint32_t k = 0; k < count && elem + k < p->count; ++k) {
        uint32_t m = MEM32(ptrs + 4 * k);
        if (!m) continue;
        for (uint32_t r = 0; r < p->rows; ++r)
            for (uint32_t c = 0; c < p->cols; ++c)
                put_num(p, (elem + k) * p->per + r * p->cols + c, MEM32(m + 4 * (transpose ? c * 4 + r : r * 4 + c)), 0);
    }
    BUMP(p);
    return FX_OK;
}
COM_METHOD(fx, SetMatrixPointerArray, 4) { PARAM_OR_FAIL(p, ARG(1)); return set_matrix_pointers(p, el_, ARG(2), ARG(3), 0); }
COM_METHOD(fx, SetMatrixTransposePointerArray, 4) { PARAM_OR_FAIL(p, ARG(1)); return set_matrix_pointers(p, el_, ARG(2), ARG(3), 1); }
FX_UNSUPPORTED(GetMatrixPointerArray, 4)
FX_UNSUPPORTED(GetMatrixTransposePointerArray, 4)

FX_UNSUPPORTED(SetString, 3)
FX_UNSUPPORTED(GetString, 3)

COM_METHOD(fx, SetTexture, 3)
{
    PARAM_OR_FAIL(p, ARG(1));
    if (p->type < PT_TEXTURE || p->type > PT_TEXTURECUBE) return FX_INVALIDCALL;
    uint32_t t = ARG(2);
    if (t == p->guest_tex) { BUMP(p); return FX_OK; }
    obj_addref(t);
    obj_release(p->guest_tex);
    p->guest_tex = t;
    BUMP(p);
    return FX_OK;
}

COM_METHOD(fx, GetTexture, 3)
{
    PARAM_OR_FAIL(p, ARG(1));
    if (p->type < PT_TEXTURE || p->type > PT_TEXTURECUBE || !ARG(2)) return FX_INVALIDCALL;
    obj_addref(p->guest_tex);
    MEM32(ARG(2)) = p->guest_tex;
    return FX_OK;
}

FX_UNSUPPORTED(GetPixelShader, 3)
FX_UNSUPPORTED(GetVertexShader, 3)

COM_METHOD(fx, SetArrayRange, 4) { return FX_OK; }                /* a hint: every element is kept */
COM_METHOD(fx, GetPool, 2) { if (ARG(1)) MEM32(ARG(1)) = 0; return FX_OK; }

/* ---- technique / pass ---- */
COM_METHOD(fx, SetTechnique, 2)
{
    fx_t *e = FX;
    uint32_t el;
    int r = resolve(e, ARG(1), &el);
    if (HKIND(r) != H_TECH) return FX_INVALIDCALL;
    e->cur_tech = HIDX(r);
    return FX_OK;
}

COM_METHOD(fx, GetCurrentTechnique, 1) { return FX->hbase + 8u * ((uint32_t)FX->nparams + (uint32_t)FX->cur_tech); }
COM_METHOD(fx, ValidateTechnique, 2) { return FX_OK; }

COM_METHOD(fx, FindNextValidTechnique, 3)
{
    fx_t *e = FX;
    uint32_t el, d = ARG(2);
    int r = ARG(1) ? resolve(e, ARG(1), &el) : (H_TECH << 16) | 0xFFFF;
    int next = HKIND(r) == H_TECH ? (HIDX(r) == 0xFFFF ? 0 : HIDX(r) + 1) : -1;
    if (next < 0 || next >= e->ntechs || !d) return FX_NOTFOUND;
    static uint32_t names[64];
    MEM32(d) = guest_str(&names[next & 63], e->techs[next].name);
    MEM32(d + 4) = (uint32_t)e->techs[next].npass;
    MEM32(d + 8) = 0;
    return FX_OK;
}

COM_METHOD(fx, IsParameterUsed, 3) { return 1; }

/* ---- binding ---- */
static uint32_t scratch_f(fx_t *e, const float *v, uint32_t n)
{
    memcpy(GPTR(e->scratch), v, n * 16);
    return e->scratch;
}

/* One float4 constant from a parameter, in the shape its CTAB entry asks for (the D3DX rules: element-wise,
 * column-major matrices upload their columns, row-major their rows). */
static uint32_t build_registers(const fx_param *p, const fx_const *c, float *out, uint32_t max_regs)
{
    uint32_t elements = c->elements ? c->elements : 1;
    uint32_t regs = c->regs > max_regs ? max_regs : c->regs;
    uint32_t regs_per = c->regs / elements;
    if (!regs_per) regs_per = 1;
    memset(out, 0, (size_t)regs * 16);
    for (uint32_t e = 0; e < elements; ++e) {
        if (e >= p->count) break;
        uint32_t base = e * p->per;
        for (uint32_t r = 0; r < regs_per; ++r) {
            uint32_t reg = e * regs_per + r;
            if (reg >= regs) return regs;
            float *o = out + 4 * reg;
            for (uint32_t k = 0; k < 4; ++k) {
                float v = 0.0f;
                if (c->cls == PC_MATRIX_COLUMNS) {              /* register r is column r */
                    if (r < c->cols && k < c->rows && k < p->rows && r < p->cols) v = pv(p, base + k * p->cols + r);
                } else if (c->cls == PC_MATRIX_ROWS) {          /* register r is row r */
                    if (r < c->rows && k < c->cols && r < p->rows && k < p->cols) v = pv(p, base + r * p->cols + k);
                } else if (r == 0 && k < c->cols && k < p->per) {   /* scalar, vector */
                    v = pv(p, base + k);
                }
                o[k] = v;
            }
        }
    }
    return regs;
}

static void save_stage(fx_t *e, uint32_t stage)
{
    fx_saved_stage *s = &e->stage[stage];
    if (s->saved || (e->begin_flags & (FXF_DONOTSAVESTATE | FXF_DONOTSAVESAMPLERSTATE))) return;
    uint32_t out = e->scratch + 4096;
    MEM32(out) = 0;
    dev_call(e, DEV_GETTEXTURE, 2, stage, out, 0, 0);
    s->tex = MEM32(out);                                        /* AddRef'd by the device */
    for (int i = 0; i < 5; ++i) {
        MEM32(out) = 0;
        dev_call(e, DEV_GETSAMPLERSTATE, 3, stage, samp_types[i], out, 0);
        s->v[i] = MEM32(out);
    }
    s->saved = 1;
}

static uint32_t sampler_sig(const fx_t *e, const fx_param *sp)
{
    uint32_t sig = 1;
    if (sp->samp_tex >= 0) sig += e->params[sp->samp_tex].gen * 7u;
    if (sp->samp_addr[0] >= 0) sig += e->params[sp->samp_addr[0]].gen * 31u;
    if (sp->samp_addr[1] >= 0) sig += e->params[sp->samp_addr[1]].gen * 131u;
    return sig;
}

static void apply_sampler(fx_t *e, const fx_param *sp, uint32_t stage)
{
    if (stage >= MAX_STAGES) return;
    save_stage(e, stage);
    uint32_t tex = sp->samp_tex >= 0 ? e->params[sp->samp_tex].guest_tex : 0;
    dev_call(e, DEV_SETTEXTURE, 2, stage, tex, 0, 0);
    uint32_t v[5];
    for (int i = 0; i < 5; ++i) v[i] = sp->samp_state[i];
    for (int a = 0; a < 2; ++a) {
        if (sp->samp_addr[a] < 0) continue;
        const fx_param *ap = &e->params[sp->samp_addr[a]];
        uint32_t m = ap->nvals ? (uint32_t)(int32_t)pv(ap, 0) : 0;
        v[a] = m ? m : 1;                                       /* 0 is not an address mode: WRAP */
    }
    for (int i = 0; i < 5; ++i) dev_call(e, DEV_SETSAMPLERSTATE, 3, stage, samp_types[i], v[i], 0);
}

static void upload_stage(fx_t *e, fx_shader *s, int force)
{
    if (!s) return;
    fx_shader **active = s->pixel ? &e->active_ps : &e->active_vs;
    if (*active != s || force) { memset(s->ugen, 0, (size_t)s->nconst * sizeof(uint32_t)); *active = s; }
    for (int i = 0; i < s->nconst; ++i) {
        const fx_const *c = &s->consts[i];
        if (c->param < 0) continue;
        const fx_param *p = &e->params[c->param];
        if (c->set == 3) {                                      /* sampler stage */
            uint32_t sig = sampler_sig(e, p);
            if (s->ugen[i] == sig) continue;
            s->ugen[i] = sig;
            apply_sampler(e, p, c->reg);
            continue;
        }
        if (!p->val || s->ugen[i] == p->gen) continue;
        s->ugen[i] = p->gen;
        float buf[4 * 256];
        uint32_t limit = c->set == 2 ? (s->pixel ? 224u : 256u) : 16u;
        if (c->reg >= limit) continue;
        uint32_t max = limit - c->reg;
        uint32_t n = build_registers(p, c, buf, max > 256 ? 256 : max);
        if (!n) continue;
        if (c->set == 2) {
            dev_call(e, s->pixel ? DEV_SETPSCONSTANTF : DEV_SETVSCONSTANTF, 3, c->reg, scratch_f(e, buf, n), n, 0);
        } else if (c->set == 1) {                               /* int4 registers */
            int32_t iv[4 * 16];
            for (uint32_t k = 0; k < 4 * n && k < 64; ++k) iv[k] = (int32_t)buf[k];
            memcpy(GPTR(e->scratch), iv, n * 16);
            dev_call(e, s->pixel ? DEV_SETPSCONSTANTI : DEV_SETVSCONSTANTI, 3, c->reg, e->scratch, n, 0);
        } else {                                                /* bool registers */
            for (uint32_t k = 0; k < n; ++k) MEM32(e->scratch + 4 * k) = buf[4 * k] != 0.0f;
            dev_call(e, s->pixel ? DEV_SETPSCONSTANTB : DEV_SETVSCONSTANTB, 3, c->reg, e->scratch, n, 0);
        }
    }
}

/* Choose the vs / ps from the two indices, bind them, upload their constants. */
static void apply_pass(fx_t *e, int force)
{
    const fx_pass *p = &e->passes[e->cur_pass];
    fx_shader *vs = pick_shader(e, p, 0), *ps = pick_shader(e, p, 1);
    if (p->has_vs && (force || vs != e->bound_vs || !e->bound_valid)) {
        dev_call(e, DEV_SETVERTEXSHADER, 1, ensure_handle(e, vs), 0, 0, 0);
        e->bound_vs = vs;
    }
    if (p->has_ps && (force || ps != e->bound_ps || !e->bound_valid)) {
        dev_call(e, DEV_SETPIXELSHADER, 1, ensure_handle(e, ps), 0, 0, 0);
        e->bound_ps = ps;
    }
    e->bound_valid = 1;
    if (vs && vs->handle) { upload_stage(e, vs, force); run_preshader(e, vs); }
    if (ps && ps->handle) { upload_stage(e, ps, force); run_preshader(e, ps); }
}

COM_METHOD(fx, Begin, 3)
{
    fx_t *e = FX;
    if (e->in_begin) return FX_INVALIDCALL;
    e->in_begin = 1;
    e->begin_flags = ARG(2);
    e->bound_valid = 0;
    e->bound_vs = e->bound_ps = e->active_vs = e->active_ps = NULL;
    memset(e->stage, 0, sizeof e->stage);
    e->saved_shaders = 0;
    if (!(e->begin_flags & (FXF_DONOTSAVESTATE | FXF_DONOTSAVESHADERSTATE))) {
        uint32_t out = e->scratch + 4096;
        MEM32(out) = 0;
        dev_call(e, DEV_GETVERTEXSHADER, 1, out, 0, 0, 0);
        e->saved_vs = MEM32(out);
        MEM32(out) = 0;
        dev_call(e, DEV_GETPIXELSHADER, 1, out, 0, 0, 0);
        e->saved_ps = MEM32(out);
        e->saved_shaders = 1;
    }
    if (ARG(1)) MEM32(ARG(1)) = (uint32_t)e->techs[e->cur_tech].npass;
    return FX_OK;
}

COM_METHOD(fx, BeginPass, 2)
{
    fx_t *e = FX;
    if (!e->in_begin || e->in_pass || ARG(1) >= (uint32_t)e->techs[e->cur_tech].npass) return FX_INVALIDCALL;
    e->in_pass = 1;
    e->cur_pass = e->techs[e->cur_tech].first_pass + (int)ARG(1);
    apply_pass(e, 1);
    return FX_OK;
}

COM_METHOD(fx, CommitChanges, 1)
{
    fx_t *e = FX;
    if (!e->in_pass) return FX_OK;
    apply_pass(e, 0);
    return FX_OK;
}

COM_METHOD(fx, EndPass, 1)
{
    fx_t *e = FX;
    if (!e->in_pass) return FX_INVALIDCALL;
    e->in_pass = 0;
    return FX_OK;
}

COM_METHOD(fx, End, 1)
{
    fx_t *e = FX;
    if (!e->in_begin) return FX_INVALIDCALL;
    e->in_pass = 0;
    e->in_begin = 0;
    if (e->saved_shaders) {                                     /* put back what Begin found */
        dev_call(e, DEV_SETVERTEXSHADER, 1, e->saved_vs, 0, 0, 0);
        dev_call(e, DEV_SETPIXELSHADER, 1, e->saved_ps, 0, 0, 0);
        obj_release(e->saved_vs);
        obj_release(e->saved_ps);
        e->saved_vs = e->saved_ps = 0;
        e->saved_shaders = 0;
    }
    for (uint32_t i = 0; i < MAX_STAGES; ++i) {
        fx_saved_stage *s = &e->stage[i];
        if (!s->saved) continue;
        dev_call(e, DEV_SETTEXTURE, 2, i, s->tex, 0, 0);
        obj_release(s->tex);
        for (int k = 0; k < 5; ++k) dev_call(e, DEV_SETSAMPLERSTATE, 3, i, samp_types[k], s->v[k], 0);
        s->saved = 0;
    }
    e->bound_valid = 0;
    e->bound_vs = e->bound_ps = e->active_vs = e->active_ps = NULL;
    return FX_OK;
}

COM_METHOD(fx, GetDevice, 2)
{
    fx_t *e = FX;
    if (!ARG(1)) return FX_INVALIDCALL;
    obj_addref(e->device);
    MEM32(ARG(1)) = e->device;
    return FX_OK;
}

/* Shaders are not default-pool resources, so nothing is lost; the next pass just rebinds and re-uploads. */
COM_METHOD(fx, OnLostDevice, 1) { FX->bound_valid = 0; FX->bound_vs = FX->bound_ps = FX->active_vs = FX->active_ps = NULL; return FX_OK; }
COM_METHOD(fx, OnResetDevice, 1) { FX->bound_valid = 0; FX->bound_vs = FX->bound_ps = FX->active_vs = FX->active_ps = NULL; return FX_OK; }

/* The game keeps D3DX's own state handling; a custom state manager is not called. */
COM_METHOD(fx, SetStateManager, 2) { return ARG(1) ? FX_INVALIDCALL : FX_OK; }
COM_METHOD(fx, GetStateManager, 2) { if (ARG(1)) MEM32(ARG(1)) = 0; return FX_OK; }
FX_UNSUPPORTED(BeginParameterBlock, 1)
FX_UNSUPPORTED(EndParameterBlock, 1)
FX_UNSUPPORTED(ApplyParameterBlock, 2)
FX_UNSUPPORTED(DeleteParameterBlock, 2)
FX_UNSUPPORTED(CloneEffect, 3)

/* ID3DXEffect: 3 IUnknown + 54 ID3DXBaseEffect + 22 own = 79 slots, in header order. */
static const void_fn fx_methods[79] = {
    fx_QueryInterface, fx_AddRef, fx_Release,
    fx_GetDesc, fx_GetParameterDesc, fx_GetTechniqueDesc, fx_GetPassDesc, fx_GetFunctionDesc,
    fx_GetParameter, fx_GetParameterByName, fx_GetParameterBySemantic, fx_GetParameterElement,
    fx_GetTechnique, fx_GetTechniqueByName, fx_GetPass, fx_GetPassByName,
    fx_GetFunction, fx_GetFunctionByName, fx_GetAnnotation, fx_GetAnnotationByName,
    fx_SetValue, fx_GetValue, fx_SetBool, fx_GetBool, fx_SetBoolArray, fx_GetBoolArray,
    fx_SetInt, fx_GetInt, fx_SetIntArray, fx_GetIntArray,
    fx_SetFloat, fx_GetFloat, fx_SetFloatArray, fx_GetFloatArray,
    fx_SetVector, fx_GetVector, fx_SetVectorArray, fx_GetVectorArray,
    fx_SetMatrix, fx_GetMatrix, fx_SetMatrixArray, fx_GetMatrixArray,
    fx_SetMatrixPointerArray, fx_GetMatrixPointerArray,
    fx_SetMatrixTranspose, fx_GetMatrixTranspose, fx_SetMatrixTransposeArray, fx_GetMatrixTransposeArray,
    fx_SetMatrixTransposePointerArray, fx_GetMatrixTransposePointerArray,
    fx_SetString, fx_GetString, fx_SetTexture, fx_GetTexture, fx_GetPixelShader, fx_GetVertexShader,
    fx_SetArrayRange,
    fx_GetPool, fx_SetTechnique, fx_GetCurrentTechnique, fx_ValidateTechnique, fx_FindNextValidTechnique,
    fx_IsParameterUsed, fx_Begin, fx_BeginPass, fx_CommitChanges, fx_EndPass, fx_End, fx_GetDevice,
    fx_OnLostDevice, fx_OnResetDevice, fx_SetStateManager, fx_GetStateManager,
    fx_BeginParameterBlock, fx_EndParameterBlock, fx_ApplyParameterBlock, fx_DeleteParameterBlock,
    fx_CloneEffect, fx_SetRawValue,
};
static void_com_class fx_class = { "ID3DXEffect", 79, fx_methods, 0 };

/* ============================================================ lifetime */
static void fx_free(fx_t *e)
{
    for (int i = 0; i < e->nshaders; ++i) {
        fx_shader *s = &e->shaders[i];
        if (s->handle) obj_release(s->handle);
        if (s->guest_code) void_gfree(s->guest_code);
        for (int c = 0; c < s->nconst; ++c) free(s->consts[c].name);
        free(s->consts);
        for (int c = 0; c < s->npconst; ++c) free(s->pconsts[c].name);
        free(s->pconsts);
        free(s->ugen);
    }
    for (int i = 0; i < e->nparams; ++i) {
        fx_param *p = &e->params[i];
        obj_release(p->guest_tex);
        free(p->name); free(p->semantic); free(p->val); free(p->obj_ids);
        if (p->gname) void_gfree(p->gname);
        if (p->gsemantic) void_gfree(p->gsemantic);
    }
    for (int i = 0; i < e->ntechs; ++i) free(e->techs[i].name);
    for (int i = 0; i < e->npasses; ++i) free(e->passes[i].name);
    if (e->hbase) void_gfree(e->hbase);
    if (e->ebase) void_gfree(e->ebase);
    if (e->scratch) void_gfree(e->scratch);
    if (e->device) obj_release(e->device);
    free(e->elem_map); free(e->shaders); free(e->passes); free(e->techs); free(e->params); free(e->blob);
}

static void fx_destroy(void_com_object *o)
{
    fx_t *e = (fx_t *)o;
    fx_free(e);
    free(e);
}

/* HRESULT D3DXCreateEffect(pDevice, pSrcData, SrcDataLen, pDefines, pInclude, Flags, pPool, ppEffect, ppCompilationErrors) */
WINAPI_EXPORT(D3DX, D3DXCreateEffect, 9)
{
    uint32_t device = ARG(0), data = ARG(1), len = ARG(2), out = ARG(7), errors = ARG(8);
    if (errors) MEM32(errors) = 0;
    if (!out) return FX_INVALIDCALL;
    MEM32(out) = 0;
    if (!device || !data || !len || !void_vm_readable(data, len)) return FX_INVALIDCALL;

    fx_t *e = (fx_t *)calloc(1, sizeof *e);
    if (!e) return FX_OUTOFMEMORY;
    if (!fx_parse(e, (const uint8_t *)GPTR(data), len)) {
        void_log("[d3dx-fx] D3DXCreateEffect: the effect data could not be parsed (%u bytes)", len);
        fx_free(e);
        free(e);
        return FX_INVALIDDATA;
    }
    e->device = device;
    obj_addref(device);
    e->scratch = void_galloc(4096 + 64);

    uint32_t narr = 0;
    for (int i = 0; i < e->nparams; ++i) if (e->params[i].elements && e->params[i].val) narr += e->params[i].elements;
    e->nh = (uint32_t)(e->nparams + e->ntechs + e->npasses);
    e->hbase = void_galloc(8u * (e->nh ? e->nh : 1));
    e->nelem = narr;
    if (narr) {
        e->ebase = void_galloc(8u * narr);
        e->elem_map = (__typeof__(e->elem_map))calloc(narr, sizeof *e->elem_map);
        uint32_t k = 0;
        for (int i = 0; i < e->nparams; ++i)
            if (e->params[i].elements && e->params[i].val)
                for (uint32_t j = 0; j < e->params[i].elements; ++j) { e->elem_map[k].param = i; e->elem_map[k].elem = j; ++k; }
    }
    void_log("[d3dx-fx] effect: %d parameters, %d technique(s), %d pass(es), %d shaders", e->nparams, e->ntechs, e->npasses, e->nshaders);

    MEM32(out) = void_com_wrap(&e->com, &fx_class, 0);
    e->com.destroy = fx_destroy;
    return FX_OK;
}
