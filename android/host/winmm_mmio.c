/* winmm mmio*: RIFF chunk I/O over host files or a guest memory block (FOURCC_MEM), as the
 * DirectSound sample wave reader uses it: Open/Descend/Read/Ascend/Seek/Close, plus
 * GetInfo/Advance/SetInfo for direct buffer access and CreateChunk/Write for output.
 * Positions are kept here; the host file is only touched with pread/pwrite. */
#include "host.h"
#include <string.h>
#include <errno.h>
#include <unistd.h>

#define WM "winmm.dll"

#define MMIO_WRITE_   0x00000001u
#define MMIO_RDWR_    0x00000002u
#define MMIO_CREATE_  0x00001000u
#define MMIO_EXIST_   0x00004000u
#define MMIO_FINDCHUNK_ 0x0010u
#define MMIO_FINDRIFF_  0x0020u
#define MMIO_FINDLIST_  0x0040u
#define MMIO_CREATERIFF_ 0x0020u
#define MMIO_CREATELIST_ 0x0040u
#define MMIO_DIRTY_   0x00000001u

#define MMIOERR_CANNOTOPEN_     259u
#define MMIOERR_CANNOTREAD_     261u
#define MMIOERR_CANNOTWRITE_    262u
#define MMIOERR_CHUNKNOTFOUND_  265u
#define MMSYSERR_INVALHANDLE_   5u
#define MMSYSERR_INVALPARAM_    11u

#define FOURCC_(a, b, c, d) ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))
#define FCC_RIFF FOURCC_('R', 'I', 'F', 'F')
#define FCC_LIST FOURCC_('L', 'I', 'S', 'T')
#define FCC_MEM  FOURCC_('M', 'E', 'M', ' ')

#define MMIO_TAG 0x4D494F00u
#define MMIO_MAX 32
#define MMIO_BUFFER 8192u

typedef struct {
    int used, writable, fd, is_mem;
    uint32_t file;                 /* host file handle (not for memory files) */
    uint32_t mem_base, mem_size;   /* the guest block of a memory file */
    int64_t pos;                   /* the logical file position */
    uint32_t buf, buf_size;        /* guest buffer shown through mmioGetInfo */
    int64_t buf_off;               /* file offset of buf[0] */
    uint32_t buf_len;              /* bytes of buf holding file data (read mode) */
} mmio_t;

static mmio_t mmio_table[MMIO_MAX];

static mmio_t *mmio_get(uint32_t h)
{
    if ((h & 0xFFFFFF00u) != MMIO_TAG) return NULL;
    uint32_t i = (h & 0xFFu) - 1u;
    return i < MMIO_MAX && mmio_table[i].used ? &mmio_table[i] : NULL;
}

static int64_t src_read(mmio_t *m, int64_t pos, void *dst, uint32_t n)
{
    if (pos < 0) return -1;
    if (m->is_mem) {
        if (pos >= (int64_t)m->mem_size) return 0;
        if (pos + n > m->mem_size) n = (uint32_t)(m->mem_size - pos);
        memcpy(dst, GPTR(m->mem_base + (uint32_t)pos), n);
        return n;
    }
    ssize_t r;
    do { r = pread(m->fd, dst, n, (off_t)pos); } while (r < 0 && errno == EINTR);
    return r;
}

static int64_t src_write(mmio_t *m, int64_t pos, const void *src, uint32_t n)
{
    if (pos < 0 || !m->writable) return -1;
    if (m->is_mem) {
        if (pos >= (int64_t)m->mem_size) return 0;
        if (pos + n > m->mem_size) n = (uint32_t)(m->mem_size - pos);
        memcpy(GPTR(m->mem_base + (uint32_t)pos), src, n);
        return n;
    }
    ssize_t r;
    do { r = pwrite(m->fd, src, n, (off_t)pos); } while (r < 0 && errno == EINTR);
    return r;
}

static int64_t src_size(mmio_t *m)
{
    if (m->is_mem) return m->mem_size;
    off_t end = lseek(m->fd, 0, SEEK_END);
    return end < 0 ? -1 : (int64_t)end;
}

