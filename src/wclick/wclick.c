/* wclick <x> <y>: a left click at virtual screen coordinates, injected with SendInput the way a
 * Remote Play host injects a client's tap. Prints the window under the point and the foreground
 * window before and after.
 * wclick watch <seconds>: prints the cursor position, the left button and the foreground window
 * whenever one of them changes (what a client's input turns into). */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void describe(const char *what, HWND hwnd)
{
    char title[80] = "", cls[80] = "";
    DWORD pid = 0;
    GetWindowTextA(hwnd, title, sizeof(title));
    GetClassNameA(hwnd, cls, sizeof(cls));
    GetWindowThreadProcessId(hwnd, &pid);
    printf("%s %p \"%s\" class %s pid %lu\n", what, hwnd, title, cls, pid);
}

int main(int argc, char **argv)
{
    INPUT in[3] = {{0}};
    POINT pt;
    int w = GetSystemMetrics(SM_CXVIRTUALSCREEN), h = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    int x0 = GetSystemMetrics(SM_XVIRTUALSCREEN), y0 = GetSystemMetrics(SM_YVIRTUALSCREEN);

    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc >= 3 && !strcmp(argv[1], "watch"))
    {
        /* what input arrives: cursor position, left button and foreground window, on every change */
        DWORD end = GetTickCount() + atoi(argv[2]) * 1000, start = GetTickCount();
        POINT last = {-1, -1};
        SHORT last_down = 0;
        HWND last_fg = NULL;
        while (GetTickCount() < end)
        {
            POINT cur;
            SHORT down = GetAsyncKeyState(VK_LBUTTON) & 0x8000;
            HWND fg = GetForegroundWindow();
            GetCursorPos(&cur);
            if (cur.x != last.x || cur.y != last.y || down != last_down || fg != last_fg)
            {
                printf("%6lu ms: cursor %ld,%ld button %s foreground %p under %p\n", GetTickCount() - start,
                       cur.x, cur.y, down ? "DOWN" : "up", fg, WindowFromPoint(cur));
                last = cur; last_down = down; last_fg = fg;
            }
            Sleep(5);
        }
        return 0;
    }
    if (argc < 3) { printf("usage: wclick <x> <y> | wclick watch <seconds>\n"); return 1; }
    pt.x = atoi(argv[1]); pt.y = atoi(argv[2]);
    describe("under the point:", WindowFromPoint(pt));
    describe("foreground before:", GetForegroundWindow());

    in[0].type = in[1].type = in[2].type = INPUT_MOUSE;
    in[0].mi.dx = (pt.x - x0) * 65535 / (w - 1); in[0].mi.dy = (pt.y - y0) * 65535 / (h - 1);
    in[0].mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    in[1].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
    in[2].mi.dwFlags = MOUSEEVENTF_LEFTUP;
    SendInput(1, in, sizeof(INPUT)); Sleep(150);
    SendInput(1, in + 1, sizeof(INPUT)); Sleep(60);
    SendInput(1, in + 2, sizeof(INPUT)); Sleep(700);
    describe("foreground after:", GetForegroundWindow());
    return 0;
}
