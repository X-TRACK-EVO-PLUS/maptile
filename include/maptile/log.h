/**
 * @file log.h
 * The output port of the library: where the messages about faults go.
 *
 * The library does not write anywhere by itself (no stderr, no printf, no file): a message goes to the function that the
 * program sets with setLogHandler(), and is dropped while there is none. On a device the function writes to the UART, to a
 * ring buffer or to the log of the system; on a host it writes to stderr.
 *
 *   static void toUart(MapTile::LogLevel level, const char* message, void* user)
 *   {
 *       uart_puts(MapTile::logLevelName(level));
 *       uart_puts(message);
 *   }
 *   MapTile::setLogHandler(toUart, nullptr);
 *   MapTile::setLogLevel(MapTile::LogLevel::Warn);
 *
 * What is logged: an error is a fault that makes a call fail (a file that cannot be read, a tile that does not decode, memory
 * that is not there), a warning is a fault that the library works around, info and debug are for the one who looks for a
 * problem. A tile that is just not in the data (a place without roads) is not a fault and is not logged.
 *
 * Thread safety: the handler is called on the thread that logs, and several threads log (the decoding of tiles runs on the
 * threads of BitmapPool). Set the handler before the threads start; the function must be safe to call from any thread. The level
 * may be changed at any time, from any thread.
 *
 * Cost: a message is formatted on the stack, in MAPTILE_LOG_BUFFER bytes (longer messages are cut), and only when its level
 * is on. MAPTILE_LOG_LEVEL removes the calls from the build: 0 none, 1 errors, 2 + warnings, 3 + info, 4 + debug (the
 * default). With 0 the library has no log code and no format strings in the binary.
 */
#ifndef MAPTILE_LOG_H
#define MAPTILE_LOG_H

#include <cstdarg>

#ifndef MAPTILE_LOG_LEVEL
#define MAPTILE_LOG_LEVEL 4
#endif

#ifndef MAPTILE_LOG_BUFFER
#define MAPTILE_LOG_BUFFER 160
#endif

#if defined(__GNUC__)
#define MAPTILE_PRINTF_LIKE(fmt, args) __attribute__((format(printf, fmt, args)))
#else
#define MAPTILE_PRINTF_LIKE(fmt, args)
#endif

namespace MapTile {

/// From the worst to the least important; a message is passed on when its level is this one or a worse one
enum class LogLevel : int {
    None = 0, ///< as the level to pass on: nothing
    Error = 1,
    Warn = 2,
    Info = 3,
    Debug = 4,
};

/// A message without a line end, in a buffer that is valid during the call only
typedef void (*LogHandler)(LogLevel level, const char* message, void* user);

/// Where the messages go; nullptr drops them (this is the state at the start). `user` is passed back to the function.
void setLogHandler(LogHandler handler, void* user = nullptr);

/// The worst level that is passed on; Warn at the start. May be changed while the library is in use.
void setLogLevel(LogLevel level);
LogLevel logLevel();

/// "error", "warn", "info" or "debug", for the function that writes the message
const char* logLevelName(LogLevel level);

/// printf-style; prefer the MAPTILE_LOG* macros, which also drop the call from the build
void logWrite(LogLevel level, const char* format, ...) MAPTILE_PRINTF_LIKE(2, 3);

} // namespace MapTile

/* A call that is left out of the build still names its arguments: they are used (so there is no warning about a variable that only
 * the messages read) and the format is checked, and the compiler removes the call, with its format string */
#define MAPTILE_LOG_OFF(level, ...)                                       \
    do {                                                                  \
        if (false)                                                        \
            ::MapTile::logWrite(::MapTile::LogLevel::level, __VA_ARGS__); \
    } while (0)

#if MAPTILE_LOG_LEVEL >= 1
#define MAPTILE_LOGE(...) ::MapTile::logWrite(::MapTile::LogLevel::Error, __VA_ARGS__)
#else
#define MAPTILE_LOGE(...) MAPTILE_LOG_OFF(Error, __VA_ARGS__)
#endif
#if MAPTILE_LOG_LEVEL >= 2
#define MAPTILE_LOGW(...) ::MapTile::logWrite(::MapTile::LogLevel::Warn, __VA_ARGS__)
#else
#define MAPTILE_LOGW(...) MAPTILE_LOG_OFF(Warn, __VA_ARGS__)
#endif
#if MAPTILE_LOG_LEVEL >= 3
#define MAPTILE_LOGI(...) ::MapTile::logWrite(::MapTile::LogLevel::Info, __VA_ARGS__)
#else
#define MAPTILE_LOGI(...) MAPTILE_LOG_OFF(Info, __VA_ARGS__)
#endif
#if MAPTILE_LOG_LEVEL >= 4
#define MAPTILE_LOGD(...) ::MapTile::logWrite(::MapTile::LogLevel::Debug, __VA_ARGS__)
#else
#define MAPTILE_LOGD(...) MAPTILE_LOG_OFF(Debug, __VA_ARGS__)
#endif

#endif // MAPTILE_LOG_H
