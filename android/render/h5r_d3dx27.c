/* d3dx9_27.dll texture loaders on the native renderer (Onimusha 3).
 *
 * Oni3.exe imports D3DXCreateTextureFromFileExW, D3DXCreateTextureFromFileInMemoryEx, D3DXFilterTexture,
 * D3DXLoadSurfaceFromSurface and D3DXComputeNormalMap from d3dx9_27.dll. d3dx9.c (the D3DX of the shell
 * builds) is not compiled into the APK engines (tools/build_android.py OLD_RENDERER), so without this file
 * those imports were left as trapping stubs ("5 host import gaps").
 *
 * Images: DDS (any format d3d_format_find knows, DXT included: the DXT levels go through LockRect like the
 * game's own loaders, so the renderer converts them) and PNG/JPG/BMP/TGA through stb_image, decoded to
 * A8R8G8B8. The format is decided by the contents, not by the extension. */
#include "h5r_internal.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_ONLY_TGA
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#include "stb_image.h"
#pragma GCC diagnostic pop

#define DX27 "d3dx9_27.dll"
#define X27_DEFAULT 0xFFFFFFFFu
#define X27_DEFAULT_NONPOW2 0xFFFFFFFEu
#define X27_FROM_FILE 0xFFFFFFFDu
#define X27_ERR_INVALIDDATA 0x88760B59u

#define X27_LOG(...) void_log("[d3dx] " __VA_ARGS__)

/* ------------------------------------------------------------------ DDS */
typedef struct {
    uint32_t width, height, mips, format, cube;
    uint32_t data_offset;
} x27_image;

static uint32_t x27_dds_format(const uint8_t *pf)
{
    uint32_t flags, fourcc, bits, r, g, b, a;
    memcpy(&flags, pf + 4, 4); memcpy(&fourcc, pf + 8, 4); memcpy(&bits, pf + 12, 4);
    memcpy(&r, pf + 16, 4); memcpy(&g, pf + 20, 4); memcpy(&b, pf + 24, 4); memcpy(&a, pf + 28, 4);
    if (flags & 0x4) return fourcc;                              /* DDPF_FOURCC (also numeric D3DFMTs) */
    if (flags & 0x40) {                                          /* DDPF_RGB */
        if (bits == 32) {
            if (r == 0xFF0000 && g == 0xFF00 && b == 0xFF) return (flags & 1) && a ? 21 : 22;
            if (r == 0xFF && g == 0xFF00 && b == 0xFF0000) return (flags & 1) && a ? 32 : 33;
            if (r == 0x3FF00000 && g == 0xFFC00 && b == 0x3FF) return 35;
            if (r == 0x3FF && g == 0xFFC00 && b == 0x3FF00000) return 31;
            if (r == 0xFFFF && g == 0xFFFF0000) return 34;
        }
        if (bits == 24) return 20;
        if (bits == 16) {
            if (r == 0xF800 && g == 0x7E0 && b == 0x1F) return 23;
            if (r == 0x7C00 && g == 0x3E0 && b == 0x1F) return (flags & 1) && a ? 25 : 24;
            if (r == 0xF00 && g == 0xF0 && b == 0xF) return 26;
        }
    }
    if (flags & 0x20000) {                                       /* DDPF_LUMINANCE */
        if (bits == 8) return 50;
        if (bits == 16) return (flags & 1) ? 51 : 81;
    }
    if ((flags & 0x2) && bits == 8) return 28;                   /* DDPF_ALPHA */
    return 0;
}

static int x27_parse_dds(const uint8_t *data, uint32_t size, x27_image *im)
{
    if (size < 128 || memcmp(data, "DDS ", 4)) return 0;
    const uint8_t *h = data + 4;
    uint32_t caps2;
    memcpy(&im->height, h + 8, 4);
    memcpy(&im->width, h + 12, 4);
    memcpy(&im->mips, h + 24, 4);
    memcpy(&caps2, h + 108, 4);
    if (!im->mips) im->mips = 1;
    im->format = x27_dds_format(h + 72);
    im->cube = (caps2 & 0x200) ? 1 : 0;
    if (caps2 & 0x200000) return 0;                              /* volume textures: not used here */
    im->data_offset = 128;
    return im->width && im->height && im->format && d3d_format_find(im->format) != NULL;
}

