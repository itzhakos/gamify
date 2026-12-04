/* wkey: press keys in the bottle's foreground window with SendInput (scan codes, so DirectInput
 * and raw input see them).  wkey <key> [hold ms]  where key is enter, esc, space, up, down, left,
 * right, tab, or a hex virtual-key code. For tests that must drive a game without a person. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    static const struct { const char *name; WORD vk; } keys[] = {
        { "enter", VK_RETURN }, { "esc", VK_ESCAPE }, { "space", VK_SPACE }, { "up", VK_UP }, { "down", VK_DOWN },
        { "left", VK_LEFT }, { "right", VK_RIGHT }, { "tab", VK_TAB },
    };
    INPUT in[1];
    WORD vk = 0;
    DWORD hold = argc > 2 ? atoi(argv[2]) : 80, flags = KEYEVENTF_SCANCODE;
    char title[128] = "";
    unsigned i;

    if (argc < 2) { printf("usage: wkey <key> [hold ms]\n"); return 2; }
    for (i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) if (!_stricmp(argv[1], keys[i].name)) vk = keys[i].vk;
    if (!vk) vk = (WORD)strtoul(argv[1], NULL, 16);
    if (vk == VK_UP || vk == VK_DOWN || vk == VK_LEFT || vk == VK_RIGHT) flags |= KEYEVENTF_EXTENDEDKEY;
    GetWindowTextA(GetForegroundWindow(), title, sizeof(title));
    memset(in, 0, sizeof(in));
    in[0].type = INPUT_KEYBOARD;
    in[0].ki.wVk = vk;
    in[0].ki.wScan = (WORD)MapVirtualKeyA(vk, MAPVK_VK_TO_VSC);
    in[0].ki.dwFlags = flags;
    SendInput(1, in, sizeof(INPUT));
    Sleep(hold);
    in[0].ki.dwFlags = flags | KEYEVENTF_KEYUP;
    SendInput(1, in, sizeof(INPUT));
    printf("key 0x%02x -> foreground %p \"%s\"\n", vk, (void *)GetForegroundWindow(), title);
    return 0;
}
