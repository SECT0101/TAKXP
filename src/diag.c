/* TAK98 - diagnostics log (LOGS\TAK98.LOG, rotates at 512 KB) and crash handler */
#include "takxp.h"
#include <stdarg.h>

static CRITICAL_SECTION dcs;
static int dInit;

void diag(const char *fmt, ...)
{
    char path[MAX_PATH + 32], old[MAX_PATH + 32], line[600];
    va_list ap;
    SYSTEMTIME st;
    HANDLE h;
    DWORD w, size;
    int n;
    if (!dInit) return;
    GetLocalTime(&st);
    n = sprintf(line, "%04d-%02d-%02d %02d:%02d:%02d ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    va_start(ap, fmt);
    _vsnprintf(line + n, sizeof line - n - 3, fmt, ap);
    va_end(ap);
    line[sizeof line - 3] = 0;
    strcat(line, "\r\n");
    EnterCriticalSection(&dcs);
    sprintf(path, "%sLOGS", exeDir);
    CreateDirectoryA(path, NULL);
    sprintf(path, "%sLOGS\\TAKXP.LOG", exeDir);
    h = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        size = GetFileSize(h, NULL);
        if (size != 0xFFFFFFFF && size > 512 * 1024) {
            CloseHandle(h);
            sprintf(old, "%sLOGS\\TAKXP.OLD", exeDir);
            DeleteFileA(old);
            MoveFileA(path, old);
            h = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        }
        if (h != INVALID_HANDLE_VALUE) {
            SetFilePointer(h, 0, NULL, FILE_END);
            WriteFile(h, line, (DWORD)strlen(line), &w, NULL);
            CloseHandle(h);
        }
    }
    LeaveCriticalSection(&dcs);
}

void diag_memory(void)
{
    MEMORYSTATUS m;
    m.dwLength = sizeof m;
    GlobalMemoryStatus(&m);
    diag("memory: load %lu%%, free RAM %lu KB of %lu KB, free page file %lu KB",
         (unsigned long)m.dwMemoryLoad, (unsigned long)(m.dwAvailPhys / 1024), (unsigned long)(m.dwTotalPhys / 1024),
         (unsigned long)(m.dwAvailPageFile / 1024));
}

static LONG WINAPI crash(EXCEPTION_POINTERS *ep)
{
    char t[300];
    unsigned long code = ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionCode : 0;
    unsigned long addr = ep && ep->ExceptionRecord ? (unsigned long)(INT_PTR)ep->ExceptionRecord->ExceptionAddress : 0;
    unsigned long base = (unsigned long)(INT_PTR)GetModuleHandleA(NULL);
    diag("CRASH: exception %08lX at %08lX (TAKXP.EXE+%08lX)", code, addr, addr - base);
    diag_memory();
    sprintf(t, APP_TITLE " hit a fatal error (exception %08lX at TAKXP.EXE+%08lX) and must close.\n\n"
               "Details were saved in LOGS\\TAKXP.LOG. Please send that file with a note of what you were doing.",
            code, addr - base);
    MessageBoxA(NULL, t, APP_TITLE, MB_ICONSTOP | MB_TASKMODAL);
    return EXCEPTION_EXECUTE_HANDLER;
}

void diag_start(void)
{
    OSVERSIONINFOA v;
    InitializeCriticalSection(&dcs);
    dInit = 1;
    SetUnhandledExceptionFilter(crash);
    v.dwOSVersionInfoSize = sizeof v;
    GetVersionExA(&v);
    diag("---- " APP_TITLE " " APP_VER " start, Windows %lu.%lu build %lu %s", (unsigned long)v.dwMajorVersion,
         (unsigned long)v.dwMinorVersion, (unsigned long)(v.dwBuildNumber & 0xFFFF), v.szCSDVersion);
    diag_memory();
}
