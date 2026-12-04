/* dispmodes: what display the bottle sees: monitors, the current mode and the modes a game can pick.
 *   dispmodes windows    the display, then the visible top-level windows with their rectangles.
 *   dispmodes fit        resizes windows that are larger than the screen to the work area.
 *   dispmodes refresh    first makes Wine enumerate the Mac's displays again.
 *   dispmodes repair     deletes the per-index display source links first, then refresh (see below).
 *   dispmodes set WxH [keep|hold]  asks for a display mode (keep: also as the registry default;
 *                        hold: stay 20 s, a temporary mode ends with the process that set it).
 *   dispmodes break      makes the stale state on purpose, for testing win32u-display-source-link.patch. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

typedef struct { USHORT Length, MaximumLength; WCHAR *Buffer; } USTR;
typedef struct { ULONG Length; HANDLE RootDirectory; USTR *ObjectName; ULONG Attributes; void *SecurityDescriptor, *SecurityQualityOfService; } OATTR;
LONG WINAPI NtOpenKey(HANDLE *, ACCESS_MASK, OATTR *);
LONG WINAPI NtDeleteKey(HANDLE);
LONG WINAPI NtClose(HANDLE);
#define ATTR_OPENLINK 0x100          /* OBJ_OPENLINK: the link itself, not what it points to */
#define ATTR_CASE_INSENSITIVE 0x40
#define VIDEO_KEY L"System\\CurrentControlSet\\Hardware Profiles\\Current\\System\\CurrentControlSet\\Control\\Video"

/* Wine keeps one symbolic link per display source index, {gpu guid}\0000, 0001, ..., pointing at
 * Sources\<driver's name for the display>. Before win32u-display-source-link.patch an existing link
 * was never pointed anywhere else, so after the Mac's display IDs changed (a Screen Sharing session's
 * virtual display coming and going) index 0 stayed on a display that is gone and every program saw
 * the fallback 1024x768 monitor with no modes. This deletes the links; the next enumeration makes
 * them again. */
static int delete_source_links(void)
{
    HKEY video;
    WCHAR guid[64], path[512];
    DWORD i, n, len;
    int deleted = 0;

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VIDEO_KEY, 0, KEY_READ, &video)) return 0;
    for (i = 0; len = 64, !RegEnumKeyExW(video, i, guid, &len, NULL, NULL, NULL, NULL); i++)
    {
        for (n = 0; n < 16; n++)
        {
            USTR name;
            OATTR attr = {sizeof(attr), NULL, &name, ATTR_OPENLINK | ATTR_CASE_INSENSITIVE, NULL, NULL};
            HANDLE key;

            wsprintfW(path, L"\\Registry\\Machine\\" VIDEO_KEY L"\\%s\\%04x", guid, n);
            name.Buffer = path; name.Length = lstrlenW(path) * sizeof(WCHAR); name.MaximumLength = name.Length + sizeof(WCHAR);
            if (NtOpenKey(&key, DELETE, &attr)) continue;
            if (!NtDeleteKey(key)) deleted++;
            NtClose(key);
        }
    }
    RegCloseKey(video);
    return deleted;
}

LONG WINAPI NtSetValueKey(HANDLE, USTR *, ULONG, ULONG, const void *, ULONG);

/* the state a changed display ID left behind: every source index link pointing at a display that
 * is gone. Reproduces the bug for a test; "refresh" on a fixed win32u must recover from it. */
