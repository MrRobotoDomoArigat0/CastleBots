#pragma once
namespace castlebots {
void LogInit();                       // resolves <exe dir>\castlebots.log, starts the writer thread
void Log(const char* fmt, ...);       // timestamped line into a memory buffer (no disk I/O on the caller)
void LogFlush(bool exiting = false);  // write the buffer now (exiting: never blocks on a lock)
}
