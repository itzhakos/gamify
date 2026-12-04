/* stackprobe: print every thread's stack of a process in the bottle without attaching a debugger.
 *   stackprobe <pid (0x.. or decimal)> [maxframes] [nosuspend]
 * Default: suspends one thread at a time, GetThreadContext + dbghelp StackWalk64, resumes it.
 * nosuspend: for a process where SuspendThread never returns (winedbg hangs on it too): takes the
 * PE registers Wine saved at the thread's last syscall entry (x86_64: TEB+0x328 is
 * amd64_thread_data()->syscall_frame; rip +0x70, rsp +0x88, rbp +0x98), which is where a thread
 * blocked in a wait is. Also prints the owner of the loader lock (PEB->LoaderLock).
 * Found God of War Ragnarok's render thread in MiniDumpWriteDump this way (docs/steam-link.md). */
#include <windows.h>
#include <winternl.h>
#include <tlhelp32.h>
#include <dbghelp.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct { NTSTATUS ExitStatus; PVOID TebBaseAddress; CLIENT_ID ClientId; ULONG_PTR AffinityMask; LONG Priority; LONG BasePriority; } MY_TBI;
typedef NTSTATUS (WINAPI *pNtQIP)(HANDLE, PROCESSINFOCLASS, PVOID, ULONG, PULONG);
typedef HRESULT (WINAPI *pGTD)(HANDLE, PWSTR *);

static void print_addr(HANDLE proc, DWORD64 addr)
{
    char buf[sizeof(SYMBOL_INFO) + 256];
    SYMBOL_INFO *sym = (SYMBOL_INFO *)buf;
    IMAGEHLP_MODULE64 mod;
    DWORD64 disp = 0;
    mod.SizeOfStruct = sizeof(mod);
    printf("    %016llx", (unsigned long long)addr);
    if (SymGetModuleInfo64(proc, addr, &mod))
        printf(" %s+0x%llx", mod.ModuleName, (unsigned long long)(addr - mod.BaseOfImage));
    else
        printf(" ?");
    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
    sym->MaxNameLen = 255;
    if (SymFromAddr(proc, addr, &disp, sym))
        printf(" (%s+0x%llx)", sym->Name, (unsigned long long)disp);
    printf("\n");
}