static int break_source_links(void)
{
    static WCHAR value_name[] = L"SymbolicLinkValue";
    HKEY video, dead;
    WCHAR guid[64], path[512], target[512];
    DWORD i, n, len, flags = 1;
    int broken = 0;

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, VIDEO_KEY, 0, KEY_READ, &video)) return 0;
    for (i = 0; len = 64, !RegEnumKeyExW(video, i, guid, &len, NULL, NULL, NULL, NULL); i++)
    {
        wsprintfW(path, VIDEO_KEY L"\\%s\\Sources\\dead", guid);
        if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, path, 0, NULL, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, NULL, &dead, NULL)) continue;
        RegSetValueExW(dead, L"StateFlags", 0, REG_DWORD, (BYTE *)&flags, sizeof(flags));
        RegSetValueExW(dead, L"MonitorID0", 0, REG_SZ, (BYTE *)L"DISPLAY\\Default_Monitor\\0001&0000", 70);
        RegCloseKey(dead);
        wsprintfW(target, L"\\Registry\\Machine\\" VIDEO_KEY L"\\%s\\Sources\\dead", guid);
        for (n = 0; n < 16; n++)
        {
            USTR name, value = {sizeof(value_name) - sizeof(WCHAR), sizeof(value_name), value_name};
            OATTR attr = {sizeof(attr), NULL, &name, ATTR_OPENLINK | ATTR_CASE_INSENSITIVE, NULL, NULL};
            HANDLE key;

            wsprintfW(path, L"\\Registry\\Machine\\" VIDEO_KEY L"\\%s\\%04x", guid, n);
            name.Buffer = path; name.Length = lstrlenW(path) * sizeof(WCHAR); name.MaximumLength = name.Length + sizeof(WCHAR);
            if (NtOpenKey(&key, KEY_ALL_ACCESS, &attr)) continue;
            if (!NtSetValueKey(key, &value, 0, REG_LINK, target, lstrlenW(target) * sizeof(WCHAR))) broken++;
            NtClose(key);
        }
    }
    RegCloseKey(video);
    return broken;
}

static BOOL CALLBACK window_cb(HWND hwnd, LPARAM lp)
{
    char title[64] = "", cls[48] = "";
    RECT rc;
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;
    GetWindowRect(hwnd, &rc);
    if (rc.right - rc.left < 200 || rc.bottom - rc.top < 150) return TRUE;
    GetWindowTextA(hwnd, title, sizeof(title));
    GetClassNameA(hwnd, cls, sizeof(cls));
    printf("window %p %ld,%ld %ldx%ld \"%s\" (%s)%s\n", hwnd, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
           title, cls, hwnd == GetForegroundWindow() ? " foreground" : "");
    return TRUE;
}

/* a window left larger than the screen (Steam remembers its size from a wider display): make it
 * fill the work area instead */