/* ---------------------------------------------------------------- open/close */
WINAPI_EXPORT(WM, mmioOpenW, 3)
{
    uint32_t name = ARG(0), info = ARG(1), flags = ARG(2);
    int mode = (int)(flags & 3u);
    if (flags & MMIO_EXIST_) {
        char *path = name ? void_wstr_utf8(name) : NULL;
        uint32_t error = 0, h = path ? void_file_open(path, 0x80000000u, 3u, &error) : WIN_INVALID_HANDLE;
        free(path);
        if (h == WIN_INVALID_HANDLE) return 0;
        void_handle_close(h);
        return 1;
    }
    int slot = -1;
    for (int i = 0; i < MMIO_MAX; ++i) if (!mmio_table[i].used) { slot = i; break; }
    if (slot < 0) { if (info) MEM32(info + 12) = MMIOERR_CANNOTOPEN_; return 0; }
    mmio_t m;
    memset(&m, 0, sizeof m);
    m.fd = -1;
    m.writable = mode != 0;
    if (!name && info && MEM32(info + 4) == FCC_MEM) {
        m.is_mem = 1;
        m.mem_base = MEM32(info + 24);
        m.mem_size = MEM32(info + 20);
        if (!m.mem_base || !void_vm_readable(m.mem_base, m.mem_size ? m.mem_size : 1)) {
            MEM32(info + 12) = MMIOERR_CANNOTOPEN_;
            return 0;
        }
    } else {
        char *path = name ? void_wstr_utf8(name) : NULL;
        uint32_t access = mode == 0 ? 0x80000000u : mode == 1 ? 0x40000000u : 0xC0000000u;
        uint32_t error = 0, h = path ? void_file_open(path, access, (flags & MMIO_CREATE_) ? 2u : 3u, &error)
                                      : WIN_INVALID_HANDLE;
        free(path);
        int fd = h == WIN_INVALID_HANDLE ? -1 : void_file_host_fd(h);
        if (fd < 0) {
            if (h != WIN_INVALID_HANDLE) void_handle_close(h);
            if (info) MEM32(info + 12) = MMIOERR_CANNOTOPEN_;
            return 0;
        }
        m.file = h;
        m.fd = fd;
    }
    m.used = 1;
    mmio_table[slot] = m;
    if (info) MEM32(info + 12) = 0;
    return MMIO_TAG | (uint32_t)(slot + 1);
}

WINAPI_EXPORT(WM, mmioClose, 2)
{
    mmio_t *m = mmio_get(ARG(0));
    if (!m) return MMSYSERR_INVALHANDLE_;
    if (m->buf && !m->is_mem) void_vm_free(m->buf, 0, 0x8000u);
    if (!m->is_mem) void_handle_close(m->file);
    memset(m, 0, sizeof *m);
    return 0;
}

/* ----------------------------------------------------------------- plain I/O */
WINAPI_EXPORT(WM, mmioRead, 3)
{
    mmio_t *m = mmio_get(ARG(0));
    uint32_t dst = ARG(1), n = ARG(2);
    if (!m || (n && !void_vm_writable(dst, n))) return (uint32_t)-1;
    int64_t got = n ? src_read(m, m->pos, GPTR(dst), n) : 0;
    if (got < 0) return (uint32_t)-1;
    m->pos += got;
    return (uint32_t)got;
}

WINAPI_EXPORT(WM, mmioWrite, 3)
{
    mmio_t *m = mmio_get(ARG(0));
    uint32_t src = ARG(1), n = ARG(2);
    if (!m || !m->writable || (n && !void_vm_readable(src, n))) return (uint32_t)-1;
    int64_t put = n ? src_write(m, m->pos, GPTR(src), n) : 0;
    if (put < 0) return (uint32_t)-1;
    m->pos += put;
    return (uint32_t)put;
}

WINAPI_EXPORT(WM, mmioSeek, 3)
{
    mmio_t *m = mmio_get(ARG(0));
    int64_t offset = (int32_t)ARG(1), base;
    uint32_t origin = ARG(2);
    if (!m) return (uint32_t)-1;
    if (origin == 0) base = 0;
    else if (origin == 1) base = m->pos;
    else if (origin == 2) { base = src_size(m); if (base < 0) return (uint32_t)-1; }
    else return (uint32_t)-1;
    if (base + offset < 0) return (uint32_t)-1;
    m->pos = base + offset;
    return (uint32_t)m->pos;
}

