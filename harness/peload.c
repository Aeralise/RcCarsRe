/* Maps the original RCCARS.exe at its fixed image base (0x400000) into the current process without
 * running it: sections are copied, imports resolved with LoadLibrary/GetProcAddress. No relocations
 * are needed (the exe has no .reloc). The harness itself is linked at 0x60000000 so the range is free.
 */
#include <windows.h>
#include <stdio.h>
#include "peload.h"

static unsigned char *read_file(const char *path, DWORD *size)
{
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    unsigned char *buf;
    DWORD got;
    if (f == INVALID_HANDLE_VALUE)
        return NULL;
    *size = GetFileSize(f, NULL);
    buf = (unsigned char *)malloc(*size);
    if (!buf || !ReadFile(f, buf, *size, &got, NULL) || got != *size) {
        CloseHandle(f);
        free(buf);
        return NULL;
    }
    CloseHandle(f);
    return buf;
}

#define RESERVED_ENV "RCCARS_IMAGE_RESERVED"

/* The heap or stack of a normally started process may already sit in 0x400000..; so the harness
 * restarts itself suspended, reserves the image range in the child before it runs, and resumes it.
 * Returns -1 in the child (go on), otherwise the child's exit code. */
int pe_relaunch_reserved(uint32_t base, uint32_t size)
{
    char exe[MAX_PATH];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    DWORD code = 3;
    if (GetEnvironmentVariableA(RESERVED_ENV, NULL, 0))
        return -1;
    GetModuleFileNameA(NULL, exe, MAX_PATH);
    SetEnvironmentVariableA(RESERVED_ENV, "1");
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessA(exe, GetCommandLineA(), NULL, NULL, TRUE, CREATE_SUSPENDED, NULL, NULL, &si, &pi)) {
        fprintf(stderr, "relaunch failed (%lu)\n", GetLastError());
        return 3;
    }
    if (!VirtualAllocEx(pi.hProcess, (void *)(uintptr_t)base, size, MEM_RESERVE, PAGE_NOACCESS))
        fprintf(stderr, "reserving %08x+%x in the child failed (%lu)\n", base, size, GetLastError());
    ResumeThread(pi.hThread);
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
}

int pe_map(const char *path, int resolve_imports)
{
    DWORD size, i;
    unsigned char *file = read_file(path, &size), *base;
    IMAGE_NT_HEADERS32 *nt;
    IMAGE_SECTION_HEADER *sec;
    IMAGE_DATA_DIRECTORY *dir;

    if (!file) {
        fprintf(stderr, "pe_map: cannot read %s\n", path);
        return 0;
    }
    nt = (IMAGE_NT_HEADERS32 *)(file + ((IMAGE_DOS_HEADER *)file)->e_lfanew);
    base = (unsigned char *)VirtualAlloc((void *)(uintptr_t)nt->OptionalHeader.ImageBase,
                                         nt->OptionalHeader.SizeOfImage, MEM_RESERVE | MEM_COMMIT,
                                         PAGE_EXECUTE_READWRITE);
    if (!base)  /* already reserved by pe_relaunch_reserved() */
        base = (unsigned char *)VirtualAlloc((void *)(uintptr_t)nt->OptionalHeader.ImageBase,
                                             nt->OptionalHeader.SizeOfImage, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (base != (unsigned char *)(uintptr_t)nt->OptionalHeader.ImageBase) {
        fprintf(stderr, "pe_map: image range %08lx+%lx is not free (%lu)\n", nt->OptionalHeader.ImageBase,
                nt->OptionalHeader.SizeOfImage, GetLastError());
        return 0;
    }
    memcpy(base, file, nt->OptionalHeader.SizeOfHeaders);
    sec = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        DWORD n = sec[i].SizeOfRawData < sec[i].Misc.VirtualSize || !sec[i].Misc.VirtualSize
                      ? sec[i].SizeOfRawData : sec[i].Misc.VirtualSize;
        memcpy(base + sec[i].VirtualAddress, file + sec[i].PointerToRawData, n);
    }
    dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (resolve_imports && dir->Size) {
        IMAGE_IMPORT_DESCRIPTOR *imp = (IMAGE_IMPORT_DESCRIPTOR *)(base + dir->VirtualAddress);
        for (; imp->Name; imp++) {
            const char *dll = (const char *)(base + imp->Name);
            HMODULE h = LoadLibraryA(dll);
            DWORD *lookup = (DWORD *)(base + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
            DWORD *iat = (DWORD *)(base + imp->FirstThunk);
            for (; *lookup; lookup++, iat++) {
                FARPROC p = NULL;
                if (h) {
                    if (*lookup & IMAGE_ORDINAL_FLAG32)
                        p = GetProcAddress(h, (LPCSTR)(uintptr_t)(*lookup & 0xffff));
                    else
                        p = GetProcAddress(h, (const char *)((IMAGE_IMPORT_BY_NAME *)(base + *lookup))->Name);
                }
                *iat = (DWORD)(uintptr_t)p;
            }
        }
    }
    free(file);
    return 1;
}
