/* DirectInput 8: the system keyboard and mouse, plus an Xbox 360 pad in
 * Onimusha 3, fed by input.c. */
#include "com.h"
#include "input.h"

static const uint8_t IID_IDirectInput8A[16] = {0x30,0x80,0x79,0xBF,0x3A,0x48,0xA2,0x4D,0xAA,0x99,0x5D,0x64,0xED,0x36,0x97,0x00};
static const uint8_t IID_IDirectInput8W[16] = {0x31,0x80,0x79,0xBF,0x3A,0x48,0xA2,0x4D,0xAA,0x99,0x5D,0x64,0xED,0x36,0x97,0x00};
static const uint8_t IID_IDirectInputDevice8A[16] = {0x80,0x10,0xD4,0x54,0x15,0xDC,0x33,0x48,0xA4,0x1B,0x74,0x8F,0x73,0xA3,0x81,0x79};
static const uint8_t IID_IDirectInputDevice8W[16] = {0x81,0x10,0xD4,0x54,0x15,0xDC,0x33,0x48,0xA4,0x1B,0x74,0x8F,0x73,0xA3,0x81,0x79};
static const uint8_t IID_IUnknown[16] = {0,0,0,0,0,0,0,0,0xC0,0,0,0,0,0,0,0x46};
static const uint8_t GUID_SysMouse[16] = {0x60,0x2B,0x1D,0x6F,0xA0,0xD5,0xCF,0x11,0xBF,0xC7,0x44,0x45,0x53,0x54,0x00,0x00};
static const uint8_t GUID_SysKeyboard[16] = {0x61,0x2B,0x1D,0x6F,0xA0,0xD5,0xCF,0x11,0xBF,0xC7,0x44,0x45,0x53,0x54,0x00,0x00};

/* Product GUID of VID 045E / PID 028E (Xbox 360 controller). */
static const uint8_t GUID_Pad[16] = {0x5E,0x04,0x8E,0x02,0,0,0,0,0,0,'P','I','D','V','I','D'};
#define PAD_TYPE 0x00010215u   /* HID | standard gamepad */
#define PAD_AXES 5             /* X Y Z Rx Ry; both triggers share Z, as on Windows */
#define PAD_BUTTONS 10
#define HAS_PAD (HOMM5_EDITION[0] == 'o')

#define MAX_ACTIONS 96
#define DI_OK 0u
#define DI_NOEFFECT 1u
#define DIERR_NOTACQUIRED 0x8007000Cu
#define DIERR_DEVICENOTREG 0x80040154u
#define DIERR_INVALIDPARAM 0x80070057u
#define DIERR_UNSUPPORTED 0x80004001u

enum { DEV_KEYBOARD, DEV_MOUSE, DEV_PAD };
static const char *const kind_names[] = { "Keyboard", "Mouse", "Controller (XBOX 360 For Windows)" };
static const uint32_t kind_types[] = { 0x0413u, 0x0212u, PAD_TYPE };

typedef struct {
    void_com_object com;
    int kind;
    int wide;
    int acquired;
    uint32_t data_size;      /* from SetDataFormat */
    uint32_t buffer_size;    /* DIPROP_BUFFERSIZE */
    uint32_t event;          /* SetEventNotification */
    int32_t lo[PAD_AXES], hi[PAD_AXES];   /* DIPROP_RANGE */
    uint32_t deadzone[PAD_AXES];          /* DIPROP_DEADZONE, 0..10000 */
    /* Action mapping (SetActionMap): Onimusha 3 reads every device this way. */
    int actions;
    int32_t axis_lo, axis_hi;
    uint32_t sequence;
    struct { uint32_t app, semantic, last; } action[MAX_ACTIONS];
} device_t;

typedef struct { void_com_object com; int wide; } dinput_t;

/* ------------------------------------------------------------ device */
static void_com_class device_class;

