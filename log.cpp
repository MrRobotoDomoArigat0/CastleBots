// Castle Bots - buffered logger. Log() only formats into a memory buffer (a short critical section);
// a background thread appends the buffer to castlebots.log every 200 ms, so the game thread never
// waits on the disk. LogFlush() writes synchronously (process exit).
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "log.h"

namespace castlebots {

static CRITICAL_SECTION g_logLock;
static CRITICAL_SECTION g_fileLock;
static bool g_logReady = false;
static char g_logPath[MAX_PATH] = {};
enum { kBufSize = 256 * 1024 };
static char  g_buf[kBufSize];
static DWORD g_bufLen = 0;
static DWORD g_dropped = 0;
static HANDLE g_writer = nullptr;

static void WriteOut(const char* data, DWORD len) {
    if (!len) return;
    HANDLE h = CreateFileA(g_logPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(h, data, len, &written, nullptr);
        CloseHandle(h);
    }
}

void LogFlush(bool exiting) {
    if (!g_logReady) return;
    static char local[kBufSize + 128];
    // At process exit other threads were killed, possibly holding a lock: never wait then.
    if (exiting) { if (!TryEnterCriticalSection(&g_fileLock)) return; }
    else EnterCriticalSection(&g_fileLock);
    if (exiting) { if (!TryEnterCriticalSection(&g_logLock)) { LeaveCriticalSection(&g_fileLock); return; } }
    else EnterCriticalSection(&g_logLock);
    DWORD n = g_bufLen;
    memcpy(local, g_buf, n);
    g_bufLen = 0;
    DWORD dropped = g_dropped; g_dropped = 0;
    LeaveCriticalSection(&g_logLock);
    if (dropped) n += (DWORD)_snprintf(local + n, 120, "[log] %lu lines dropped (buffer full)\r\n", (unsigned long)dropped);
    WriteOut(local, n);
    LeaveCriticalSection(&g_fileLock);
}

static DWORD WINAPI WriterThread(LPVOID) {
    for (;;) { Sleep(200); LogFlush(false); }
    return 0;
}

void LogInit() {
    if (g_logReady) return;
    InitializeCriticalSection(&g_logLock);
    InitializeCriticalSection(&g_fileLock);
    char exe[MAX_PATH] = {};
    DWORD n = GetModuleFileNameA(nullptr, exe, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        lstrcpynA(g_logPath, "castlebots.log", MAX_PATH);
    } else {
        char* slash = nullptr;
        for (char* p = exe; *p; ++p) if (*p == '\\' || *p == '/') slash = p;
        if (slash) slash[1] = '\0'; else exe[0] = '\0';
        _snprintf(g_logPath, MAX_PATH - 1, "%scastlebots.log", exe);
        g_logPath[MAX_PATH - 1] = '\0';
    }
    g_logReady = true;
    // Starts running once the loader lock is released (safe to create from DllMain).
    g_writer = CreateThread(nullptr, 0, WriterThread, nullptr, 0, nullptr);
}

void Log(const char* fmt, ...) {
    if (!g_logReady) return;
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(msg, sizeof(msg) - 1, fmt, ap);
    va_end(ap);
    msg[sizeof(msg) - 1] = '\0';

    SYSTEMTIME st;
    GetLocalTime(&st);
    char line[1200];
    int len = _snprintf(line, sizeof(line) - 1, "[%04u-%02u-%02u %02u:%02u:%02u.%03u] [tid %lu] %s\r\n",
                        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                        (unsigned long)GetCurrentThreadId(), msg);
    if (len < 0) len = (int)sizeof(line) - 1;
    line[sizeof(line) - 1] = '\0';

    EnterCriticalSection(&g_logLock);
    if (g_bufLen + (DWORD)len <= kBufSize) { memcpy(g_buf + g_bufLen, line, len); g_bufLen += len; }
    else ++g_dropped;
    LeaveCriticalSection(&g_logLock);
    if (!g_writer) LogFlush(false);   // no writer thread (e.g. creation failed): write directly
}

} // namespace castlebots
