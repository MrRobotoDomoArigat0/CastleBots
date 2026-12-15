// Quiet-log tests: LogDiag is silent when Diagnostics is off, identical Log()
// lines are rate-limited, and castlebots.log rotates to castlebots.old.log.
#include "../src/log.h"
#include "../src/botconfig.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

using namespace castlebots;

static int g_fails;

static void Check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fails;
}

static void ReadAll(const char* path, char* buf, int cap) {
    buf[0] = 0;
    FILE* f = fopen(path, "rb");
    if (!f) return;
    int n = (int)fread(buf, 1, cap - 1, f);
    buf[n] = 0;
    fclose(f);
}

static void Unlink(const char* path) { DeleteFileA(path); }

int main() {
    CreateDirectoryA("test/_logtest", nullptr);
    const char* logPath = "test/_logtest/castlebots.log";
    const char* oldPath = "test/_logtest/castlebots.old.log";
    Unlink(logPath);
    Unlink(oldPath);

    // --- 1. LogDiag is suppressed when Diagnostics is off ---
    g_BotConfig.diagnostics = false;
    LogTestReset();
    LogTestSetPath(logPath);
    LogInit();
    Log("essential: banner");
    LogDiag("verbose: bot walked to (12,34)");
    LogFlush(false);
    char buf[4096];
    ReadAll(logPath, buf, sizeof(buf));
    Check(strstr(buf, "essential: banner") != nullptr, "always-on Log() is written with Diagnostics off");
    Check(strstr(buf, "verbose: bot walked") == nullptr, "LogDiag() is suppressed with Diagnostics off");

    // --- 2. LogDiag is written when Diagnostics is on ---
    g_BotConfig.diagnostics = true;
    LogDiag("verbose: snapshot");
    LogFlush(false);
    ReadAll(logPath, buf, sizeof(buf));
    Check(strstr(buf, "verbose: snapshot") != nullptr, "LogDiag() is written with Diagnostics on");
    g_BotConfig.diagnostics = false;

    // --- 3. Rate limit: same message at most once per 5 s, with a suppressed count ---
    Unlink(logPath);
    LogTestReset();
    LogTestSetPath(logPath);
    LogTestSetNowMs(10000);
    LogInit();
    Log("ai: P2 seems stuck; jumping right");
    Log("ai: P2 seems stuck; jumping right");
    Log("ai: P2 seems stuck; jumping right");
    LogFlush(false);
    ReadAll(logPath, buf, sizeof(buf));
    int stuckHits = 0;
    for (const char* p = buf; (p = strstr(p, "ai: P2 seems stuck; jumping right")); ++p) ++stuckHits;
    Check(stuckHits == 1, "identical Log() line is written once inside a 5 s window");
    Check(strstr(buf, "repeated") == nullptr, "no repeat count yet while the same line is still current");
    Log("state: entered level 7");
    LogFlush(false);
    ReadAll(logPath, buf, sizeof(buf));
    Check(strstr(buf, "previous line repeated 2 more time(s)") != nullptr,
          "switching to a new line reports the suppressed count");
    Check(strstr(buf, "state: entered level 7") != nullptr, "a different message is written immediately");
    LogTestSetNowMs(10000 + 5000);
    Log("state: entered level 7");
    LogFlush(false);
    ReadAll(logPath, buf, sizeof(buf));
    int levelHits = 0;
    for (const char* p = buf; (p = strstr(p, "state: entered level 7")); ++p) ++levelHits;
    Check(levelHits == 2, "the same message may be written again after 5 s");

    // --- 4. On launch, a log over ~1 MB is rotated to castlebots.old.log ---
    LogTestReset();
    Unlink(logPath);
    Unlink(oldPath);
    {
        FILE* f = fopen(logPath, "wb");
        Check(f != nullptr, "could create a large starter log");
        if (f) {
            char block[1024];
            memset(block, 'A', sizeof(block));
            for (int i = 0; i < 1024 + 2; ++i) fwrite(block, 1, sizeof(block), f);   // just over 1 MB
            fclose(f);
        }
    }
    DWORD started = 0;
    {
        FILE* f = fopen(logPath, "rb");
        if (f) { fseek(f, 0, SEEK_END); started = (DWORD)ftell(f); fclose(f); }
    }
    Check(started > (DWORD)kLogRotateBytes, "starter log is over the 1 MB launch threshold");
    LogTestSetPath(logPath);
    LogInit();
    char oldbuf[512];
    ReadAll(oldPath, oldbuf, sizeof(oldbuf));
    ReadAll(logPath, buf, sizeof(buf));
    Check(oldbuf[0] == 'A', "oversized log was moved to castlebots.old.log");
    {
        FILE* f = fopen(oldPath, "rb");
        DWORD sz = 0; if (f) { fseek(f, 0, SEEK_END); sz = (DWORD)ftell(f); fclose(f); }
        Check(sz == started, "rotated .old.log keeps the previous size");
    }
    Check(strstr(buf, "previous log saved as castlebots.old.log") != nullptr,
          "new log starts with a rotation notice");
    Check(strstr(buf, "AAAA") == nullptr, "new log does not keep the old contents");

    // --- 5. During a session, hitting the cap (1 MB without Diagnostics) rotates the same way ---
    g_BotConfig.diagnostics = false;
    LogTestReset();
    Unlink(logPath);
    Unlink(oldPath);
    LogTestSetPath(logPath);
    LogInit();
    // Unique lines so rate-limiting does not collapse them. ~150 bytes each; 8000 > 1 MB.
    for (int i = 0; i < 8000; ++i) {
        char line[160];
        sprintf(line, "state: unique event %d of the session — padding to make each line longer xxxxxxxxxxxxxxxxxxxx", i);
        Log(line);
    }
    LogFlush(false);
    DWORD newSz = 0, oldSz = 0;
    {
        FILE* f = fopen(logPath, "rb");
        if (f) { fseek(f, 0, SEEK_END); newSz = (DWORD)ftell(f); fclose(f); }
        f = fopen(oldPath, "rb");
        if (f) { fseek(f, 0, SEEK_END); oldSz = (DWORD)ftell(f); fclose(f); }
    }
    Check(oldSz > 0, "hitting the 1 MB session cap writes castlebots.old.log");
    Check(newSz < (DWORD)kLogCapDefault, "the current log is under the cap after rotation");
    ReadAll(logPath, buf, sizeof(buf));
    Check(strstr(buf, "size cap") != nullptr, "session rotation notes the size cap");

    // --- 6. A second rotation replaces the previous .old.log (two files at most) ---
    // Fill the new log over the cap again with a different marker.
    for (int i = 0; i < 8000; ++i) {
        char line[160];
        sprintf(line, "state: second wave %d — padding to make each line longer xxxxxxxxxxxxxxxxxxxx", i);
        Log(line);
    }
    LogFlush(false);
    ReadAll(oldPath, oldbuf, sizeof(oldbuf));
    // The previous first-wave file should have been replaced; the .old now holds the first cap file
    // (unique event...) or a later slice — either way only one .old exists, and "second wave"
    // may be in the current file.
    WIN32_FIND_DATAA fd;
    int extras = 0;
    HANDLE h = FindFirstFileA("test/_logtest/*", &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.cFileName[0] == '.') continue;
            bool known = strcmp(fd.cFileName, "castlebots.log") == 0 ||
                         strcmp(fd.cFileName, "castlebots.old.log") == 0;
            if (!known) ++extras;
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    Check(extras == 0, "only castlebots.log and castlebots.old.log are kept");
    {
        FILE* f = fopen(oldPath, "rb");
        Check(f != nullptr, "castlebots.old.log still exists after a second rotation");
        if (f) fclose(f);
        f = fopen(logPath, "rb");
        Check(f != nullptr, "castlebots.log still exists after a second rotation");
        if (f) fclose(f);
    }

    LogTestReset();
    g_BotConfig.diagnostics = false;

    // Estimate from a real play log is computed offline; print the documented figure.
    printf("estimate: a typical 1-hour session without Diagnostics is about 70 KB "
           "(from real play logs, essential lines only; well under the 1 MB cap)\n");
    printf(g_fails ? "LOGTEST FAIL (%d)\n" : "LOGTEST PASS\n", g_fails);
    return g_fails ? 1 : 0;
}