COM_METHOD(dev, QueryInterface, 3)
{
    device_t *d = (device_t *)void_com_host(THIS_);
    if (void_guid_equal(ARG(1), IID_IDirectInputDevice8A) || void_guid_equal(ARG(1), IID_IDirectInputDevice8W) ||
        void_guid_equal(ARG(1), IID_IUnknown)) {
        void_com_addref(&d->com);
        MEM32(ARG(2)) = THIS_;
        return 0;
    }
    char g[40];
    void_guid_format(ARG(1), g);
    void_log("[dinput] device QueryInterface(%s): unsupported", g);
    MEM32(ARG(2)) = 0;
    return E_NOINTERFACE_;
}
COM_METHOD(dev, AddRef, 1) { return void_com_addref(&((device_t *)void_com_host(THIS_))->com); }
COM_METHOD(dev, Release, 1) { return void_com_release(&((device_t *)void_com_host(THIS_))->com); }

COM_METHOD(dev, GetCapabilities, 2)
{
    device_t *d = (device_t *)void_com_host(THIS_);
    uint32_t caps = ARG(1);
    uint32_t size = MEM32(caps);
    memset(GPTR(caps + 4), 0, size > 4 ? size - 4 : 0);
    MEM32(caps + 4) = 1;                                   /* DIDC_ATTACHED */
    if (d->kind == DEV_KEYBOARD) { MEM32(caps + 8) = 0x0413u; MEM32(caps + 16) = 128; }
    else if (d->kind == DEV_PAD) {
        MEM32(caps + 8) = PAD_TYPE; MEM32(caps + 12) = PAD_AXES;
        MEM32(caps + 16) = PAD_BUTTONS; if (size >= 24) MEM32(caps + 20) = 1;
    }
    else { MEM32(caps + 8) = 0x0212u; MEM32(caps + 12) = 3; MEM32(caps + 16) = 3; }
    return DI_OK;
}

/* DIJOYSTATE offsets: axes from 0, POV at 32, buttons from 48. */
static int pad_axis_of(uint32_t obj, uint32_t how)
{
    if (how == 1) return obj % 4 == 0 && obj / 4 < PAD_AXES ? (int)(obj / 4) : -1;      /* DIPH_BYOFFSET */
    if (how == 2) return (obj & 3u) && ((obj >> 8) & 0xFFFFu) < PAD_AXES ? (int)((obj >> 8) & 0xFFFFu) : -1; /* DIPH_BYID */
    return -1;
}

COM_METHOD(dev, EnumObjects, 4)
{
    device_t *d = (device_t *)void_com_host(THIS_);
    uint32_t callback = ARG(1), ref = ARG(2), flags = ARG(3);
    if (d->kind != DEV_PAD) return DI_OK;
    static const char *const axis_names[PAD_AXES] = { "X Axis", "Y Axis", "Z Axis", "X Rotation", "Y Rotation" };
    uint32_t size = d->wide ? 576u : 316u;
    uint32_t info = void_galloc(size);
    for (int i = 0; i < PAD_AXES + 1 + PAD_BUTTONS; ++i) {
        uint32_t ofs, type;
        char name[32];
        if (i < PAD_AXES) { ofs = (uint32_t)i * 4; type = 0x02u | (uint32_t)i << 8; snprintf(name, sizeof name, "%s", axis_names[i]); }
        else if (i == PAD_AXES) { ofs = 32; type = 0x10u; snprintf(name, sizeof name, "Hat Switch"); }
        else {
            int b = i - PAD_AXES - 1;
            ofs = 48u + (uint32_t)b; type = 0x04u | (uint32_t)b << 8; snprintf(name, sizeof name, "Button %d", b);
        }
        if ((flags & 0x1Fu) && !(flags & type & 0x1Fu)) continue;
        memset(GPTR(info), 0, size);
        MEM32(info) = size; MEM32(info + 20) = ofs; MEM32(info + 24) = type;
        if (d->wide) void_utf8_to_gw(name, info + 32, 260); else void_utf8_to_ga(name, info + 32, 260);
        uint32_t args[2] = { info, ref };
        if (!void_call_guest(callback, 2, args, 1)) break;
    }
    void_gfree(info);
    return DI_OK;
}