/* PNG/JPG/BMP/TGA -> BGRA bytes (A8R8G8B8 in memory). Returns a malloc'ed buffer, w*h*4 bytes. */
static uint8_t *x27_decode_stb(const uint8_t *data, uint32_t size, uint32_t *w, uint32_t *h)
{
    int iw = 0, ih = 0, comp = 0;
    uint8_t *px = stbi_load_from_memory(data, (int)size, &iw, &ih, &comp, 4);
    if (!px || iw <= 0 || ih <= 0) {
        X27_LOG("image not supported (%u bytes, magic %02X %02X %02X %02X): %s", size, size > 0 ? data[0] : 0,
                size > 1 ? data[1] : 0, size > 2 ? data[2] : 0, size > 3 ? data[3] : 0,
                stbi_failure_reason() ? stbi_failure_reason() : "?");
        if (px) stbi_image_free(px);
        return NULL;
    }
    size_t n = (size_t)iw * (size_t)ih;
    uint8_t *out = (uint8_t *)malloc(n * 4);
    if (out)
        for (size_t i = 0; i < n; ++i) {                          /* RGBA -> BGRA */
            out[i * 4 + 0] = px[i * 4 + 2];
            out[i * 4 + 1] = px[i * 4 + 1];
            out[i * 4 + 2] = px[i * 4 + 0];
            out[i * 4 + 3] = px[i * 4 + 3];
        }
    stbi_image_free(px);
    *w = (uint32_t)iw;
    *h = (uint32_t)ih;
    return out;
}

static uint32_t x27_level_bytes(const d3d_format *f, uint32_t w, uint32_t h)
{
    return d3d_format_pitch(f, w) * d3d_format_rows(f, h);
}

static void x27_fill_info(uint32_t out, uint32_t w, uint32_t h, uint32_t mips, uint32_t format, uint32_t cube,
    uint32_t file_format)
{
    if (!out || !void_vm_writable(out, 28)) return;
    MEM32(out) = w; MEM32(out + 4) = h; MEM32(out + 8) = 1; MEM32(out + 12) = mips;
    MEM32(out + 16) = format; MEM32(out + 20) = cube ? 5 : 3; MEM32(out + 24) = file_format;
}

/* D3DXIMAGE_FILEFORMAT of a non-DDS file: BMP 0, JPG 1, TGA 2, PNG 3. */
static uint32_t x27_file_format(const uint8_t *d, uint32_t size)
{
    if (size >= 2 && d[0] == 'B' && d[1] == 'M') return 0;
    if (size >= 3 && d[0] == 0xFF && d[1] == 0xD8) return 1;
    if (size >= 4 && d[0] == 0x89 && d[1] == 'P') return 3;
    return 2;
}

/* ------------------------------------------------------------ texture */
static uint32_t x27_dim(uint32_t requested, uint32_t file)
{
    return (requested == X27_DEFAULT || requested == X27_DEFAULT_NONPOW2 || requested == X27_FROM_FILE || !requested)
        ? file : requested;
}

