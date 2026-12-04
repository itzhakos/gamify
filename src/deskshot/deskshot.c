/* deskshot: what a GDI screen capture sees in this bottle (Steam's "Desktop BitBlt" capture path).
 *   deskshot [out.bmp]    BitBlt of the screen DC; prints the size and how much of it is not black.
 *   deskshot bench        time of 60 full screen reads.
 *   deskshot selftest     puts up its own windows (plain, moved, resized, layered, destroyed) and
 *                         checks that a screen read finds each where it is. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int W, H, X0, Y0;
static unsigned char *bits;
static HDC mem;

static BOOL grab(void)
{
    HDC screen = GetDC(NULL);
    BOOL ok = BitBlt(mem, 0, 0, W, H, screen, X0, Y0, SRCCOPY | CAPTUREBLT);
    if (!ok) ok = BitBlt(mem, 0, 0, W, H, screen, X0, Y0, SRCCOPY);
    ReleaseDC(NULL, screen);
    GdiFlush();
    return ok;
}

static COLORREF pixel(int x, int y)
{
    unsigned char *p = bits + ((size_t)(y - Y0) * W + (x - X0)) * 4;
    return RGB(p[2], p[1], p[0]);
}

static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_PAINT)
    {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        HBRUSH brush = CreateSolidBrush((COLORREF)GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect(dc, &rc, brush);
        DeleteObject(brush);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_ERASEBKGND) return 1;
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void pump(int ms)
{
    DWORD end = GetTickCount() + ms;
    MSG msg;
    while (GetTickCount() < end)
    {
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        Sleep(10);
    }
}

static int failures;

static void expect(const char *what, int x, int y, COLORREF want, int tolerance)
{
    COLORREF got;
    int d;
    if (!grab()) { printf("FAIL %s: screen read failed\n", what); failures++; return; }
    got = pixel(x, y);
    d = abs(GetRValue(got) - GetRValue(want)) + abs(GetGValue(got) - GetGValue(want)) + abs(GetBValue(got) - GetBValue(want));
    printf("%s %s: (%d,%d) is %02x%02x%02x, expected %02x%02x%02x\n", d <= tolerance ? "ok  " : "FAIL", what, x, y,
           GetRValue(got), GetGValue(got), GetBValue(got), GetRValue(want), GetGValue(want), GetBValue(want));
    if (d > tolerance) failures++;
}

static HWND make(DWORD ex, int x, int y, int w, int h, COLORREF color)
{
    HWND hwnd = CreateWindowExW(ex | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"deskshot", L"deskshot", WS_POPUP, x, y, w, h, NULL, NULL, GetModuleHandleW(NULL), NULL);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, color);
    return hwnd;
}

static int selftest(void)
{
    WNDCLASSW wc = {0};
    HWND a, b;
    int x = X0 + 200, y = Y0 + 220;

    wc.lpfnWndProc = wndproc; wc.hInstance = GetModuleHandleW(NULL); wc.lpszClassName = L"deskshot";
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    RegisterClassW(&wc);

    a = make(0, x, y, 300, 200, RGB(255, 0, 255));
    ShowWindow(a, SW_SHOWNOACTIVATE); UpdateWindow(a); pump(400);
    expect("window shown", x + 150, y + 100, RGB(255, 0, 255), 6);

    SetWindowPos(a, NULL, x + 330, y + 120, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); pump(400);
    expect("window moved, new place", x + 480, y + 220, RGB(255, 0, 255), 6);
    if (grab() && pixel(x + 20, y + 20) == RGB(255, 0, 255)) { printf("FAIL window moved: still at the old place\n"); failures++; }
    else printf("ok   window moved: gone from the old place\n");

    SetWindowPos(a, NULL, 0, 0, 420, 310, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE); pump(400);
    expect("window resized, new corner", x + 330 + 400, y + 120 + 290, RGB(255, 0, 255), 6);

    b = make(WS_EX_LAYERED, x + 380, y + 170, 200, 120, RGB(0, 255, 0));
    SetLayeredWindowAttributes(b, 0, 128, LWA_ALPHA);
    ShowWindow(b, SW_SHOWNOACTIVATE); UpdateWindow(b); pump(400);
    expect("half transparent window over it", x + 480, y + 230, RGB(127, 128, 127), 12);

    DestroyWindow(b); pump(300);
    expect("layered window destroyed", x + 480, y + 230, RGB(255, 0, 255), 6);
    DestroyWindow(a); pump(300);
    if (grab() && pixel(x + 480, y + 230) == RGB(255, 0, 255)) { printf("FAIL window destroyed: still there\n"); failures++; }
    else printf("ok   window destroyed: gone\n");

    printf("selftest: %d failure(s)\n", failures);
    return failures != 0;
}

int main(int argc, char **argv)
{
    HDC screen;
    BITMAPINFO bi = {{sizeof(BITMAPINFOHEADER)}};
    HBITMAP bmp;
    unsigned long long nonblack = 0, sum = 0;
    int x, y;
    BOOL ok;

    setvbuf(stdout, NULL, _IONBF, 0);
    W = GetSystemMetrics(SM_CXVIRTUALSCREEN); H = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    X0 = GetSystemMetrics(SM_XVIRTUALSCREEN); Y0 = GetSystemMetrics(SM_YVIRTUALSCREEN);
    bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    screen = GetDC(NULL);
    mem = CreateCompatibleDC(screen);
    bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    ReleaseDC(NULL, screen);
    if (!bmp) { printf("CreateDIBSection failed\n"); return 1; }
    SelectObject(mem, bmp);

    if (argc > 1 && !strcmp(argv[1], "selftest")) return selftest();
    if (argc > 1 && !strcmp(argv[1], "bench"))
    {
        DWORD start = GetTickCount();
        for (x = 0; x < 60; x++) grab();
        printf("bench: %dx%d, %.1f ms per screen read\n", W, H, (GetTickCount() - start) / 60.0);
        return 0;
    }

    ok = grab();
    for (y = 0; y < H; y++) for (x = 0; x < W; x++)
    {
        unsigned char *p = bits + ((size_t)y * W + x) * 4;
        if (p[0] > 8 || p[1] > 8 || p[2] > 8) nonblack++;
        sum += p[0] + p[1] + p[2];
    }
    printf("screen %dx%d at %d,%d, BitBlt %s: %.1f%% not black, mean level %.1f\n", W, H, X0, Y0,
           ok ? "ok" : "failed", 100.0 * nonblack / ((double)W * H), sum / (3.0 * W * H));
    if (argc > 1)
    {
        BITMAPFILEHEADER fh = {0x4d42, sizeof(fh) + sizeof(BITMAPINFOHEADER) + (DWORD)W * H * 4, 0, 0, sizeof(fh) + sizeof(BITMAPINFOHEADER)};
        FILE *f = fopen(argv[1], "wb");
        if (f) { fwrite(&fh, sizeof(fh), 1, f); fwrite(&bi.bmiHeader, sizeof(BITMAPINFOHEADER), 1, f); fwrite(bits, 4, (size_t)W * H, f); fclose(f); }
    }
    return !ok;
}