COM_METHOD(dev, GetProperty, 3)
{
    device_t *d = (device_t *)void_com_host(THIS_);
    uint32_t guid = ARG(1), header = ARG(2);
    if (guid == 1) { MEM32(header + 16) = d->buffer_size; return DI_OK; }   /* DIPROP_BUFFERSIZE */
    if (d->kind == DEV_PAD) {
        int a = pad_axis_of(MEM32(header + 8), MEM32(header + 12));
        if (guid == 4 && a >= 0) { MEM32(header + 16) = (uint32_t)d->lo[a]; MEM32(header + 20) = (uint32_t)d->hi[a]; return DI_OK; }
        if (guid == 5 && a >= 0) { MEM32(header + 16) = d->deadzone[a]; return DI_OK; }
        if (guid != 2) return DIERR_UNSUPPORTED;
        MEM32(header + 16) = 0; return DI_OK;                              /* absolute */
    }
    if (guid == 2) { MEM32(header + 16) = 0; return DI_OK; }                /* DIPROP_AXISMODE: relative */
    return DIERR_UNSUPPORTED;
}

COM_METHOD(dev, SetProperty, 3)
{
    device_t *d = (device_t *)void_com_host(THIS_);
    uint32_t guid = ARG(1), header = ARG(2);
    if (guid == 1) d->buffer_size = MEM32(header + 16);
    if (d->kind == DEV_PAD && (guid == 4 || guid == 5)) {                   /* RANGE, DEADZONE */
        uint32_t how = MEM32(header + 12);
        int one = pad_axis_of(MEM32(header + 8), how);
        for (int a = 0; a < PAD_AXES; ++a) {
            if (how != 0 && a != one) continue;                            /* 0: DIPH_DEVICE */
            if (guid == 4) { d->lo[a] = (int32_t)MEM32(header + 16); d->hi[a] = (int32_t)MEM32(header + 20); }
            else d->deadzone[a] = MEM32(header + 16);
        }
    }
    VLOG("[dinput] SetProperty(%u) = %u", guid, guid < 0x10000u ? MEM32(header + 16) : 0);
    return DI_OK;
}

COM_METHOD(dev, Acquire, 1)
{
    device_t *d = (device_t *)void_com_host(THIS_);
    if (d->acquired) return DI_NOEFFECT;
    d->acquired = 1;
    return DI_OK;
}

COM_METHOD(dev, Unacquire, 1)
{
    device_t *d = (device_t *)void_com_host(THIS_);
    if (!d->acquired) return DI_NOEFFECT;
    d->acquired = 0;
    return DI_OK;
}

COM_METHOD(dev, GetDeviceState, 3)
{
    device_t *d = (device_t *)void_com_host(THIS_);
    uint32_t size = ARG(1), out = ARG(2);
    if (!d->acquired) return DIERR_NOTACQUIRED;
    if (d->kind == DEV_KEYBOARD) {
        uint8_t keys[256];
        void_input_keyboard_snapshot(keys);
        memcpy(GPTR(out), keys, size < 256 ? size : 256);
        return DI_OK;
    }
    if (d->kind == DEV_PAD) {
        void_pad_state p;
        void_input_pad_snapshot(&p);
        float axes[PAD_AXES] = { p.lx, p.ly, p.lt - p.rt, p.rx, p.ry };
        memset(GPTR(out), 0, size);
        for (int a = 0; a < PAD_AXES && (uint32_t)a * 4 + 4 <= size; ++a) {
            float v = axes[a] < -1 ? -1 : axes[a] > 1 ? 1 : axes[a];
            float dead = (float)d->deadzone[a] / 10000.0f;
            if (v < dead && v > -dead) v = 0;
            double mid = ((double)d->lo[a] + d->hi[a]) / 2.0, half = ((double)d->hi[a] - d->lo[a]) / 2.0;
            MEM32(out + (uint32_t)a * 4) = (uint32_t)(int32_t)(mid + v * half);
        }
        static const uint32_t pov[3][3] = {          /* [y+1][x+1], hundredths of a degree */
            { 31500, 0, 4500 }, { 27000, 0xFFFFFFFFu, 9000 }, { 22500, 18000, 13500 } };
        if (size >= 48) {
            MEM32(out + 32) = pov[p.hat_y + 1][p.hat_x + 1];
            for (int i = 1; i < 4; ++i) MEM32(out + 32 + (uint32_t)i * 4) = 0xFFFFFFFFu;
        }
        for (uint32_t i = 0; i < PAD_BUTTONS && 48 + i < size; ++i)
            MEM8(out + 48 + i) = (p.buttons >> i) & 1u ? 0x80 : 0;
        return DI_OK;
    }
    int32_t dx, dy, dz;
    uint8_t buttons[8];
    void_input_mouse_snapshot(&dx, &dy, &dz, buttons);
    memset(GPTR(out), 0, size);
    if (size >= 12) { MEM32(out) = (uint32_t)dx; MEM32(out + 4) = (uint32_t)dy; MEM32(out + 8) = (uint32_t)dz; }
    for (uint32_t i = 0; i < 8 && 12 + i < size; ++i) MEM8(out + 12 + i) = buttons[i];
    return DI_OK;
}