/* -------------------------------------------------------------- chunk I/O */
WINAPI_EXPORT(WM, mmioDescend, 4)
{
    mmio_t *m = mmio_get(ARG(0));
    uint32_t ck = ARG(1), parent = ARG(2), flags = ARG(3);
    if (!m) return MMSYSERR_INVALHANDLE_;
    if (!ck || !void_vm_writable(ck, 20) || (parent && !void_vm_readable(parent, 20))) return MMSYSERR_INVALPARAM_;
    int64_t end = parent ? (int64_t)MEM32(parent + 12) + MEM32(parent + 4) : -1;
    uint32_t find = flags & (MMIO_FINDCHUNK_ | MMIO_FINDRIFF_ | MMIO_FINDLIST_);
    for (;;) {
        int64_t start = m->pos;
        uint32_t header[2], type = 0;
        if (end >= 0 && start + 8 > end) return MMIOERR_CHUNKNOTFOUND_;
        if (src_read(m, start, header, 8) != 8) return MMIOERR_CHUNKNOTFOUND_;
        int list = header[0] == FCC_RIFF || header[0] == FCC_LIST;
        if (list && src_read(m, start + 8, &type, 4) != 4) return MMIOERR_CHUNKNOTFOUND_;
        int match = !find
            || ((find & MMIO_FINDCHUNK_) && header[0] == MEM32(ck))
            || ((find & MMIO_FINDRIFF_) && header[0] == FCC_RIFF && type == MEM32(ck + 8))
            || ((find & MMIO_FINDLIST_) && header[0] == FCC_LIST && type == MEM32(ck + 8));
        if (match) {
            MEM32(ck) = header[0];
            MEM32(ck + 4) = header[1];
            MEM32(ck + 8) = list ? type : 0;
            MEM32(ck + 12) = (uint32_t)(start + 8);
            MEM32(ck + 16) = 0;
            m->pos = start + 8 + (list ? 4 : 0);
            return 0;
        }
        m->pos = start + 8 + (int64_t)header[1] + (header[1] & 1u);
    }
}

WINAPI_EXPORT(WM, mmioAscend, 3)
{
    mmio_t *m = mmio_get(ARG(0));
    uint32_t ck = ARG(1);
    if (!m) return MMSYSERR_INVALHANDLE_;
    if (!ck || !void_vm_writable(ck, 20)) return MMSYSERR_INVALPARAM_;
    int64_t data = MEM32(ck + 12);
    if ((MEM32(ck + 16) & MMIO_DIRTY_) && m->writable) {
        int64_t size = m->pos - data;
        if (size < 0) size = 0;
        uint32_t field = (uint32_t)size;
        if (src_write(m, data - 4, &field, 4) != 4) return MMIOERR_CANNOTWRITE_;
        if (size & 1) {
            uint8_t zero = 0;
            if (src_write(m, data + size, &zero, 1) != 1) return MMIOERR_CANNOTWRITE_;
        }
        MEM32(ck + 4) = field;
        MEM32(ck + 16) &= ~MMIO_DIRTY_;
        m->pos = data + size + (size & 1);
    } else {
        uint32_t size = MEM32(ck + 4);
        m->pos = data + size + (size & 1u);
    }
    return 0;
}

WINAPI_EXPORT(WM, mmioCreateChunk, 3)
{
    mmio_t *m = mmio_get(ARG(0));
    uint32_t ck = ARG(1), flags = ARG(2);
    if (!m) return MMSYSERR_INVALHANDLE_;
    if (!ck || !void_vm_writable(ck, 20)) return MMSYSERR_INVALPARAM_;
    if (!m->writable) return MMIOERR_CANNOTWRITE_;
    if (flags & MMIO_CREATERIFF_) MEM32(ck) = FCC_RIFF;
    else if (flags & MMIO_CREATELIST_) MEM32(ck) = FCC_LIST;
    int list = MEM32(ck) == FCC_RIFF || MEM32(ck) == FCC_LIST;
    int64_t start = m->pos;
    uint32_t header[3] = { MEM32(ck), MEM32(ck + 4), MEM32(ck + 8) };
    uint32_t bytes = list ? 12u : 8u;
    if (src_write(m, start, header, bytes) != (int64_t)bytes) return MMIOERR_CANNOTWRITE_;
    MEM32(ck + 12) = (uint32_t)(start + 8);
    MEM32(ck + 16) = MMIO_DIRTY_;
    m->pos = start + bytes;
    return 0;
}