/* Wraps level data of a file (or of a decoded image) in a new texture and returns its guest handle in *out. */
static uint32_t x27_make_texture(const uint8_t *data, uint32_t size, int is_dds, uint32_t width, uint32_t height,
    uint32_t mips, uint32_t usage, uint32_t format, uint32_t pool, uint32_t filter, uint32_t out)
{
    if (!h5r_dev || !out || !void_vm_writable(out, 4)) return D3DERR_INVALIDCALL;
    x27_image im;
    uint8_t *decoded = NULL;
    if (is_dds) {
        if (!x27_parse_dds(data, size, &im)) {
            X27_LOG("texture data is not a supported DDS (%u bytes, magic %.4s)", size, (const char *)data);
            return X27_ERR_INVALIDDATA;
        }
    } else {
        uint32_t dw, dh;
        decoded = x27_decode_stb(data, size, &dw, &dh);
        if (!decoded) return X27_ERR_INVALIDDATA;
        im.width = dw; im.height = dh; im.mips = 1; im.format = 21; im.cube = 0; im.data_offset = 0;
        data = decoded;
        size = dw * dh * 4;
    }
    const d3d_format *ff = d3d_format_find(im.format);
    if (!ff) { free(decoded); return X27_ERR_INVALIDDATA; }

    /* D3DX_SKIP_DDS_MIP_LEVELS(n, filter): drop the n largest file levels. */
    uint32_t skip = (is_dds && filter != X27_DEFAULT && ((filter >> 26) & 0x1F)) ? (filter >> 26) & 0x1F : 0;
    if (skip >= im.mips) skip = im.mips - 1;
    uint32_t fw = im.width >> skip ? im.width >> skip : 1, fh = im.height >> skip ? im.height >> skip : 1;
    uint32_t file_levels = im.mips - skip;
    uint32_t tw = x27_dim(width, fw), th = x27_dim(height, fh);

    /* A requested format that is not a block format: converted from the file's. Otherwise the file's. */
    uint32_t fmt = (format == 0 || format == X27_DEFAULT || format == X27_FROM_FILE) ? im.format : format;
    const d3d_format *tf = d3d_format_find(fmt);
    if (!tf || tf->depth || (tf->block_bytes && fmt != im.format)) { fmt = im.format; tf = ff; }
    int convert = fmt != im.format;

    /* A different size than the file: a power-of-two smaller one starts from a file level; anything
     * else is resampled from level 0 (non-block formats only). */
    int resample = 0;
    if (tw != fw || th != fh) {
        uint32_t k = 1;
        while (k < file_levels && ((fw >> k) > tw || (fh >> k) > th)) ++k;
        uint32_t kw = fw >> k ? fw >> k : 1, kh = fh >> k ? fh >> k : 1;
        if (k < file_levels && kw == tw && kh == th) {
            skip += k; file_levels -= k; fw = kw; fh = kh;
        } else if (!ff->block_bytes && !ff->depth && !tf->block_bytes) {
            resample = 1;
        } else {
            X27_LOG("resize %ux%u -> %ux%u not supported for format %u: using file size", fw, fh, tw, th, im.format);
            tw = fw; th = fh;
        }
    }
    uint32_t levels = (mips == X27_FROM_FILE) ? file_levels : (mips == X27_DEFAULT || mips == 0) ? 0 : mips;

    h5r_texture *t = h5r_texture_new(h5r_dev, im.cube ? D3DRTYPE_CUBETEXTURE : D3DRTYPE_TEXTURE, tw, th, 1, levels,
                                     usage, fmt, pool);
    if (!t) { free(decoded); return D3DERR_INVALIDCALL; }

    uint32_t offset = im.data_offset;
    int faces = im.cube ? 6 : 1;
    uint32_t filled = 0;
    for (int face = 0; face < faces; ++face) {
        for (uint32_t l = 0; l < im.mips; ++l) {
            uint32_t lw = im.width >> l ? im.width >> l : 1, lh = im.height >> l ? im.height >> l : 1;
            uint32_t bytes = x27_level_bytes(ff, lw, lh);
            if ((uint64_t)offset + bytes > size) { X27_LOG("truncated image"); goto done; }
            if (l >= skip && l - skip < t->levels) {
                uint32_t tl = l - skip;
                uint32_t tlw = tw >> tl ? tw >> tl : 1, tlh = th >> tl ? th >> tl : 1;
                if (convert || (resample && tl == 0)) {
                    /* decode to RGBA floats, resample when sizes differ, encode into the target format */
                    float *px = (float *)malloc((size_t)lw * lh * 16);
                    float *scaled = NULL;
                    if (!px) goto done;
                    d3d_format_decode(ff, data + offset, lw, lh, d3d_format_pitch(ff, lw), px);
                    const float *src = px;
                    if (lw != tlw || lh != tlh) {
                        scaled = (float *)malloc((size_t)tlw * tlh * 16);
                        if (!scaled) { free(px); goto done; }
                        d3d_rgba_resample(px, lw, lh, scaled, tlw, tlh);
                        src = scaled;
                    }
                    uint32_t pitch = d3d_format_pitch(tf, tlw);
                    uint8_t *conv = (uint8_t *)calloc(1, (size_t)pitch * tlh + 16);
                    int ok = conv != NULL;
                    for (uint32_t y = 0; ok && y < tlh; ++y)
                        ok = d3d_format_encode(fmt, src + (size_t)y * tlw * 4, tlw, conv + (size_t)y * pitch);
                    if (ok) { h5r_texture_fill_level(t, (uint32_t)face, tl, conv, pitch); filled++; }
                    else X27_LOG("cannot convert format %u to %u", im.format, fmt);
                    free(conv); free(scaled); free(px);
                } else if (lw == tlw && lh == tlh) {
                    h5r_texture_fill_level(t, (uint32_t)face, tl, data + offset, d3d_format_pitch(ff, lw));
                    filled++;
                }
            }
            offset += bytes;
        }
    }
done:
    if (t->levels > file_levels || (resample && t->levels > 1)) h5r_texture_generate_mips(t);
    MEM32(out) = h5r_texture_wrap(t);
    X27_LOG("texture %ux%u levels %u/%u format %u (file %u) pool %u filled %u = %08X", tw, th, t->levels, file_levels, fmt,
            im.format, pool, filled, MEM32(out));
    free(decoded);
    return D3D_OK;
}