/* ------------------------------------------------------ action mapping */
/* DIBUTTON_ANY(n) of Onimusha 3 -> Xbox 360 pad. 0..9 are pad buttons
 * (A B X Y LB RB Back Start LS RS), 10 is LT, 11 is RT, -1 is unbound.
 * n: 0 examine/accept, 1 absorb (swapped by the game for Korean and Chinese), 2 attack, 3 magic, 4 guard, 5 stance,
 * 6 map, 7 turn 180, 8 pause, 9 menu, 10 run, 11 step back, 12 transform,
 * 13/14 rotate. */
static const int8_t pad_for_action[15] = { 0, 1, 2, 3, 4, 5, 10, 9, 7, 6, -1, 11, 8, -1, -1 };

static uint32_t pov_of(int x, int y)
{
    static const uint32_t pov[3][3] = {          /* [y+1][x+1], hundredths of a degree */
        { 31500, 0, 4500 }, { 27000, 0xFFFFFFFFu, 9000 }, { 22500, 18000, 13500 } };
    return pov[y + 1][x + 1];
}

static uint32_t pad_action_value(const device_t *d, uint32_t semantic, const void_pad_state *p)
{
    float v;
    int axis;
    switch (semantic) {
    case 0xFF00C201u: v = p->lx; axis = 0; break;      /* DIAXIS_ANY_X_1 */
    case 0xFF014201u: v = p->ly; axis = 1; break;      /* DIAXIS_ANY_Y_1 */
    case 0xFF004203u: v = p->rx; axis = 3; break;      /* DIAXIS_ANY_3 */
    case 0xFF004204u: v = p->ry; axis = 4; break;      /* DIAXIS_ANY_4 */
    case 0xFF004601u: return pov_of(p->hat_x, p->hat_y);
    default: {
        if ((semantic & 0xFFFFFF00u) != 0xFF004400u || (semantic & 0xFFu) >= 15) return 0;
        int b = pad_for_action[semantic & 0xFFu];
        if (b < 0) return 0;
        int down = b == 10 ? p->lt > .5f : b == 11 ? p->rt > .5f : (int)((p->buttons >> b) & 1u);
        /* The title screen starts with "menu" (Back), not "pause": there, Start counts as both. */
        if ((semantic & 0xFFu) == 9 && void_input_on_title()) down |= (int)((p->buttons >> 7) & 1u);
        return down ? 0x80u : 0u;
    }
    }
    float dead = (float)d->deadzone[axis] / 10000.0f;
    v = v < -1 ? -1 : v > 1 ? 1 : v;
    if (v < dead && v > -dead) v = 0;
    float mid = ((float)d->axis_lo + (float)d->axis_hi) / 2, half = ((float)d->axis_hi - (float)d->axis_lo) / 2;
    return (uint32_t)(int32_t)(mid + v * half);
}

