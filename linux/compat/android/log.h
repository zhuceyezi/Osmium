#pragma once

#include <cstdarg>
#include <syslog.h>

constexpr int ANDROID_LOG_INFO = LOG_DEBUG;
constexpr int ANDROID_LOG_WARN = LOG_WARNING;
constexpr int ANDROID_LOG_ERROR = LOG_ERR;

inline void __android_log_print(int level, const char* tag, const char* format, ...)
{
    va_list args;
    va_start(args, format);
    if (level != ANDROID_LOG_INFO) vsyslog(level, format, args);
    va_end(args);
}