/* Image from memory: DDS by its magic, anything else through stb_image. */
static uint32_t x27_create_from_memory(const uint8_t *data, uint32_t size, uint32_t width, uint32_t height,
    uint32_t mips, uint32_t usage, uint32_t format, uint32_t pool, uint32_t filter, uint32_t out)
{
    if (!data || size < 4) return X27_ERR_INVALIDDATA;
    return x27_make_texture(data, size, !memcmp(data, "DDS ", 4), width, height, mips, usage, format, pool, filter, out);
}

/* D3DXCreateTextureFromFileInMemoryEx(device, data, size, w, h, mips, usage, format, pool, filter, mipfilter,
 *   colorkey, srcinfo, palette, texture) */
WINAPI_EXPORT(DX27, D3DXCreateTextureFromFileInMemoryEx, 15)
{
    uint32_t size = ARG(2);
    if (!ARG(1) || !size || !void_vm_readable(ARG(1), size)) return D3DERR_INVALIDCALL;
    const uint8_t *data = (const uint8_t *)GPTR(ARG(1));
    if (ARG(12)) {
        if (!memcmp(data, "DDS ", 4)) {
            x27_image im;
            if (x27_parse_dds(data, size, &im)) x27_fill_info(ARG(12), im.width, im.height, im.mips, im.format, im.cube, 4);
        } else {
            int w, h, c;
            if (stbi_info_from_memory(data, (int)size, &w, &h, &c))
                x27_fill_info(ARG(12), (uint32_t)w, (uint32_t)h, 1, 21, 0, x27_file_format(data, size));
        }
    }
    return x27_create_from_memory(data, size, ARG(3), ARG(4), ARG(5), ARG(6), ARG(7), ARG(8), ARG(9), ARG(14));
}

static uint8_t *x27_read_file(uint32_t name_va, uint32_t *size)
{
    char *name = name_va ? void_wstr_utf8(name_va) : NULL;
    char *host = name ? void_path_to_host(name) : NULL;
    uint8_t *data = NULL;
    FILE *f = host ? fopen(host, "rb") : NULL;
    if (f) {
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (n > 0 && n < (1 << 30)) {
            data = (uint8_t *)malloc((size_t)n);
            if (data && fread(data, 1, (size_t)n, f) != (size_t)n) { free(data); data = NULL; }
            else *size = (uint32_t)n;
        }
        fclose(f);
    }
    if (data) X27_LOG("file %s (%u bytes)", name ? name : "(null)", *size);
    else
        X27_LOG("cannot read %s -> host %s (%s)", name ? name : "(null)", host ? host : "(unmapped)",
                host ? strerror(errno) : "no mapping");
    free(name);
    free(host);
    return data;
}