/* Buffered data: one DIDEVICEOBJECTDATA per action whose value changed. */
static int action_events(device_t *d, uint32_t object_size, uint32_t out, int max, int peek)
{
    uint8_t keys[256], buttons[8] = {0};
    void_pad_state p;
    int32_t dx, dy, dz;
    if (d->kind == DEV_KEYBOARD) void_input_keyboard_snapshot(keys);
    else if (d->kind == DEV_MOUSE) void_input_mouse_snapshot(&dx, &dy, &dz, buttons);
    else void_input_pad_snapshot(&p);

    int n = 0;
    for (int i = 0; i < d->actions && n < max; ++i) {
        uint32_t s = d->action[i].semantic, value = 0;
        if (d->kind == DEV_PAD) value = pad_action_value(d, s, &p);
        else if (d->kind == DEV_KEYBOARD) value = keys[s & 0xFFu] ? 0x80u : 0u;       /* 0x81....DIK */
        else if ((s & 0xFFu) >= 12 && (s & 0xFFu) < 20) value = buttons[(s & 0xFFu) - 12] ? 0x80u : 0u;
        if (value == d->action[i].last) continue;
        if (out) {
            uint32_t e = out + (uint32_t)n * object_size;
            memset(GPTR(e), 0, object_size);
            MEM32(e) = s & 0xFFu;
            MEM32(e + 4) = value;
            MEM32(e + 8) = void_tick_ms();
            MEM32(e + 12) = ++d->sequence;
            if (object_size >= 20) MEM32(e + 16) = d->action[i].app;
        }
        if (!peek) d->action[i].last = value;
        ++n;
    }
    return n;
}

/* Which semantics belong to a device: 0x81 keyboard, 0x82 mouse, else pad. */
static int semantic_kind(uint32_t semantic)
{
    uint32_t genre = semantic >> 24;
    return genre == 0x81 ? DEV_KEYBOARD : genre == 0x82 ? DEV_MOUSE : DEV_PAD;
}

COM_METHOD(dev, GetDeviceData, 5)
{
    device_t *d = (device_t *)void_com_host(THIS_);
    uint32_t object_size = ARG(1), out = ARG(2), inout = ARG(3), flags = ARG(4);
    if (!d->acquired) return DIERR_NOTACQUIRED;
    if (d->actions) {
        int limit = MEM32(inout) > 256 ? 256 : (int)MEM32(inout);
        MEM32(inout) = (uint32_t)action_events(d, object_size, out, limit, (flags & 1u) != 0);
        return DI_OK;
    }
    if (d->kind == DEV_PAD) { MEM32(inout) = 0; return DI_OK; }   /* polled with GetDeviceState */
    uint32_t want = MEM32(inout);
    void_input_event events[256];
    int max = want > 256 ? 256 : (int)want;
    int peek = (flags & 1u) != 0;
    int n = out ? (d->kind == DEV_KEYBOARD ? void_input_keyboard_events(events, max, peek)
                                           : void_input_mouse_events(events, max, peek))
                : (d->kind == DEV_KEYBOARD ? void_input_keyboard_events(events, max, 0)
                                           : void_input_mouse_events(events, max, 0));
    if (out) {
        for (int i = 0; i < n; ++i) {
            uint32_t e = out + (uint32_t)i * object_size;
            MEM32(e) = events[i].ofs; MEM32(e + 4) = events[i].data;
            MEM32(e + 8) = events[i].time; MEM32(e + 12) = events[i].seq;
            if (object_size >= 20) MEM32(e + 16) = 0;
        }
    }
    MEM32(inout) = (uint32_t)n;
    return DI_OK;
}

COM_METHOD(dev, SetDataFormat, 2)
{
    device_t *d = (device_t *)void_com_host(THIS_);
    d->data_size = MEM32(ARG(1) + 12);
    VLOG("[dinput] SetDataFormat(%s): %u bytes, %u objects", kind_names[d->kind],
        d->data_size, MEM32(ARG(1) + 16));
    return DI_OK;
}

COM_METHOD(dev, SetEventNotification, 2) { ((device_t *)void_com_host(THIS_))->event = ARG(1); return DI_OK; }
COM_METHOD(dev, SetCooperativeLevel, 3) { return DI_OK; }
COM_METHOD(dev, GetObjectInfo, 4) { return DIERR_UNSUPPORTED; }

