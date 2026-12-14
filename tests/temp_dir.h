#ifndef TEST_TEMP_DIR_H
#define TEST_TEMP_DIR_H
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

/* A directory of its own under the temporary directory of the system, and everything in it gone when the object is */
class TempDir {
public:
    TempDir()
    {
        const char* base = std::getenv("TMPDIR");
        const std::string pattern = std::string(base && *base ? base : "/tmp") + "/maptile-test-XXXXXX";
        std::vector<char> name(pattern.begin(), pattern.end());
        name.push_back('\0');
        if (mkdtemp(name.data()))
            _path = name.data();
    }

    ~TempDir()
    {
        if (!_path.empty())
            removeAll(_path);
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    bool ok() const { return !_path.empty(); }

    const std::string& path() const { return _path; }

    /* The path of `relative` in the directory */
    std::string at(const std::string& relative) const { return _path + "/" + relative; }

    /* Writes a file, and the directories on the way to it; false if it could not */
    bool write(const std::string& relative, const void* data, size_t size) const
    {
        const std::string full = at(relative);
        for (size_t slash = _path.size() + 1; (slash = full.find('/', slash)) != std::string::npos; slash++)
            mkdir(full.substr(0, slash).c_str(), 0755);
        FILE* f = std::fopen(full.c_str(), "wb");
        if (!f)
            return false;
        const bool wrote = size == 0 || std::fwrite(data, 1, size, f) == size;
        return std::fclose(f) == 0 && wrote;
    }

    bool write(const std::string& relative, const std::string& text) const { return write(relative, text.data(), text.size()); }

private:
    static void removeAll(const std::string& path)
    {
        struct stat st;
        if (lstat(path.c_str(), &st) != 0)
            return;
        if (S_ISDIR(st.st_mode)) {
            if (DIR* d = opendir(path.c_str())) {
                while (const dirent* e = readdir(d)) {
                    const std::string name = e->d_name;
                    if (name != "." && name != "..")
                        removeAll(path + "/" + name);
                }
                closedir(d);
            }
            rmdir(path.c_str());
        } else {
            unlink(path.c_str());
        }
    }

    std::string _path;
};

#endif // TEST_TEMP_DIR_H