/* D3DXCreateTextureFromFileExW(device, file, w, h, mips, usage, format, pool, filter, mipfilter, colorkey,
 *   srcinfo, palette, texture) */
WINAPI_EXPORT(DX27, D3DXCreateTextureFromFileExW, 14)
{
    uint32_t size = 0;
    uint8_t *data = x27_read_file(ARG(1), &size);
    if (!data) return D3DERR_NOTFOUND;
    if (ARG(11)) {
        if (size >= 4 && !memcmp(data, "DDS ", 4)) {
            x27_image im;
            if (x27_parse_dds(data, size, &im)) x27_fill_info(ARG(11), im.width, im.height, im.mips, im.format, im.cube, 4);
        } else {
            int w, h, c;
            if (stbi_info_from_memory(data, (int)size, &w, &h, &c))
                x27_fill_info(ARG(11), (uint32_t)w, (uint32_t)h, 1, 21, 0, x27_file_format(data, size));
        }
    }
    uint32_t hr = x27_create_from_memory(data, size, ARG(2), ARG(3), ARG(4), ARG(5), ARG(6), ARG(7), ARG(8), ARG(13));
    free(data);
    return hr;
}

/* D3DXFilterTexture(texture, palette, source level, filter): the levels below the source one. */
WINAPI_EXPORT(DX27, D3DXFilterTexture, 4)
{
    if (!ARG(0) || !h5r_is_texture(ARG(0))) return D3DERR_INVALIDCALL;
    h5r_texture_generate_mips((h5r_texture *)void_com_host(ARG(0)));
    return D3D_OK;
}

/* ------------------------------------------------------------ surfaces */
/* The pixels of a rect of a surface as RGBA floats (w*h*4), from its guest copy or read back from the GPU. */
static float *x27_surface_pixels(h5r_surface *s, const uint32_t *rect)
{
    if (!s->fmt || s->fmt->depth) return NULL;
    uint32_t mem = s->sysmem;
    if (!mem && s->container && s->container->sysmem) mem = s->container->sysmem[s->face * s->container->levels + s->level];
    int temporary = 0;
    if (!mem) {
        if (s->fmt->block_bytes) return NULL;
        mem = void_galloc(s->pitch * d3d_format_rows(s->fmt, s->height));
        if (!mem) return NULL;
        temporary = 1;
        if (!h5r_read_surface(s, mem, s->pitch, s->format)) { void_gfree(mem); return NULL; }
    }
    uint32_t bx = s->fmt->block_bytes ? rect[0] & ~3u : rect[0], by = s->fmt->block_bytes ? rect[1] & ~3u : rect[1];
    uint32_t bw = s->fmt->block_bytes ? ((rect[2] + 3) & ~3u) - bx : rect[2] - rect[0];
    uint32_t bh = s->fmt->block_bytes ? ((rect[3] + 3) & ~3u) - by : rect[3] - rect[1];
    uint32_t sw = rect[2] - rect[0], sh = rect[3] - rect[1];
    uint32_t offset = s->fmt->block_bytes ? (by / 4) * s->pitch + (bx / 4) * s->fmt->block_bytes
                                          : by * s->pitch + bx * (s->fmt->bits / 8);
    float *px = (float *)malloc((size_t)bw * bh * 16);
    if (px) {
        d3d_format_decode(s->fmt, (const uint8_t *)GPTR(mem + offset), bw, bh, s->pitch, px);
        if (bw != sw || bh != sh)
            for (uint32_t y = 0; y < sh; ++y)
                memmove(px + (size_t)y * sw * 4, px + ((size_t)(rect[1] - by + y) * bw + rect[0] - bx) * 4, (size_t)sw * 16);
    }
    if (temporary) void_gfree(mem);
    return px;
}