static void fill_instance(uint32_t out, int kind, int wide)
{
    uint32_t size = MEM32(out);
    memset(GPTR(out + 4), 0, size > 4 ? size - 4 : 0);
    const uint8_t *guid = kind == DEV_KEYBOARD ? GUID_SysKeyboard : kind == DEV_MOUSE ? GUID_SysMouse : GUID_Pad;
    memcpy(GPTR(out + 4), guid, 16);
    memcpy(GPTR(out + 20), guid, 16);
    MEM32(out + 36) = kind_types[kind];
    const char *name = kind_names[kind];
    if (wide) { void_utf8_to_gw(name, out + 40, 260); void_utf8_to_gw(name, out + 560, 260); }
    else { void_utf8_to_ga(name, out + 40, 260); void_utf8_to_ga(name, out + 300, 260); }
}

COM_METHOD(dev, GetDeviceInfo, 2)
{
    device_t *d = (device_t *)void_com_host(THIS_);
    /* Onimusha 3 calls this every frame with a stack buffer whose dwSize it
     * never sets. DirectInput rejects a wrong size without writing; trusting
     * it cleared the guest stack up to the next protected page (SIGSEGV). */
    uint32_t out = ARG(1), size = out ? MEM32(out) : 0;
    uint32_t full = d->wide ? 1100u : 580u;
    if (size != full && size != full - 20u) return DIERR_INVALIDPARAM;   /* or the DX3 size */
    fill_instance(out, d->kind, d->wide);
    return DI_OK;
}

COM_METHOD(dev, RunControlPanel, 3) { return DI_OK; }
COM_METHOD(dev, Initialize, 4) { return DI_OK; }
COM_METHOD(dev, CreateEffect, 5) { return DIERR_UNSUPPORTED; }
COM_METHOD(dev, EnumEffects, 4) { return DI_OK; }
COM_METHOD(dev, GetEffectInfo, 3) { return DIERR_UNSUPPORTED; }
COM_METHOD(dev, GetForceFeedbackState, 2) { return DIERR_UNSUPPORTED; }
COM_METHOD(dev, SendForceFeedbackCommand, 2) { return DIERR_UNSUPPORTED; }
COM_METHOD(dev, EnumCreatedEffectObjects, 4) { return DI_OK; }
COM_METHOD(dev, Escape, 2) { return DIERR_UNSUPPORTED; }
COM_METHOD(dev, Poll, 1) { return ((device_t *)void_com_host(THIS_))->kind == DEV_PAD ? DI_OK : DI_NOEFFECT; }
COM_METHOD(dev, SendDeviceData, 5) { return DIERR_UNSUPPORTED; }
COM_METHOD(dev, EnumEffectsInFile, 5) { return DIERR_UNSUPPORTED; }
COM_METHOD(dev, WriteEffectToFile, 5) { return DIERR_UNSUPPORTED; }
/* The defaults come from the game's own table, so there is nothing to build. */
COM_METHOD(dev, BuildActionMap, 4) { return DI_OK; }

/* DIACTIONFORMAT: action size +4, count +12, array +16, buffer +40, axis range +44.
 * DIACTION: uAppData +0, dwSemantic +4. */
COM_METHOD(dev, SetActionMap, 4)
{
    device_t *d = (device_t *)void_com_host(THIS_);
    uint32_t f = ARG(1);
    if (!f) return DIERR_INVALIDPARAM;
    uint32_t stride = MEM32(f + 4), count = MEM32(f + 12), list = MEM32(f + 16);
    d->actions = 0;
    d->buffer_size = MEM32(f + 40);
    d->axis_lo = (int32_t)MEM32(f + 44);
    d->axis_hi = (int32_t)MEM32(f + 48);
    for (uint32_t i = 0; i < count && d->actions < MAX_ACTIONS; ++i) {
        uint32_t a = list + i * stride, semantic = MEM32(a + 4);
        if (semantic_kind(semantic) != d->kind) continue;
        d->action[d->actions].app = MEM32(a);
        d->action[d->actions].semantic = semantic;
        d->action[d->actions].last = semantic == 0xFF004601u ? 0xFFFFFFFFu : 0u;
        ++d->actions;
    }
    void_log("[dinput] SetActionMap(%s): %d actions", kind_names[d->kind], d->actions);
    return DI_OK;
}
COM_METHOD(dev, GetImageInfo, 2) { return DIERR_UNSUPPORTED; }

