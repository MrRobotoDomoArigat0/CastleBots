// Castle Bots - buffered logger. Log() only formats into a memory buffer (a short critical section);
// a background thread appends the buffer to castlebots.log every 200 ms, so the game thread never
// waits on the disk. LogFlush() writes synchronously (process exit).
//
// Default logs stay small: essential lines only, rate-limited repeats, and a size cap that
// rotates to castlebots.old.log (at most two files). Verbose lines go through LogDiag() and
// are written only while F7 Diagnostics is on.
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "log.h"
#include "botconfig.h"

namespace castlebots {

static CRITICAL_SECTION g_logLock;
static CRITICAL_SECTION g_fileLock;
static bool g_csReady = false;
static bool g_logReady = false;
static char g_logPath[MAX_PATH] = {};
static char g_oldPath[MAX_PATH] = {};
static char g_testPath[MAX_PATH] = {};
static bool g_testNoThread = false;
static DWORD g_testNow = 0;           // 0 = real time
static DWORD g_fileBytes = 0;
enum { kBufSize = 256 * 1024 };
static char  g_buf[kBufSize];
static DWORD g_bufLen = 0;
static DWORD g_dropped = 0;
static HANDLE g_writer = nullptr;
static volatile bool g_writerStop = false;

static char  g_rateMsg[1024];
static DWORD g_rateAt = 0;
static int   g_rateSuppressed = 0;

static DWORD NowMs() {
    return g_testNow ? g_testNow : GetTickCount();
}

static void MakeOldPath(const char* logPath, char* oldPath, int cap) {
    oldPath[0] = 0;
    size_t n = strlen(logPath);
    if (n >= 4 && logPath[n - 4] == '.' &&
        (logPath[n - 3] == 'l' || logPath[n - 3] == 'L') &&
        (logPath[n - 2] == 'o' || logPath[n - 2] == 'O') &&
        (logPath[n - 1] == 'g' || logPath[n - 1] == 'G')) {
        _snprintf(oldPath, cap - 1, "%.*s.old.log", (int)(n - 4), logPath);
    } else {
        _snprintf(oldPath, cap - 1, "%s.old.log", logPath);
    }
    oldPath[cap - 1] = 0;
}

static DWORD FileSizeOf(const char* path) {
    WIN32_FILE_ATTRIBUTE_DATA ad{};
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &ad)) return 0;
    if (ad.nFileSizeHigh) return 0xFFFFFFFFu;
    return ad.nFileSizeLow;
}

static void WriteRaw(const char* data, DWORD len) {
    if (!len || !g_logPath[0]) return;
    HANDLE h = CreateFileA(g_logPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(h, data, len, &written, nullptr);
        CloseHandle(h);
        g_fileBytes += written;
    }
}

static DWORD CurrentCap() {
    return g_BotConfig.diagnostics ? (DWORD)kLogCapDiag : (DWORD)kLogCapDefault;
}

static void RotateLog(const char* why, DWORD atBytes) {
    if (!g_logPath[0] || !g_oldPath[0]) return;
    MoveFileExA(g_logPath, g_oldPath, MOVEFILE_REPLACE_EXISTING);
    g_fileBytes = 0;
    char note[280];
    int n = _snprintf(note, sizeof(note) - 1,
                      "[log] previous log saved as castlebots.old.log (%s, %lu bytes)\r\n",
                      why, (unsigned long)atBytes);
    if (n > 0) WriteRaw(note, (DWORD)n);
}

static void WriteOut(const char* data, DWORD len) {
    if (!len) return;
    if (g_fileBytes >= CurrentCap())
        RotateLog("size cap", g_fileBytes);
    WriteRaw(data, len);
    if (g_fileBytes >= CurrentCap())
        RotateLog("size cap", g_fileBytes);
}

void LogFlush(bool exiting) {
    if (!g_logReady) return;
    static char local[kBufSize + 256];
    // At process exit other threads were killed, possibly holding a lock: never wait then.
    if (exiting) { if (!TryEnterCriticalSection(&g_fileLock)) return; }
    else EnterCriticalSection(&g_fileLock);
    if (exiting) { if (!TryEnterCriticalSection(&g_logLock)) { LeaveCriticalSection(&g_fileLock); return; } }
    else EnterCriticalSection(&g_logLock);
    DWORD n = g_bufLen;
    memcpy(local, g_buf, n);
    g_bufLen = 0;
    DWORD dropped = g_dropped; g_dropped = 0;
    int extra = 0;
    if (exiting) { extra = g_rateSuppressed; g_rateSuppressed = 0; }
    LeaveCriticalSection(&g_logLock);
    if (dropped) n += (DWORD)_snprintf(local + n, 120, "[log] %lu lines dropped (buffer full)\r\n", (unsigned long)dropped);
    if (extra) n += (DWORD)_snprintf(local + n, 80, "[log] previous line repeated %d more time(s)\r\n", extra);
    WriteOut(local, n);
    LeaveCriticalSection(&g_fileLock);
}