static BOOL CALLBACK fit_cb(HWND hwnd, LPARAM lp)
{
    RECT rc, work;
    char title[64] = "";
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;
    GetWindowRect(hwnd, &rc);
    SystemParametersInfoA(SPI_GETWORKAREA, 0, &work, 0);
    if (rc.right <= work.right && rc.bottom <= work.bottom && rc.left >= work.left) return TRUE;
    if (rc.right - rc.left < 400) return TRUE;
    GetWindowTextA(hwnd, title, sizeof(title));
    if (IsZoomed(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    SetWindowPos(hwnd, NULL, work.left, work.top, work.right - work.left, work.bottom - work.top, SWP_NOZORDER | SWP_NOACTIVATE);
    printf("fit: \"%s\" %ldx%ld -> %ldx%ld\n", title, rc.right - rc.left, rc.bottom - rc.top, work.right - work.left, work.bottom - work.top);
    return TRUE;
}

static BOOL CALLBACK monitor_cb(HMONITOR mon, HDC dc, RECT *rc, LPARAM lp)
{
    MONITORINFOEXA info = {{sizeof(info)}};
    GetMonitorInfoA(mon, (MONITORINFO *)&info);
    printf("monitor %s: %ld,%ld %ldx%ld%s\n", info.szDevice, info.rcMonitor.left, info.rcMonitor.top,
           info.rcMonitor.right - info.rcMonitor.left, info.rcMonitor.bottom - info.rcMonitor.top,
           (info.dwFlags & MONITORINFOF_PRIMARY) ? " primary" : "");
    return TRUE;
}

int main(int argc, char **argv)
{
    DEVMODEA mode = {{0}};
    DISPLAY_DEVICEA dev = {sizeof(dev)};
    int i, last_w = 0, last_h = 0, count = 0;

    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc > 2 && !strcmp(argv[1], "set"))
    {
        /* ask for a display mode the way a game does; with Wine's EmulateModeset the Mac's display
         * stays as it is and only the bottle sees the new size */
        DEVMODEA want = {{0}};
        LONG ret;
        want.dmSize = sizeof(want);
        want.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
        sscanf(argv[2], "%lux%lu", &want.dmPelsWidth, &want.dmPelsHeight);
        ret = ChangeDisplaySettingsExA(NULL, &want, NULL, argc > 3 && !strcmp(argv[3], "keep") ? CDS_UPDATEREGISTRY : 0, NULL);
        printf("set %lux%lu: ChangeDisplaySettings returned %ld%s\n", want.dmPelsWidth, want.dmPelsHeight, ret, ret ? " (failed)" : "");
        if (argc > 3 && !strcmp(argv[3], "hold")) { printf("holding the mode for 20 s\n"); Sleep(20000); }
    }
    if (argc > 1 && !strcmp(argv[1], "break"))
    {
        printf("break: pointed %d source link(s) at a display that does not exist\n", break_source_links());
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "repair"))
        printf("repair: deleted %d stale source link(s)\n", delete_source_links());
    if (argc > 1 && (!strcmp(argv[1], "refresh") || !strcmp(argv[1], "repair")))
    {
        /* have the display driver enumerate again in this process: win32u's NtUserCallNoParam with
         * Wine's own code NtUserCallNoParam_DisplayModeChanged (10 in Wine 10.0, include/ntuser.h) */
        ULONG_PTR (WINAPI *call)(ULONG) = (void *)GetProcAddress(LoadLibraryA("win32u.dll"), "NtUserCallNoParam");
        printf("refresh: %s\n", call ? (call(10) ? "asked the driver to enumerate the displays again" : "the call failed") : "no NtUserCallNoParam");
        Sleep(500);
    }
    {
        /* 0x80000000 = Wine's DF_WINE_VIRTUAL_DESKTOP, 0x40000000 = DF_WINE_ROOT_DESKTOP */
        HDESK desk = GetThreadDesktop(GetCurrentThreadId());
        USEROBJECTFLAGS flags = {0};
        char name[128] = "";
        DWORD len;
        GetUserObjectInformationA(desk, UOI_NAME, name, sizeof(name), &len);
        GetUserObjectInformationA(desk, UOI_FLAGS, &flags, sizeof(flags), &len);
        printf("desktop \"%s\" flags %#lx%s\n", name, flags.dwFlags, (flags.dwFlags & 0x80000000) ? " (Wine virtual desktop)" : "");
    }
    printf("virtual screen %dx%d, primary %dx%d\n", GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN),
           GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    EnumDisplayMonitors(NULL, NULL, monitor_cb, 0);
    {
        RECT work;
        SystemParametersInfoA(SPI_GETWORKAREA, 0, &work, 0);
        printf("work area %ld,%ld %ldx%ld\n", work.left, work.top, work.right - work.left, work.bottom - work.top);
    }
    for (i = 0; EnumDisplayDevicesA(NULL, i, &dev, 0); i++)
        printf("device %s \"%s\" flags %#lx\n", dev.DeviceName, dev.DeviceString, dev.StateFlags);
    mode.dmSize = sizeof(mode);
    if (EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &mode))
        printf("current mode %lux%lu %lu Hz %lu bpp\n", mode.dmPelsWidth, mode.dmPelsHeight, mode.dmDisplayFrequency, mode.dmBitsPerPel);
    if (argc > 1 && !strcmp(argv[1], "fit")) { EnumWindows(fit_cb, 0); EnumWindows(window_cb, 0); return 0; }
    if (argc > 1 && !strcmp(argv[1], "windows")) { EnumWindows(window_cb, 0); return 0; }
    printf("modes:");
    for (i = 0; EnumDisplaySettingsA(NULL, i, &mode); i++)
    {
        count++;
        if (mode.dmPelsWidth == last_w && mode.dmPelsHeight == last_h) continue;
        last_w = mode.dmPelsWidth; last_h = mode.dmPelsHeight;
        printf(" %lux%lu", mode.dmPelsWidth, mode.dmPelsHeight);
    }
    printf("\n(%d entries)\n", count);
    return 0;
}