static const void_fn device_methods[] = {
    dev_QueryInterface, dev_AddRef, dev_Release, dev_GetCapabilities, dev_EnumObjects, dev_GetProperty,
    dev_SetProperty, dev_Acquire, dev_Unacquire, dev_GetDeviceState, dev_GetDeviceData, dev_SetDataFormat,
    dev_SetEventNotification, dev_SetCooperativeLevel, dev_GetObjectInfo, dev_GetDeviceInfo, dev_RunControlPanel,
    dev_Initialize, dev_CreateEffect, dev_EnumEffects, dev_GetEffectInfo, dev_GetForceFeedbackState,
    dev_SendForceFeedbackCommand, dev_EnumCreatedEffectObjects, dev_Escape, dev_Poll, dev_SendDeviceData,
    dev_EnumEffectsInFile, dev_WriteEffectToFile, dev_BuildActionMap, dev_SetActionMap, dev_GetImageInfo,
};
static void_com_class device_class = { "IDirectInputDevice8", 32, device_methods, 0 };

/* ------------------------------------------------------------ IDirectInput8 */
COM_METHOD(di, QueryInterface, 3)
{
    dinput_t *d = (dinput_t *)void_com_host(THIS_);
    if (void_guid_equal(ARG(1), IID_IDirectInput8A) || void_guid_equal(ARG(1), IID_IDirectInput8W) ||
        void_guid_equal(ARG(1), IID_IUnknown)) {
        void_com_addref(&d->com);
        MEM32(ARG(2)) = THIS_;
        return 0;
    }
    MEM32(ARG(2)) = 0;
    return E_NOINTERFACE_;
}
COM_METHOD(di, AddRef, 1) { return void_com_addref(&((dinput_t *)void_com_host(THIS_))->com); }
COM_METHOD(di, Release, 1) { return void_com_release(&((dinput_t *)void_com_host(THIS_))->com); }

static device_t *new_device(int kind, int wide)
{
    device_t *d = (device_t *)calloc(1, sizeof *d);
    d->kind = kind;
    d->wide = wide;
    for (int a = 0; a < PAD_AXES; ++a) d->hi[a] = 65535;
    return d;
}

COM_METHOD(di, CreateDevice, 4)
{
    dinput_t *di = (dinput_t *)void_com_host(THIS_);
    int kind;
    if (void_guid_equal(ARG(1), GUID_SysKeyboard)) kind = DEV_KEYBOARD;
    else if (void_guid_equal(ARG(1), GUID_SysMouse)) kind = DEV_MOUSE;
    else if (HAS_PAD && void_guid_equal(ARG(1), GUID_Pad)) kind = DEV_PAD;
    else {
        char g[40];
        void_guid_format(ARG(1), g);
        void_log("[dinput] CreateDevice(%s): no such device", g);
        MEM32(ARG(2)) = 0;
        return DIERR_DEVICENOTREG;
    }
    device_t *d = new_device(kind, di->wide);
    MEM32(ARG(2)) = void_com_wrap(&d->com, &device_class, 0);
    void_log("[dinput] created %s device %08X", kind_names[kind], MEM32(ARG(2)));
    return DI_OK;
}

