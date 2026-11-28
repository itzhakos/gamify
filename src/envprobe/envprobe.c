/* envprobe: which environment a Wine process got, for the per-program variables of
 * src/patches/kernelbase-appdefaults-environment.patch (docs/app.md "Game fixes").
 *
 *   envprobe                      report: written to <this exe>.txt next to the exe, and stdout
 *   envprobe inherit <child.exe>  start <child.exe> with CreateProcessW, lpEnvironment NULL
 *   envprobe unicode <child.exe>  ... with an explicit CREATE_UNICODE_ENVIRONMENT block
 *   envprobe ansi <child.exe>     ... with an explicit ANSI block (CreateProcessA)
 *
 * The explicit blocks hold SystemRoot, PROBE_BLOCK=<kind>, SteamDeck=0 and REMOVE_ME=1 only.
 * The parent waits for the child and writes its own report afterwards. Copy the exe to the
 * names under test (GoWR.exe has a built-in fix; other names get `cross bottle env`).
 * The report: the variables below and cpuid's AVX/AVX2/F16C/FMA bits (Rosetta reports them
 * when ROSETTA_ADVERTISE_AVX=1 was in the process's Unix environment at exec).
 */
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <cpuid.h>

static const char *names[] = { "SteamDeck", "PROBE_BLOCK", "REMOVE_ME", "KEEP_ME", "EXPANDED",
                               "__CX_UNIX_ROSETTA_ADVERTISE_AVX", "WINENCPU" };

static void report(void)
{
    char path[MAX_PATH + 8], value[512], line[1024];
    unsigned int a, b, c, d, i, n;
    FILE *f;

    n = GetModuleFileNameA(NULL, path, MAX_PATH);
    strcpy(path + n, ".txt");
    f = fopen(path, "w");
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
    {
        DWORD len = GetEnvironmentVariableA(names[i], value, sizeof(value));
        snprintf(line, sizeof(line), "%s=%s\n", names[i], len ? value : "(unset)");
        fputs(line, stdout);
        if (f) fputs(line, f);
    }
    __cpuid(1, a, b, c, d);
    snprintf(line, sizeof(line), "cpuid AVX=%u F16C=%u FMA=%u", !!(c & (1u << 28)), !!(c & (1u << 29)), !!(c & (1u << 12)));
    __cpuid_count(7, 0, a, b, c, d);
    snprintf(line + strlen(line), sizeof(line) - strlen(line), " AVX2=%u\n", !!(b & (1u << 5)));
    fputs(line, stdout);
    if (f) { fputs(line, f); fclose(f); }
}

static int spawn(const char *kind, const char *child)
{
    static const char ansi[] = "PROBE_BLOCK=ansi\0REMOVE_ME=1\0SteamDeck=0\0SystemRoot=C:\\windows\0";
    static const WCHAR unicode[] = L"PROBE_BLOCK=unicode\0REMOVE_ME=1\0SteamDeck=0\0SystemRoot=C:\\windows\0";
    char cmdline[MAX_PATH + 2];
    WCHAR cmdlineW[MAX_PATH + 2];
    STARTUPINFOA sa = { sizeof(sa) };
    STARTUPINFOW sw = { sizeof(sw) };
    PROCESS_INFORMATION pi;
    BOOL ok;

    snprintf(cmdline, sizeof(cmdline), "%s", child);
    MultiByteToWideChar(CP_ACP, 0, cmdline, -1, cmdlineW, MAX_PATH + 2);
    if (!strcmp(kind, "ansi"))
        ok = CreateProcessA(NULL, cmdline, NULL, NULL, FALSE, 0, (void *)ansi, NULL, &sa, &pi);
    else if (!strcmp(kind, "unicode"))
        ok = CreateProcessW(NULL, cmdlineW, NULL, NULL, FALSE, CREATE_UNICODE_ENVIRONMENT, (void *)unicode, NULL, &sw, &pi);
    else
        ok = CreateProcessW(NULL, cmdlineW, NULL, NULL, FALSE, 0, NULL, NULL, &sw, &pi);
    if (!ok)
    {
        printf("CreateProcess(%s, %s) failed: %lu\n", kind, child, GetLastError());
        return 1;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    printf("started %s (%s environment)\n", child, kind);
    return 0;
}

int main(int argc, char **argv)
{
    int ret = argc > 2 ? spawn(argv[1], argv[2]) : 0;
    report();
    return ret;
}