int main(int argc, char **argv)
{
    DWORD pid, maxframes = 40;
    HANDLE proc, snap;
    THREADENTRY32 te;
    PROCESS_BASIC_INFORMATION pbi;
    pNtQIP NtQIP = (pNtQIP)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQueryInformationProcess");
    pGTD GTD = (pGTD)GetProcAddress(GetModuleHandleA("kernelbase.dll"), "GetThreadDescription");

    typedef NTSTATUS (WINAPI *pNtQIT_t)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    pNtQIT_t NtQIT = (pNtQIT_t)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQueryInformationThread");
    BOOL nosuspend = FALSE;

    if (argc < 2) { printf("usage: stackprobe <pid> [maxframes] [nosuspend]\n"); return 1; }
    pid = strtoul(argv[1], NULL, 0);
    if (argc > 2) maxframes = strtoul(argv[2], NULL, 0);
    if (argc > 3 && !strcmp(argv[3], "nosuspend")) nosuspend = TRUE;
    setvbuf(stdout, NULL, _IONBF, 0);

    proc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!proc) { printf("OpenProcess failed %lu\n", GetLastError()); return 1; }

    if (NtQIP && !NtQIP(proc, ProcessBasicInformation, &pbi, sizeof(pbi), NULL))
    {
        ULONG_PTR lockptr = 0;
        SIZE_T got;
        struct { void *DebugInfo; LONG LockCount; LONG RecursionCount; ULONG_PTR OwningThread; } cs;
        if (ReadProcessMemory(proc, (char *)pbi.PebBaseAddress + 0x110, &lockptr, sizeof(lockptr), &got) &&
            ReadProcessMemory(proc, (void *)lockptr, &cs, sizeof(cs), &got))
            printf("LoaderLock %p: LockCount %ld RecursionCount %ld OwningThread %04lx\n",
                   (void *)lockptr, cs.LockCount, cs.RecursionCount, (unsigned long)cs.OwningThread);
    }

    SymSetOptions(SYMOPT_DEFERRED_LOADS | SYMOPT_UNDNAME);
    if (!SymInitialize(proc, NULL, TRUE)) printf("SymInitialize failed %lu\n", GetLastError());

    snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    te.dwSize = sizeof(te);
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te))
    {
        HANDLE th;
        CONTEXT ctx;
        STACKFRAME64 sf;
        PWSTR desc = NULL;
        DWORD n;

        if (te.th32OwnerProcessID != pid) continue;
        th = OpenThread(THREAD_ALL_ACCESS, FALSE, te.th32ThreadID);
        if (!th) { printf("thread %04lx: OpenThread failed %lu\n", te.th32ThreadID, GetLastError()); continue; }
        printf("thread %04lx", te.th32ThreadID);
        if (GTD && SUCCEEDED(GTD(th, &desc)) && desc) { printf(" \"%ls\"", desc); LocalFree(desc); }
        printf("\n");
        memset(&ctx, 0, sizeof(ctx));
        if (nosuspend)
        {
            /* Wine x86_64: TEB+0x328 = amd64_thread_data()->syscall_frame; the frame holds the PE
             * registers saved at the last syscall entry (valid while the thread is blocked in one). */
            MY_TBI tbi;
            ULONG64 fp = 0, f[20];
            SIZE_T got;
            if (!NtQIT || NtQIT(th, 0 /* ThreadBasicInformation */, &tbi, sizeof(tbi), NULL) ||
                !ReadProcessMemory(proc, (char *)tbi.TebBaseAddress + 0x328, &fp, sizeof(fp), &got) ||
                !ReadProcessMemory(proc, (void *)fp, f, sizeof(f), &got))
            { printf("    could not read syscall frame\n"); CloseHandle(th); continue; }
            ctx.Rax = f[0]; ctx.Rbx = f[1]; ctx.Rcx = f[2]; ctx.Rdx = f[3]; ctx.Rsi = f[4]; ctx.Rdi = f[5];
            ctx.R8 = f[6]; ctx.R9 = f[7]; ctx.R10 = f[8]; ctx.R11 = f[9]; ctx.R12 = f[10]; ctx.R13 = f[11];
            ctx.R14 = f[12]; ctx.R15 = f[13]; ctx.Rip = f[14]; ctx.Rsp = f[17]; ctx.Rbp = f[19];
            ctx.ContextFlags = CONTEXT_FULL;
        }
        else
        {
            if (SuspendThread(th) == (DWORD)-1) { printf("    SuspendThread failed %lu\n", GetLastError()); CloseHandle(th); continue; }
            ctx.ContextFlags = CONTEXT_FULL;
            if (!GetThreadContext(th, &ctx)) { printf("    GetThreadContext failed %lu\n", GetLastError()); ResumeThread(th); CloseHandle(th); continue; }
        }
        memset(&sf, 0, sizeof(sf));
        sf.AddrPC.Offset = ctx.Rip;    sf.AddrPC.Mode = AddrModeFlat;
        sf.AddrStack.Offset = ctx.Rsp; sf.AddrStack.Mode = AddrModeFlat;
        sf.AddrFrame.Offset = ctx.Rbp; sf.AddrFrame.Mode = AddrModeFlat;
        for (n = 0; n < maxframes; n++)
        {
            if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, proc, th, &sf, &ctx, NULL,
                             SymFunctionTableAccess64, SymGetModuleBase64, NULL)) break;
            if (!sf.AddrPC.Offset) break;
            print_addr(proc, sf.AddrPC.Offset);
        }
        if (!nosuspend) ResumeThread(th);
        CloseHandle(th);
    }
    CloseHandle(snap);
    SymCleanup(proc);
    CloseHandle(proc);
    return 0;
}