COM_METHOD(di, EnumDevices, 5)
{
    dinput_t *di = (dinput_t *)void_com_host(THIS_);
    uint32_t type = ARG(1), callback = ARG(2), ref = ARG(3);
    uint32_t inst = void_galloc(1100);
    int kinds[3] = { DEV_KEYBOARD, DEV_MOUSE, DEV_PAD };
    uint32_t flags = ARG(4);
    void_log("[dinput] EnumDevices(type %X, flags %X)", type, flags);
    for (int i = 0; i < (HAS_PAD ? 3 : 2); ++i) {
        int k = kinds[i];
        if (k == DEV_PAD && (flags & 0x100u)) continue;                  /* no force feedback */
        int match = k == DEV_PAD ? type == 0 || type == 4 || type == 0x14 || type == 0x15 : type == 0 || type == 1 || (type == 2 && k == DEV_MOUSE) || (type == 3 && k == DEV_KEYBOARD) ||
            (type == 0x13 && k == DEV_KEYBOARD) || (type == 0x12 && k == DEV_MOUSE);
        if (!match) continue;
        MEM32(inst) = di->wide ? 1100u : 580u;
        fill_instance(inst, k, di->wide);
        uint32_t args[2] = { inst, ref };
        if (!void_call_guest(callback, 2, args, 1)) break;
    }
    void_gfree(inst);
    return DI_OK;
}

COM_METHOD(di, GetDeviceStatus, 2)
{
    return (void_guid_equal(ARG(1), GUID_SysKeyboard) || void_guid_equal(ARG(1), GUID_SysMouse) ||
            (HAS_PAD && void_guid_equal(ARG(1), GUID_Pad))) ? DI_OK : DIERR_DEVICENOTREG;
}
COM_METHOD(di, RunControlPanel, 3) { return DI_OK; }
COM_METHOD(di, Initialize, 3) { return DI_OK; }
COM_METHOD(di, FindDevice, 4) { return DIERR_DEVICENOTREG; }
/* callback(instance, device, flags, remaining, ref) */
COM_METHOD(di, EnumDevicesBySemantics, 6)
{
    dinput_t *di = (dinput_t *)void_com_host(THIS_);
    uint32_t callback = ARG(3), ref = ARG(4);
    int count = HAS_PAD ? 3 : 2;
    uint32_t inst = void_galloc(1100);
    void_log("[dinput] EnumDevicesBySemantics: %d devices", count);
    for (int k = 0; k < count; ++k) {              /* keyboard, mouse, pad */
        device_t *d = new_device(k, di->wide);
        uint32_t device = void_com_wrap(&d->com, &device_class, 0);
        MEM32(inst) = di->wide ? 1100u : 580u;
        fill_instance(inst, k, di->wide);
        uint32_t args[5] = { inst, device, 1u /* DIEDBS_MAPPEDPRI1 */, (uint32_t)(count - 1 - k), ref };
        uint32_t more = void_call_guest(callback, 5, args, 1);
        void_com_release(&d->com);                 /* the game keeps its own AddRef */
        if (!more) break;
    }
    void_gfree(inst);
    return DI_OK;
}
COM_METHOD(di, ConfigureDevices, 5) { return DIERR_UNSUPPORTED; }

static const void_fn dinput_methods[] = {
    di_QueryInterface, di_AddRef, di_Release, di_CreateDevice, di_EnumDevices, di_GetDeviceStatus,
    di_RunControlPanel, di_Initialize, di_FindDevice, di_EnumDevicesBySemantics, di_ConfigureDevices,
};
static void_com_class dinput_class = { "IDirectInput8", 11, dinput_methods, 0 };

WINAPI_EXPORT("dinput8.dll", DirectInput8Create, 5)
{
    uint32_t riid = ARG(2), out = ARG(3);
    int wide = void_guid_equal(riid, IID_IDirectInput8W);
    if (!wide && !void_guid_equal(riid, IID_IDirectInput8A)) {
        char g[40];
        void_guid_format(riid, g);
        void_log("[dinput] DirectInput8Create(%s): unsupported interface", g);
        return E_NOINTERFACE_;
    }
    dinput_t *d = (dinput_t *)calloc(1, sizeof *d);
    d->wide = wide;
    MEM32(out) = void_com_wrap(&d->com, &dinput_class, 0);
    void_log("[dinput] DirectInput8Create(version %08X, %s) = %08X", ARG(1), wide ? "W" : "A", MEM32(out));
    return DI_OK;
}