/* D3DXLoadSurfaceFromSurface(dst, dstpal, dstrect, src, srcpal, srcrect, filter, colorkey) */
WINAPI_EXPORT(DX27, D3DXLoadSurfaceFromSurface, 8)
{
    uint32_t dst = ARG(0), src = ARG(3), dstrect = ARG(2), srcrect = ARG(5), filter = ARG(6);
    if (!dst || !src || (dstrect && !void_vm_readable(dstrect, 16)) || (srcrect && !void_vm_readable(srcrect, 16)))
        return D3DERR_INVALIDCALL;
    uint32_t dst_w, dst_h, dst_format, src_w, src_h, src_format;
    if (h5r_d3dx_load_surface(dst, NULL, NULL, &dst_w, &dst_h, &dst_format) != 0 ||
        h5r_d3dx_load_surface(src, NULL, NULL, &src_w, &src_h, &src_format) != 0)
        return D3DERR_INVALIDCALL;                  /* not surfaces of this renderer */
    uint32_t sr[4] = { 0, 0, src_w, src_h }, dr[4] = { 0, 0, dst_w, dst_h };
    for (int i = 0; i < 4; ++i) {
        if (srcrect) sr[i] = MEM32(srcrect + 4u * (uint32_t)i);
        if (dstrect) dr[i] = MEM32(dstrect + 4u * (uint32_t)i);
    }
    if (sr[2] <= sr[0] || sr[3] <= sr[1] || sr[2] > src_w || sr[3] > src_h ||
        dr[2] <= dr[0] || dr[3] <= dr[1] || dr[2] > dst_w || dr[3] > dst_h)
        return D3DERR_INVALIDCALL;
    uint32_t sw = sr[2] - sr[0], sh = sr[3] - sr[1], dw = dr[2] - dr[0], dh = dr[3] - dr[1];
    if ((uint64_t)sw * sh > (1u << 26) || (uint64_t)dw * dh > (1u << 26)) return E_OUTOFMEMORY_;
    float *px = x27_surface_pixels((h5r_surface *)void_com_host(src), sr);
    if (!px) {
        X27_LOG("D3DXLoadSurfaceFromSurface: format %u source cannot be read", src_format);
        return D3DERR_INVALIDCALL;
    }
    if (ARG(7)) {                                   /* colour key: matching texels become transparent */
        for (uint64_t i = 0; i < (uint64_t)sw * sh; ++i) {
            uint32_t color;
            d3d_format_encode(21, px + i * 4, 1, (uint8_t *)&color);
            if (color == ARG(7)) memset(px + i * 4, 0, 16);
        }
    }
    if (sw != dw || sh != dh) {
        float *scaled = (float *)calloc((size_t)dw * dh, 16);
        if (!scaled) { free(px); return E_OUTOFMEMORY_; }
        if ((filter & 7u) == 2u) {                  /* D3DX_FILTER_POINT */
            for (uint32_t y = 0; y < dh; ++y) {
                uint32_t sy = (uint32_t)(((2ull * y + 1) * sh) / (2ull * dh));
                for (uint32_t x = 0; x < dw; ++x) {
                    uint32_t sx = (uint32_t)(((2ull * x + 1) * sw) / (2ull * dw));
                    memcpy(scaled + ((size_t)y * dw + x) * 4, px + ((size_t)sy * sw + sx) * 4, 16);
                }
            }
        } else {
            d3d_rgba_resample(px, sw, sh, scaled, dw, dh);
        }
        free(px);
        px = scaled;
    }
    int ok = h5r_d3dx_load_surface(dst, dr, px, &dst_w, &dst_h, &dst_format) == 1;
    free(px);
    if (!ok) X27_LOG("D3DXLoadSurfaceFromSurface: format %u destination unsupported", dst_format);
    return ok ? D3D_OK : D3DERR_INVALIDCALL;
}

/* D3DXComputeNormalMap(dst texture, src texture, palette, flags, channel, amplitude): a height map in
 * the source's channel becomes a tangent-space normal map in level 0 of the destination (central
 * differences, amplitude-scaled), then the destination's mips are regenerated. Flags: MIRROR_U 1,
 * MIRROR_V 2 (default: wrap), INVERTSIGN 8, COMPUTE_OCCLUSION 16 (alpha stays 1 here). Channels: R 1,
 * G 2, B 4, A 8, luminance 16. */
