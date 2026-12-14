#ifndef TEST_LOG_CAPTURE_H
#define TEST_LOG_CAPTURE_H
#include "maptile/log.h"
#include <string>
#include <vector>

/* Takes the messages of the library while it lives (all levels), and puts back the state it found when it ends */
class LogCapture {
public:
    struct Line {
        MapTile::LogLevel level;
        std::string text;
    };

    LogCapture(MapTile::LogLevel level = MapTile::LogLevel::Debug)
        : _oldLevel(MapTile::logLevel())
    {
        MapTile::setLogHandler(&LogCapture::take, this);
        MapTile::setLogLevel(level);
    }

    ~LogCapture()
    {
        MapTile::setLogHandler(nullptr, nullptr);
        MapTile::setLogLevel(_oldLevel);
    }

    LogCapture(const LogCapture&) = delete;
    LogCapture& operator=(const LogCapture&) = delete;

    const std::vector<Line>& lines() const { return _lines; }

    /* The number of messages of this level that have `needle` in them (an empty needle: all of them) */
    int count(MapTile::LogLevel level, const char* needle = "") const
    {
        int n = 0;
        for (const Line& l : _lines)
            if (l.level == level && l.text.find(needle) != std::string::npos)
                n++;
        return n;
    }

    int count() const { return (int)_lines.size(); }

    void clear() { _lines.clear(); }

private:
    static void take(MapTile::LogLevel level, const char* message, void* self)
    {
        static_cast<LogCapture*>(self)->_lines.push_back({ level, message });
    }

    MapTile::LogLevel _oldLevel;
    std::vector<Line> _lines;
};
#endif // TEST_LOG_CAPTURE_H
