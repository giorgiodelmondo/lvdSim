// SPDX-License-Identifier: GPL-3.0-or-later
#include "libraries.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace lvd::tools {

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool endsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

/// Units for the declarations and bind directives outside of Verilog modules: the hash of the
/// file name, `$` and a number. They are not something to simulate.
bool isInternalUnit(const std::string& name) {
    constexpr std::size_t kHashLength = 40;
    return name.size() > kHashLength && name[kHashLength] == '$' &&
           std::all_of(name.begin(), name.begin() + kHashLength,
                       [](unsigned char c) { return std::isxdigit(c) != 0; });
}

LibraryInfo scan(const std::string& name, const fs::path& dir) {
    LibraryInfo info;
    info.name = name;
    info.path = dir.generic_string();

    std::map<std::string, LibraryUnit> units;
    std::error_code ec;
    for (const fs::directory_entry& e : fs::directory_iterator(dir, ec)) {
        const std::string file = e.path().filename().string();
        const std::size_t dot = file.find('.');
        if (dot == std::string::npos || dot == 0)
            continue; // _index, _NVC_LIB and other bookkeeping
        std::string rest = file.substr(dot + 1);
        if (isInternalUnit(rest))
            continue;

        bool elab = false;
        if (endsWith(rest, ".elab")) {
            elab = true;
            rest = rest.substr(0, rest.size() - 5);
        }
        std::string arch;
        const std::size_t dash = rest.find('-');
        if (dash != std::string::npos) {
            arch = rest.substr(dash + 1);
            rest = rest.substr(0, dash);
        }
        if (rest.empty())
            continue;

        LibraryUnit& u = units[lower(rest)];
        u.name = lower(rest);
        if (elab)
            u.elaborated = true;
        if (!arch.empty())
            u.architectures.push_back(lower(arch));
    }

    for (auto& [key, u] : units) {
        std::sort(u.architectures.begin(), u.architectures.end());
        u.architectures.erase(std::unique(u.architectures.begin(), u.architectures.end()),
                              u.architectures.end());
        info.units.push_back(std::move(u));
    }
    return info;
}

} // namespace

std::vector<UnitKindEntry> parseUnitList(const std::string& text) {
    std::vector<UnitKindEntry> out;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back())) != 0)
            line.pop_back();
        // "WORK.TB-A                       : Architecture"
        const std::size_t colon = line.rfind(" : ");
        const std::size_t dot = line.find('.');
        const std::size_t end = line.find(' ');
        if (colon == std::string::npos || dot == std::string::npos || dot == 0 || end < dot || line[0] == '*')
            continue;
        const std::string name = line.substr(dot + 1, end - dot - 1);
        if (!isInternalUnit(name))
            out.push_back({lower(name), line.substr(colon + 3)});
    }
    return out;
}

std::vector<LibraryInfo> scanLibraries(const Context& ctx, const std::string& root) {
    std::vector<std::pair<std::string, fs::path>> found;

    for (const auto& [name, path] : ctx.libs.entries()) {
        std::error_code ec;
        if (fs::is_directory(path, ec))
            found.emplace_back(name, path);
    }

    std::error_code ec;
    for (const fs::directory_entry& e : fs::directory_iterator(root.empty() ? "." : root, ec)) {
        std::error_code e2;
        if (e.is_directory(e2) && fs::exists(e.path() / "_NVC_LIB", e2))
            found.emplace_back(e.path().filename().string(), e.path());
    }

    std::vector<LibraryInfo> result;
    std::set<std::string> seenPaths, seenNames;
    for (const auto& [name, path] : found) {
        std::error_code e3;
        const std::string canonical = fs::weakly_canonical(path, e3).generic_string();
        if (!seenPaths.insert(canonical).second || !seenNames.insert(lower(name)).second)
            continue;
        result.push_back(scan(name, path));
    }
    std::sort(result.begin(), result.end(),
              [](const LibraryInfo& a, const LibraryInfo& b) { return lower(a.name) < lower(b.name); });
    return result;
}

std::vector<FolderLibrary> librariesInFolder(const std::string& folder) {
    std::vector<FolderLibrary> result;
    std::error_code ec;
    for (const fs::directory_entry& e : fs::directory_iterator(folder, ec)) {
        std::error_code e2;
        if (e.is_directory(e2) && fs::exists(e.path() / "_NVC_LIB", e2))
            result.push_back({e.path().filename().string(), e.path().generic_string()});
    }
    std::sort(result.begin(), result.end(),
              [](const FolderLibrary& a, const FolderLibrary& b) { return lower(a.name) < lower(b.name); });
    return result;
}

std::vector<std::string> searchPathArgs(const std::vector<std::string>& folders, const std::vector<std::string>& skip,
                                        std::vector<FolderLibrary>* libraries) {
    std::set<std::string> taken;
    for (const std::string& s : skip)
        taken.insert(lower(s));
    std::vector<std::string> args;
    for (const std::string& folder : folders) {
        for (const FolderLibrary& l : librariesInFolder(folder)) {
            if (!taken.insert(lower(l.name)).second)
                continue;
            args.push_back("-L");
            args.push_back(l.name);
            if (libraries)
                libraries->push_back(l);
        }
    }
    return args;
}

namespace {

/// Another program works with the file: on Windows it could not be deleted, elsewhere nvc holds its lock.
bool inUse(const fs::path& file) {
#ifdef _WIN32
    const HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_SHARING_VIOLATION;
    CloseHandle(h);
    return false;
#else
    const int fd = open(file.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    const bool locked = flock(fd, LOCK_EX | LOCK_NB) != 0;
    close(fd);
    return locked;
#endif
}

} // namespace

std::string deleteLibrary(const std::string& path) {
    const fs::path dir(path);
    const std::string refused = "'" + path + "' is not deleted: ";
    std::error_code ec;
    if (fs::is_symlink(fs::symlink_status(dir, ec)) || !fs::is_directory(dir, ec))
        return refused + "not a directory";
    const fs::path marker = dir / "_NVC_LIB";
    if (!fs::is_regular_file(marker, ec))
        return refused + "it is not an nvc library (there is no _NVC_LIB file in it)";

    std::vector<fs::path> files;
    fs::directory_iterator it(dir, ec);
    if (ec)
        return refused + ec.message();
    for (const fs::directory_entry& e : it) {
        if (e.path() == marker)
            continue;
        // Units and the index are all in nvc's own file format, which starts with these four letters.
        char magic[4] = {};
        std::error_code e2;
        const bool regular = !e.is_symlink(e2) && e.is_regular_file(e2);
        if (regular)
            std::ifstream(e.path(), std::ios::binary).read(magic, sizeof magic);
        if (!regular || std::string(magic, sizeof magic) != "FBUF")
            return refused + "'" + e.path().filename().string() + "' in it does not belong to an nvc library";
        files.push_back(e.path());
    }
    // nvc keeps the marker open as long as it uses the library. Look before the first unit is gone.
    files.push_back(marker);
    for (const fs::path& f : files)
        if (inUse(f))
            return refused + "another program is using '" + f.filename().string() + "'";
    // The marker is last, so that what is left after a failure is still recognised
    files.push_back(dir);
    for (const fs::path& f : files) {
        fs::remove(f, ec);
        if (ec)
            return "cannot delete '" + f.generic_string() + "': " + ec.message();
    }
    return {};
}

} // namespace lvd::tools
