package com.arctic.windows;

import android.view.KeyEvent;

/** Linux key codes for Android key codes: for injected keys, which carry no scan code. */
final class Keys {
    private static final int[] CODES = new int[320];

    private static void map(int android, int linux) { CODES[android] = linux; }

    static {
        String letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
        int[] linux = {30, 48, 46, 32, 18, 33, 34, 35, 23, 36, 37, 38, 50, 49, 24, 25, 16, 19, 31, 20, 22, 47, 17, 45, 21, 44};
        for (int i = 0; i < letters.length(); i++) map(KeyEvent.KEYCODE_A + i, linux[i]);
        map(KeyEvent.KEYCODE_0, 11);
        for (int i = 1; i <= 9; i++) map(KeyEvent.KEYCODE_0 + i, 1 + i);
        for (int i = 0; i < 10; i++) map(KeyEvent.KEYCODE_F1 + i, 59 + i);
        map(KeyEvent.KEYCODE_F11, 87); map(KeyEvent.KEYCODE_F12, 88);
        map(KeyEvent.KEYCODE_ESCAPE, 1); map(KeyEvent.KEYCODE_MINUS, 12); map(KeyEvent.KEYCODE_EQUALS, 13);
        map(KeyEvent.KEYCODE_DEL, 14); map(KeyEvent.KEYCODE_TAB, 15); map(KeyEvent.KEYCODE_LEFT_BRACKET, 26);
        map(KeyEvent.KEYCODE_RIGHT_BRACKET, 27); map(KeyEvent.KEYCODE_ENTER, 28); map(KeyEvent.KEYCODE_CTRL_LEFT, 29);
        map(KeyEvent.KEYCODE_SEMICOLON, 39); map(KeyEvent.KEYCODE_APOSTROPHE, 40); map(KeyEvent.KEYCODE_GRAVE, 41);
        map(KeyEvent.KEYCODE_SHIFT_LEFT, 42); map(KeyEvent.KEYCODE_BACKSLASH, 43); map(KeyEvent.KEYCODE_COMMA, 51);
        map(KeyEvent.KEYCODE_PERIOD, 52); map(KeyEvent.KEYCODE_SLASH, 53); map(KeyEvent.KEYCODE_SHIFT_RIGHT, 54);
        map(KeyEvent.KEYCODE_ALT_LEFT, 56); map(KeyEvent.KEYCODE_SPACE, 57); map(KeyEvent.KEYCODE_CAPS_LOCK, 58);
        map(KeyEvent.KEYCODE_NUM_LOCK, 69); map(KeyEvent.KEYCODE_SCROLL_LOCK, 70); map(KeyEvent.KEYCODE_CTRL_RIGHT, 97);
        map(KeyEvent.KEYCODE_SYSRQ, 99); map(KeyEvent.KEYCODE_ALT_RIGHT, 100); map(KeyEvent.KEYCODE_MOVE_HOME, 102);
        map(KeyEvent.KEYCODE_DPAD_UP, 103); map(KeyEvent.KEYCODE_PAGE_UP, 104); map(KeyEvent.KEYCODE_DPAD_LEFT, 105);
        map(KeyEvent.KEYCODE_DPAD_RIGHT, 106); map(KeyEvent.KEYCODE_MOVE_END, 107); map(KeyEvent.KEYCODE_DPAD_DOWN, 108);
        map(KeyEvent.KEYCODE_PAGE_DOWN, 109); map(KeyEvent.KEYCODE_INSERT, 110); map(KeyEvent.KEYCODE_FORWARD_DEL, 111);
        map(KeyEvent.KEYCODE_META_LEFT, 125); map(KeyEvent.KEYCODE_META_RIGHT, 126); map(KeyEvent.KEYCODE_MENU, 127);
        int[] pad = {82, 79, 80, 81, 75, 76, 77, 71, 72, 73};
        for (int i = 0; i < 10; i++) map(KeyEvent.KEYCODE_NUMPAD_0 + i, pad[i]);
        map(KeyEvent.KEYCODE_NUMPAD_DIVIDE, 98); map(KeyEvent.KEYCODE_NUMPAD_MULTIPLY, 55); map(KeyEvent.KEYCODE_NUMPAD_SUBTRACT, 74);
        map(KeyEvent.KEYCODE_NUMPAD_ADD, 78); map(KeyEvent.KEYCODE_NUMPAD_DOT, 83); map(KeyEvent.KEYCODE_NUMPAD_ENTER, 96);
    }

    static int evdev(int keyCode) { return keyCode >= 0 && keyCode < CODES.length ? CODES[keyCode] : 0; }

    private Keys() {}
}
