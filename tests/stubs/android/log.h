// Host-test stand-in for Android's <android/log.h>: logs to stdout.
#pragma once

#include <cstdio>
#include <cstdarg>

extern "C" {
typedef enum {
    ANDROID_LOG_ERROR = 6,
    ANDROID_LOG_WARN = 5,
    ANDROID_LOG_INFO = 4,
} android_LogPriority;

inline int __android_log_print(int /*prio*/, const char* tag, const char* fmt, ...) {
    std::fputs("[log] ", stdout);
    std::fputs(tag, stdout);
    std::fputs(": ", stdout);
    va_list ap;
    va_start(ap, fmt);
    std::vprintf(fmt, ap);
    va_end(ap);
    std::fputc('\n', stdout);
    return 1;
}
}
