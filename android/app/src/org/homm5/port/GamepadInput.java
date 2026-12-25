package org.homm5.port;

import android.hardware.input.InputManager;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import java.util.HashMap;
import java.util.Map;

/** Physical pads as one Xbox 360 controller for the game's DirectInput. */
final class GamepadInput implements InputManager.InputDeviceListener {
    interface Sink {
        void send(int buttons, float lx, float ly, float rx, float ry, float lt, float rt, int hatX, int hatY);
    }

    private static final class Pad {
        int buttons, keys;          // keys: d-pad bits 1 left, 2 right, 4 up, 8 down
        float lx, ly, rx, ry, lt, rt;
        int hatX, hatY;
        boolean l2, r2;             // triggers reported as keys
    }

    private final Map<Integer, Pad> pads = new HashMap<>();
    private final Sink sink;

    GamepadInput(Sink sink) { this.sink = sink; }

    private Pad pad(int device) {
        Pad p = pads.get(device);
        if (p == null) { p = new Pad(); pads.put(device, p); }
        return p;
    }

    boolean key(KeyEvent event) {
        if (!event.isFromSource(InputDevice.SOURCE_GAMEPAD) && !event.isFromSource(InputDevice.SOURCE_JOYSTICK))
            return false;
        int action = event.getAction();
        if (action != KeyEvent.ACTION_DOWN && action != KeyEvent.ACTION_UP) return false;
        boolean down = action == KeyEvent.ACTION_DOWN;
        int button = -1, dpad = 0, code = event.getKeyCode();
        switch (code) {
        case KeyEvent.KEYCODE_BUTTON_A: button = 0; break;
        case KeyEvent.KEYCODE_BUTTON_B: button = 1; break;
        case KeyEvent.KEYCODE_BUTTON_X: button = 2; break;
        case KeyEvent.KEYCODE_BUTTON_Y: button = 3; break;
        case KeyEvent.KEYCODE_BUTTON_L1: button = 4; break;
        case KeyEvent.KEYCODE_BUTTON_R1: button = 5; break;
        case KeyEvent.KEYCODE_BUTTON_SELECT: case KeyEvent.KEYCODE_BACK: button = 6; break;
        case KeyEvent.KEYCODE_BUTTON_START: button = 7; break;
        case KeyEvent.KEYCODE_BUTTON_THUMBL: button = 8; break;
        case KeyEvent.KEYCODE_BUTTON_THUMBR: button = 9; break;
        case KeyEvent.KEYCODE_DPAD_LEFT: dpad = 1; break;
        case KeyEvent.KEYCODE_DPAD_RIGHT: dpad = 2; break;
        case KeyEvent.KEYCODE_DPAD_UP: dpad = 4; break;
        case KeyEvent.KEYCODE_DPAD_DOWN: dpad = 8; break;
        case KeyEvent.KEYCODE_BUTTON_L2: case KeyEvent.KEYCODE_BUTTON_R2: break;
        default: return false;
        }
        Pad p = pad(event.getDeviceId());
        if (button >= 0) p.buttons = down ? p.buttons | 1 << button : p.buttons & ~(1 << button);
        p.keys = down ? p.keys | dpad : p.keys & ~dpad;
        if (code == KeyEvent.KEYCODE_BUTTON_L2) p.l2 = down;
        if (code == KeyEvent.KEYCODE_BUTTON_R2) p.r2 = down;
        send();
        return true;
    }

    private static float axis(MotionEvent event, int axis) {
        float v = event.getAxisValue(axis);
        if (!Float.isFinite(v) || Math.abs(v) < .16f) return 0;
        return Math.copySign(Math.min(1, (Math.abs(v) - .16f) / .84f), v);
    }

    boolean motion(MotionEvent event) {
        if (!event.isFromSource(InputDevice.SOURCE_JOYSTICK) || event.getActionMasked() != MotionEvent.ACTION_MOVE)
            return false;
        Pad p = pad(event.getDeviceId());
        p.lx = axis(event, MotionEvent.AXIS_X); p.ly = axis(event, MotionEvent.AXIS_Y);
        InputDevice device = event.getDevice();
        boolean z = device == null || device.getMotionRange(MotionEvent.AXIS_Z, event.getSource()) != null;
        p.rx = axis(event, z ? MotionEvent.AXIS_Z : MotionEvent.AXIS_RX);
        p.ry = axis(event, z ? MotionEvent.AXIS_RZ : MotionEvent.AXIS_RY);
        p.lt = Math.max(axis(event, MotionEvent.AXIS_LTRIGGER), axis(event, MotionEvent.AXIS_BRAKE));
        p.rt = Math.max(axis(event, MotionEvent.AXIS_RTRIGGER), axis(event, MotionEvent.AXIS_GAS));
        p.hatX = Math.round(event.getAxisValue(MotionEvent.AXIS_HAT_X));
        p.hatY = Math.round(event.getAxisValue(MotionEvent.AXIS_HAT_Y));
        send();
        return true;
    }

    private static float larger(float a, float b) { return Math.abs(b) > Math.abs(a) ? b : a; }

    private void send() {
        int buttons = 0, keys = 0, hatX = 0, hatY = 0;
        float lx = 0, ly = 0, rx = 0, ry = 0, lt = 0, rt = 0;
        for (Pad p : pads.values()) {
            buttons |= p.buttons; keys |= p.keys;
            lx = larger(lx, p.lx); ly = larger(ly, p.ly); rx = larger(rx, p.rx); ry = larger(ry, p.ry);
            lt = Math.max(lt, p.l2 ? 1 : p.lt); rt = Math.max(rt, p.r2 ? 1 : p.rt);
            if (p.hatX != 0) hatX = p.hatX;
            if (p.hatY != 0) hatY = p.hatY;
        }
        if ((keys & 1) != 0) hatX = -1;
        if ((keys & 2) != 0) hatX = 1;
        if ((keys & 4) != 0) hatY = -1;
        if ((keys & 8) != 0) hatY = 1;
        sink.send(buttons, lx, ly, rx, ry, lt, rt, hatX, hatY);
    }

    /** The on-screen pad (TouchPad), merged with any physical one. No real device has this id. */
    void virtual(int buttons, float lx, float ly, float rx, float ry, float lt, float rt, int hatX, int hatY) {
        Pad p = pad(Integer.MIN_VALUE);
        p.buttons = buttons;
        p.lx = lx; p.ly = ly; p.rx = rx; p.ry = ry; p.lt = lt; p.rt = rt;
        p.hatX = hatX; p.hatY = hatY;
        send();
    }

    void release() { pads.clear(); send(); }

    @Override public void onInputDeviceAdded(int device) { }
    @Override public void onInputDeviceChanged(int device) { }
    @Override public void onInputDeviceRemoved(int device) { if (pads.remove(device) != null) send(); }
}