static DWORD WINAPI WriterThread(LPVOID) {
    while (!g_writerStop) { Sleep(200); if (!g_writerStop) LogFlush(false); }
    return 0;
}

static void EnsureCs() {
    if (g_csReady) return;
    InitializeCriticalSection(&g_logLock);
    InitializeCriticalSection(&g_fileLock);
    g_csReady = true;
}

void LogInit() {
    if (g_logReady) return;
    EnsureCs();
    if (g_testPath[0]) {
        lstrcpynA(g_logPath, g_testPath, MAX_PATH);
    } else {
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
    }
    MakeOldPath(g_logPath, g_oldPath, MAX_PATH);
    DWORD existing = FileSizeOf(g_logPath);
    bool rotatedOnInit = false;
    if (existing > (DWORD)kLogRotateBytes) {
        MoveFileExA(g_logPath, g_oldPath, MOVEFILE_REPLACE_EXISTING);
        existing = 0;
        rotatedOnInit = true;
    }
    g_fileBytes = existing;
    g_bufLen = 0;
    g_dropped = 0;
    g_rateMsg[0] = 0;
    g_rateAt = 0;
    g_rateSuppressed = 0;
    g_writerStop = false;
    g_logReady = true;
    if (!g_testNoThread)
        g_writer = CreateThread(nullptr, 0, WriterThread, nullptr, 0, nullptr);
    else
        g_writer = nullptr;
    if (rotatedOnInit) {
        char note[280];
        int n = _snprintf(note, sizeof(note) - 1,
                          "[log] previous log saved as castlebots.old.log (over 1 MB at launch, %lu bytes)\r\n",
                          (unsigned long)FileSizeOf(g_oldPath));
        if (n > 0) WriteRaw(note, (DWORD)n);
    }
}

void LogTestReset() {
    if (g_logReady) {
        g_writerStop = true;
        if (g_writer) {
            WaitForSingleObject(g_writer, 1000);
            CloseHandle(g_writer);
            g_writer = nullptr;
        }
        LogFlush(false);
        g_logReady = false;
    }
    g_testNoThread = false;
    g_testPath[0] = 0;
    g_testNow = 0;
    g_rateMsg[0] = 0;
    g_rateAt = 0;
    g_rateSuppressed = 0;
    g_fileBytes = 0;
}

void LogTestSetPath(const char* path) {
    g_testNoThread = true;
    if (path) lstrcpynA(g_testPath, path, MAX_PATH);
    else g_testPath[0] = 0;
}

void LogTestSetNowMs(DWORD ms) { g_testNow = ms; }

DWORD LogTestFileBytes() { return g_fileBytes; }

static void Enqueue(const char* msg, bool rateLimit) {
    if (!g_logReady) return;

    if (rateLimit) {
        EnterCriticalSection(&g_logLock);
        DWORD now = NowMs();
        if (g_rateMsg[0] && strcmp(g_rateMsg, msg) == 0 && now - g_rateAt < 5000) {
            ++g_rateSuppressed;
            LeaveCriticalSection(&g_logLock);
            return;
        }
        int extra = g_rateSuppressed;
        g_rateSuppressed = 0;
        lstrcpynA(g_rateMsg, msg, sizeof(g_rateMsg));
        g_rateAt = now;
        LeaveCriticalSection(&g_logLock);
        if (extra) {
            char rpt[96];
            _snprintf(rpt, sizeof(rpt) - 1, "previous line repeated %d more time(s)", extra);
            rpt[sizeof(rpt) - 1] = 0;
            Enqueue(rpt, false);
        }
    }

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
    if (!g_writer) LogFlush(false);
}

void Log(const char* fmt, ...) {
    if (!g_logReady) return;
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(msg, sizeof(msg) - 1, fmt, ap);
    va_end(ap);
    msg[sizeof(msg) - 1] = '\0';
    Enqueue(msg, true);
}

void LogDiag(const char* fmt, ...) {
    if (!g_logReady || !g_BotConfig.diagnostics) return;
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(msg, sizeof(msg) - 1, fmt, ap);
    va_end(ap);
    msg[sizeof(msg) - 1] = '\0';
    Enqueue(msg, false);
}

}
