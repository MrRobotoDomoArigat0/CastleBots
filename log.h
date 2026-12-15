#pragma once
#include <windows.h>
namespace castlebots {

// Always-on: startup, errors, menu changes, character select, level/boss, deaths,
// revives, stuck-detect, and catapult/door failures. Identical lines are rate-limited
// (at most one write per 5 s, then a "repeated N more time(s)" count).
void LogInit();                       // resolves <exe dir>\castlebots.log, starts the writer thread
void Log(const char* fmt, ...);       // timestamped line into a memory buffer (no disk I/O on the caller)
void LogFlush(bool exiting = false);  // write the buffer now (exiting: never blocks on a lock)

// Verbose: bot movement, AI decisions, input lines, state snapshots. Written only
// while F7 Diagnostics is ON (off by default, not saved between launches).
void LogDiag(const char* fmt, ...);

// Test hooks. LogTestSetPath must be called before LogInit; no writer thread is
// started, so Log() writes through on LogFlush (or immediately when there is no thread).
void LogTestReset();                  // flush, stop the writer, allow LogInit again
void LogTestSetPath(const char* path);
void LogTestSetNowMs(DWORD ms);       // 0 = use the real clock
DWORD LogTestFileBytes();             // current log file size as last written
enum { kLogRotateBytes = 1024 * 1024, kLogCapDefault = 1024 * 1024, kLogCapDiag = 5 * 1024 * 1024 };

}
