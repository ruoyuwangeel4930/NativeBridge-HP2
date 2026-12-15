package dev.nativebridge.racer;

import java.util.Arrays;

/** Each pointer owns one binding. Two fingers can hold the same control. */
final class Pad {
    // Touch actions are independent of the controller profile.
    static final int GAS = 0, BRAKE = 1, SHIFT_DOWN = 4, SHIFT_UP = 5, BACK = 6, START = 7;
    static final int LEFT = 8, RIGHT = 9, FPS = 10, TOGGLE = 11;
    static final int[] KEYS = {GAS,BRAKE,SHIFT_DOWN,SHIFT_UP,BACK,START,LEFT,RIGHT,FPS,TOGGLE};
    static final int NONE = -1, OUTSIDE = -2;
    private final int[] pointers = new int[32];
    int held;

    Pad() { clear(); }
    void clear() {
        Arrays.fill(pointers, NONE);
        held = 0;
    }
    void down(int pointer, int key) {
        if (pointer >= 0 && pointer < pointers.length) pointers[pointer] = key;
    }
    void move(int pointer, int key) {
        if (pointer >= 0 && pointer < pointers.length && pointers[pointer] != NONE)
            pointers[pointer] = key == NONE ? OUTSIDE : key;
    }
    void up(int pointer) { down(pointer, NONE); }

    boolean update() {
        int old = held;
        held = 0;
        for (int key : pointers) if (key >= GAS && key <= RIGHT) held |= 1 << key;
        return held != old;
    }
    int mask() { return held & 0xff; }
    int steer() { return ((held >>> RIGHT) & 1) - ((held >>> LEFT) & 1); }

    static final class Box {
        int x, y, w, h;
        boolean contains(float px, float py) {
            return x <= px && px < x + w && y <= py && py < y + h;
        }
    }
    final Box[] boxes = new Box[TOGGLE + 1];
    private void place(int key, float x, float y, float w, float h) {
        Box b = boxes[key];
        if (b == null) boxes[key] = b = new Box();
        b.x = Math.round(x - w / 2); b.y = Math.round(y - h / 2);
        b.w = Math.round(w); b.h = Math.round(h);
    }
    void layout(int x, int y, int width, int height, float density) {
        float u = Math.min(density, Math.min(width / 552f, height / 265f));
        float mid = x + width / 2f, right = x + width, bottom = y + height;
        float row = bottom - 64*u;
        place(LEFT,   x+58*u, row, 76*u, 74*u);
        place(RIGHT, x+142*u, row, 76*u, 74*u);
        place(BRAKE, right-150*u, row, 76*u, 76*u);
        place(GAS,  right-61*u, row, 84*u, 84*u);
        place(SHIFT_DOWN, x+71*u, row-92*u, 98*u, 50*u);
        place(SHIFT_UP, right-71*u, row-92*u, 98*u, 50*u);
        place(BACK, mid-37*u, bottom-42*u, 66*u, 46*u);
        place(START, mid+37*u, bottom-42*u, 66*u, 46*u);
        place(FPS, right-29*u, y+22*u, 56*u, 44*u);
        place(TOGGLE, x+27*u, y+22*u, 52*u, 44*u);
    }
    int bindingAt(float x, float y) {
        for (int key : KEYS)
            if (key <= RIGHT && boxes[key].contains(x,y)) return key;
        return NONE;
    }
}
