/*
 * MIT License
 * Copyright (c) 2024 - 2026 HanfG, _VIFEXTech
 */
#include "maptile/log.h"
#include <atomic>
#include <cstdio>

namespace MapTile {

namespace {
    LogHandler g_handler = nullptr;
    void* g_user = nullptr;
    std::atomic<int> g_level(static_cast<int>(LogLevel::Warn));
}

void setLogHandler(LogHandler handler, void* user)
{
    g_handler = handler;
    g_user = user;
}

void setLogLevel(LogLevel level) { g_level.store(static_cast<int>(level), std::memory_order_relaxed); }

LogLevel logLevel() { return static_cast<LogLevel>(g_level.load(std::memory_order_relaxed)); }

const char* logLevelName(LogLevel level)
{
    switch (level) {
    case LogLevel::Error:
        return "error";
    case LogLevel::Warn:
        return "warn";
    case LogLevel::Info:
        return "info";
    case LogLevel::Debug:
        return "debug";
    case LogLevel::None:
        break;
    }
    return "none";
}

void logWrite(LogLevel level, const char* format, ...)
{
    LogHandler handler = g_handler;
    if (!handler || static_cast<int>(level) > g_level.load(std::memory_order_relaxed) || level == LogLevel::None) {
        return;
    }
    char message[MAPTILE_LOG_BUFFER];
    va_list args;
    va_start(args, format);
    const int n = std::vsnprintf(message, sizeof message, format, args);
    va_end(args);
    if (n < 0) {
        /* the format could not be applied: say that, and not nothing */
        std::snprintf(message, sizeof message, "(log: bad format)");
    }
    handler(level, message, g_user);
}

} // namespace MapTile
