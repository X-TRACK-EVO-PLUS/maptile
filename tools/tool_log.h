/**
 * @file tool_log.h
 * The log port of the tools: the messages of the library go to stderr (the library itself writes nowhere).
 */
#ifndef MAPTILE_TOOL_LOG_H
#define MAPTILE_TOOL_LOG_H
#include "maptile/log.h"
#include <cstdio>

inline void toolLogToStderr()
{
    MapTile::setLogHandler(
        [](MapTile::LogLevel level, const char* message, void*) { std::fprintf(stderr, "maptile %s: %s\n", MapTile::logLevelName(level), message); },
        nullptr);
}

#endif // MAPTILE_TOOL_LOG_H
