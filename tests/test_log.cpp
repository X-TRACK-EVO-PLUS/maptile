#include "log_capture.h"
#include "maptile/log.h"
#include "test_common.h"
#include <cstring>
#include <string>
using namespace MapTile;

TEST_CASE("log: nothing is written while there is no handler, and the default level is warn")
{
    setLogHandler(nullptr, nullptr);
    logWrite(LogLevel::Error, "nobody listens %d", 1); /* must not crash */
    CHECK(logLevel() == LogLevel::Warn);
}

TEST_CASE("log: a message goes to the handler with its level and the user pointer, formatted")
{
    struct Seen {
        LogLevel level = LogLevel::None;
        std::string text;
        int calls = 0;
    } seen;

    setLogHandler(
        [](LogLevel level, const char* message, void* user) {
            Seen* s = static_cast<Seen*>(user);
            s->level = level;
            s->text = message;
            s->calls++;
        },
        &seen);
    setLogLevel(LogLevel::Debug);
    MAPTILE_LOGW("tile %d/%d: %s", 3, 4, "late");
    CHECK(seen.calls == 1);
    CHECK(seen.level == LogLevel::Warn);
    CHECK(seen.text == "tile 3/4: late");
    setLogHandler(nullptr, nullptr);
    setLogLevel(LogLevel::Warn);
}

TEST_CASE("log: the level lets pass the messages of this level and the worse ones")
{
    LogCapture cap(LogLevel::Warn);
    MAPTILE_LOGE("e");
    MAPTILE_LOGW("w");
    MAPTILE_LOGI("i");
    MAPTILE_LOGD("d");
    CHECK(cap.count() == 2);
    CHECK(cap.count(LogLevel::Error, "e") == 1);
    CHECK(cap.count(LogLevel::Warn, "w") == 1);
    cap.clear();
    setLogLevel(LogLevel::None);
    MAPTILE_LOGE("e");
    CHECK(cap.count() == 0);
    setLogLevel(LogLevel::Debug);
    MAPTILE_LOGI("i");
    MAPTILE_LOGD("d");
    CHECK(cap.count() == 2);
    cap.clear();
    logWrite(LogLevel::None, "a message of no level is not a message");
    CHECK(cap.count() == 0);
}

TEST_CASE("log: a message longer than the buffer is cut, and ends")
{
    LogCapture cap;
    const std::string longText(MAPTILE_LOG_BUFFER * 3, 'x');
    MAPTILE_LOGE("%s", longText.c_str());
    REQUIRE(cap.count() == 1);
    CHECK(cap.lines()[0].text.size() == (size_t)MAPTILE_LOG_BUFFER - 1);
    CHECK(cap.lines()[0].text.find_first_not_of('x') == std::string::npos);
}

TEST_CASE("log: the names of the levels")
{
    CHECK(std::strcmp(logLevelName(LogLevel::Error), "error") == 0);
    CHECK(std::strcmp(logLevelName(LogLevel::Warn), "warn") == 0);
    CHECK(std::strcmp(logLevelName(LogLevel::Info), "info") == 0);
    CHECK(std::strcmp(logLevelName(LogLevel::Debug), "debug") == 0);
    CHECK(std::strcmp(logLevelName(LogLevel::None), "none") == 0);
}
