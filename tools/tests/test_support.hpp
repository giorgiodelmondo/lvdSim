// SPDX-License-Identifier: GPL-3.0-or-later
// A temporary folder and environment variables that go with the test that made them.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <process.hpp>
#include <sstream>
#include <string>

struct TempDir {
    std::filesystem::path path;

    TempDir() {
        static std::atomic<int> count{0};
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path() /
               ("lvd_test_" + std::to_string(stamp) + "_" + std::to_string(++count));
        std::filesystem::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    std::string str() const { return path.generic_string(); }
    std::string file(const std::string& name) const { return (path / name).generic_string(); }
    std::string write(const std::string& name, const std::string& text) const {
        const std::filesystem::path p = path / name;
        std::filesystem::create_directories(p.parent_path());
        std::ofstream(p, std::ios::binary | std::ios::trunc) << text;
        return p.generic_string();
    }
    std::string read(const std::string& name) const {
        std::ifstream in(path / name, std::ios::binary);
        std::ostringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }
    /// A program that runs `script` (sh); only where there is a /bin/sh.
    std::string program(const std::string& name, const std::string& script) const {
        const std::string p = write(name, "#!/bin/sh\n" + script + "\n");
        std::filesystem::permissions(p, std::filesystem::perms::owner_all);
        return p;
    }
};

/// Sets an environment variable (empty: unset) until the end of the scope.
class ScopedEnv {
public:
    ScopedEnv(const char* name, const std::string& value)
        : name_(name)
        , old_(lvd::tools::environmentValue(name)) {
        put(value);
    }
    ~ScopedEnv() { put(old_); }
    ScopedEnv(const ScopedEnv&) = delete;
    ScopedEnv& operator=(const ScopedEnv&) = delete;

private:
    void put(const std::string& value) {
#ifdef _WIN32
        _putenv_s(name_.c_str(), value.c_str());
#else
        if (value.empty())
            unsetenv(name_.c_str());
        else
            setenv(name_.c_str(), value.c_str(), 1);
#endif
    }
    std::string name_, old_;
};