WINAPI_EXPORT(DX27, D3DXComputeNormalMap, 6)
{
    uint32_t dtex = ARG(0), stex = ARG(1), flags = ARG(3), channel = ARG(4);
    float amplitude;
    uint32_t abits = ARG(5);
    memcpy(&amplitude, &abits, 4);
    if (!dtex || !stex || !h5r_is_texture(dtex) || !h5r_is_texture(stex)) return D3DERR_INVALIDCALL;
    h5r_texture *dt = (h5r_texture *)void_com_host(dtex), *st = (h5r_texture *)void_com_host(stex);
    uint32_t dsg = h5r_texture_surface(dt, 0, 0), ssg = h5r_texture_surface(st, 0, 0);
    uint32_t sw, sh, sf, dw, dh, df;
    if (!dsg || !ssg || h5r_d3dx_load_surface(ssg, NULL, NULL, &sw, &sh, &sf) != 0 ||
        h5r_d3dx_load_surface(dsg, NULL, NULL, &dw, &dh, &df) != 0)
        return D3DERR_INVALIDCALL;
    if ((uint64_t)sw * sh > (1u << 26) || (uint64_t)dw * dh > (1u << 26)) return E_OUTOFMEMORY_;
    uint32_t full[4] = { 0, 0, sw, sh };
    float *src = x27_surface_pixels((h5r_surface *)void_com_host(ssg), full);
    if (!src) {
        X27_LOG("D3DXComputeNormalMap: source format %u cannot be read", sf);
        return D3DERR_INVALIDCALL;
    }
    float *height = (float *)malloc((size_t)sw * sh * sizeof(float));
    float *out = (float *)malloc((size_t)dw * dh * 16);
    if (!height || !out) { free(src); free(height); free(out); return E_OUTOFMEMORY_; }
    for (size_t i = 0; i < (size_t)sw * sh; ++i) {
        const float *p = src + i * 4;
        height[i] = channel & 16u ? 0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2]
                  : channel & 8u ? p[3] : channel & 4u ? p[2] : channel & 2u ? p[1] : p[0];
    }
    free(src);
    float sign = (flags & 8u) ? -1.0f : 1.0f;
    for (uint32_t y = 0; y < dh; ++y) {
        uint32_t sy = (uint32_t)(((uint64_t)y * sh) / dh);
        for (uint32_t x = 0; x < dw; ++x) {
            uint32_t sx = (uint32_t)(((uint64_t)x * sw) / dw);
            uint32_t xl = sx ? sx - 1 : ((flags & 1u) ? 0 : sw - 1), xr = sx + 1 < sw ? sx + 1 : ((flags & 1u) ? sw - 1 : 0);
            uint32_t yu = sy ? sy - 1 : ((flags & 2u) ? 0 : sh - 1), yd = sy + 1 < sh ? sy + 1 : ((flags & 2u) ? sh - 1 : 0);
            float nx = sign * (height[(size_t)sy * sw + xl] - height[(size_t)sy * sw + xr]) * amplitude;
            float ny = sign * (height[(size_t)yu * sw + sx] - height[(size_t)yd * sw + sx]) * amplitude;
            float inv = 1.0f / sqrtf(nx * nx + ny * ny + 1.0f);
            float *o = out + ((size_t)y * dw + x) * 4;
            o[0] = nx * inv * 0.5f + 0.5f; o[1] = ny * inv * 0.5f + 0.5f; o[2] = inv * 0.5f + 0.5f; o[3] = 1.0f;
        }
    }
    free(height);
    uint32_t drect[4] = { 0, 0, dw, dh };   /* a NULL rect only queries the size, it never writes */
    int ok = h5r_d3dx_load_surface(dsg, drect, out, &dw, &dh, &df) == 1;
    free(out);
    if (!ok) { X27_LOG("D3DXComputeNormalMap: destination format %u unsupported", df); return D3DERR_INVALIDCALL; }
    if (dt->levels > 1) h5r_texture_generate_mips(dt);
    return D3D_OK;
}
