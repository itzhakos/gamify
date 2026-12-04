/* wclose: ask a program's windows to close (WM_CLOSE), the way a click on the close box does.
 *   wclose <exe name, e.g. GoWR.exe>
 * For tests that must end a game without killing it (Steam treats a killed game as a crash). */
#include <windows.h>
#include <stdio.h>
#include <string.h>

static const char *target;
static int posted;

static BOOL CALLBACK enum_proc(HWND hwnd, LPARAM lparam)
{
    char path[MAX_PATH] = "", title[128] = "";
    DWORD pid = 0, size = sizeof(path);
    const char *base;
    HANDLE proc;

    if (!IsWindowVisible(hwnd)) return TRUE;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!(proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid))) return TRUE;
    QueryFullProcessImageNameA(proc, 0, path, &size);
    CloseHandle(proc);
    base = strrchr(path, '\\') ? strrchr(path, '\\') + 1 : path;
    if (_stricmp(base, target)) return TRUE;
    GetWindowTextA(hwnd, title, sizeof(title));
    printf("WM_CLOSE -> %p \"%s\" (pid %lu)\n", (void *)hwnd, title, pid);
    PostMessageA(hwnd, WM_CLOSE, 0, 0);
    posted++;
    return TRUE;
}

int main(int argc, char **argv)
{
    if (argc < 2) { printf("usage: wclose <exe name>\n"); return 2; }
    target = argv[1];
    EnumWindows(enum_proc, 0);
    if (!posted) printf("no visible window of %s\n", target);
    return posted ? 0 : 1;
}