/* ------------------------------------------------- direct buffer access */
static int buffer_ready(mmio_t *m)
{
    if (m->buf) return 1;
    if (m->is_mem) {
        m->buf = m->mem_base;
        m->buf_size = m->mem_size;
        m->buf_off = 0;
        m->buf_len = m->mem_size;
        return 1;
    }
    m->buf_size = MMIO_BUFFER;
    m->buf = void_vm_alloc(0, m->buf_size, 0x3000u, 4u);
    m->buf_off = m->pos;
    m->buf_len = 0;
    return m->buf != 0;
}

static void buffer_fill(mmio_t *m)
{
    if (m->is_mem) return;
    int64_t got = src_read(m, m->pos, GPTR(m->buf), m->buf_size);
    m->buf_off = m->pos;
    m->buf_len = got > 0 ? (uint32_t)got : 0;
}

/* pchNext == pchEndRead means the buffer is used up. */
static void info_store(mmio_t *m, uint32_t h, uint32_t info)
{
    int64_t next = m->pos - m->buf_off;
    if (next < 0) next = 0;
    if (next > (int64_t)m->buf_size) next = m->buf_size;
    memset(GPTR(info), 0, 72);
    MEM32(info) = m->writable ? MMIO_WRITE_ : 0;
    MEM32(info + 20) = m->buf_size;
    MEM32(info + 24) = m->buf;
    MEM32(info + 28) = m->buf + (uint32_t)next;
    MEM32(info + 32) = m->buf + m->buf_len;
    MEM32(info + 36) = m->buf + m->buf_size;
    MEM32(info + 40) = (uint32_t)m->buf_off;
    MEM32(info + 44) = (uint32_t)(m->buf_off + m->buf_len);
    MEM32(info + 68) = h;
}

/* The caller advanced pchNext inside the buffer: take that as the new position. */
static void info_load(mmio_t *m, uint32_t info)
{
    uint32_t next = MEM32(info + 28);
    if (next < m->buf || next > m->buf + m->buf_size) return;
    m->pos = m->buf_off + (next - m->buf);
}

WINAPI_EXPORT(WM, mmioGetInfo, 3)
{
    uint32_t h = ARG(0), info = ARG(1);
    mmio_t *m = mmio_get(h);
    if (!m) return MMSYSERR_INVALHANDLE_;
    if (!info || !void_vm_writable(info, 72)) return MMSYSERR_INVALPARAM_;
    if (!buffer_ready(m)) return MMIOERR_CANNOTREAD_;
    if (!m->writable && !m->is_mem &&
        (m->buf_len == 0 || m->pos < m->buf_off || m->pos >= m->buf_off + m->buf_len)) buffer_fill(m);
    if (m->writable && !m->is_mem) { m->buf_off = m->pos; m->buf_len = 0; }
    info_store(m, h, info);
    return 0;
}

static uint32_t flush_write(mmio_t *m, uint32_t info)
{
    uint32_t next = MEM32(info + 28);
    if (!m->buf || next < m->buf || next > m->buf + m->buf_size) return MMSYSERR_INVALPARAM_;
    uint32_t pending = next - m->buf;
    if (pending && src_write(m, m->buf_off, GPTR(m->buf), pending) != (int64_t)pending) return MMIOERR_CANNOTWRITE_;
    m->pos = m->buf_off + pending;
    m->buf_off = m->pos;
    m->buf_len = 0;
    return 0;
}

WINAPI_EXPORT(WM, mmioSetInfo, 3)
{
    mmio_t *m = mmio_get(ARG(0));
    uint32_t info = ARG(1);
    if (!m) return MMSYSERR_INVALHANDLE_;
    if (!info || !void_vm_readable(info, 72)) return MMSYSERR_INVALPARAM_;
    if (!buffer_ready(m)) return MMIOERR_CANNOTREAD_;
    if (m->writable && !m->is_mem) return flush_write(m, info);
    info_load(m, info);
    return 0;
}

WINAPI_EXPORT(WM, mmioAdvance, 3)
{
    uint32_t h = ARG(0), info = ARG(1), flags = ARG(2);
    mmio_t *m = mmio_get(h);
    if (!m) return MMSYSERR_INVALHANDLE_;
    if (!info || !void_vm_writable(info, 72)) return MMSYSERR_INVALPARAM_;
    if (!buffer_ready(m)) return MMIOERR_CANNOTREAD_;
    if ((flags & MMIO_WRITE_) && m->writable && !m->is_mem) {
        uint32_t error = flush_write(m, info);
        if (error) return error;
    } else {
        info_load(m, info);
        buffer_fill(m);
    }
    info_store(m, h, info);
    return 0;
}
