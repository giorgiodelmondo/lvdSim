// SPDX-License-Identifier: GPL-3.0-or-later
#include "test_support.hpp"

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <process.hpp>
#include <thread>

#ifndef _WIN32
#include <csignal>
#endif

using namespace lvd::tools;

namespace {

// cmake is always available where these tests are built, so it serves as the child program.
ProcessResult cmake(std::vector<std::string> args, ProcessOptions o = {}) {
    std::vector<std::string> argv{"cmake"};
    argv.insert(argv.end(), args.begin(), args.end());
    o.capture = true;
    return runProcess(argv, o);
}

} // namespace

TEST_CASE("a program runs and its output is captured") {
    const auto r = cmake({"--version"});
    REQUIRE(r.started);
    REQUIRE(r.exitCode == 0);
    REQUIRE(r.output.find("cmake version") != std::string::npos);
}

TEST_CASE("the exit code is passed on") {
    const auto r = cmake({"-E", "no_such_command_xyz"});
    REQUIRE(r.started);
    REQUIRE(r.exitCode != 0);
}

TEST_CASE("a missing program is reported, not run") {
    const auto r = runProcess({"definitely_not_a_program_xyz"});
    REQUIRE_FALSE(r.started);
    REQUIRE_FALSE(r.error.empty());
    REQUIRE_FALSE(runProcess({}).started);
}

TEST_CASE("arguments with spaces and quotes arrive unchanged") {
    const auto r = cmake({"-E", "echo", "a b", "say \"hi\"", "back\\slash\\", ""});
    REQUIRE(r.exitCode == 0);
    REQUIRE(r.output.find("a b say \"hi\" back\\slash\\") != std::string::npos);
}

TEST_CASE("environment variables and PATH additions reach the child only") {
    ProcessOptions o;
    o.env = {{"LVD_TEST_VAR", "hello world"}};
    o.pathPrepend = {"/lvd/first", "/lvd/second"};
    const auto r = cmake({"-E", "environment"}, o);
    REQUIRE(r.exitCode == 0);
    REQUIRE(r.output.find("LVD_TEST_VAR=hello world") != std::string::npos);
    REQUIRE(r.output.find("/lvd/first") != std::string::npos);

    const auto again = cmake({"-E", "environment"});
    REQUIRE(again.output.find("LVD_TEST_VAR") == std::string::npos); // not leaked into later children
    REQUIRE(again.output.find("/lvd/first") == std::string::npos);
}

TEST_CASE("the working directory can be set") {
    ProcessOptions o;
    o.workingDir = ".";
    REQUIRE(cmake({"-E", "echo", "ok"}, o).exitCode == 0);
    o.workingDir = "/this/directory/does/not/exist";
    const auto r = cmake({"-E", "echo", "ok"}, o);
    REQUIRE((!r.started || r.exitCode != 0));
}

TEST_CASE("output can be followed while the program runs") {
    std::string seen;
    ProcessOptions o;
    o.onOutput = [&seen](const std::string& text) { seen += text; };
    const auto r = runProcess({"cmake", "-E", "echo", "followed"}, o);
    REQUIRE(r.exitCode == 0);
    REQUIRE(seen.find("followed") != std::string::npos);
    REQUIRE(r.output.empty());
}

TEST_CASE("the executable path is known") {
    REQUIRE_FALSE(executablePath().empty());
}

#ifndef _WIN32
TEST_CASE("Ctrl-C during a child is left to the child") {
    // The child sends SIGINT to its parent (this test), ignores it itself, and exits with 3. Without the
    // parent ignoring SIGINT while it waits, this test program would end here.
    const auto r = runProcess({"sh", "-c", "trap '' INT; kill -INT $PPID; sleep 0.2; exit 3"});
    REQUIRE(r.started);
    REQUIRE(r.exitCode == 3);
    // and the default comes back afterwards
    struct sigaction now {};
    sigaction(SIGINT, nullptr, &now);
    REQUIRE(now.sa_handler != SIG_IGN);
}
#endif

TEST_CASE("a child process writes to its file and ends with its code") {
    const TempDir d;
    ChildProcess c;
    CHECK(c.poll()); // not started: nothing to wait for
    c.kill();        // and nothing to end
    ProcessOptions o;
    o.workingDir = d.str();
    o.env = {{"LVD_TEST_VAR", "of the child"}};
    o.pathPrepend = {"/lvd/first", "/lvd/second"};
    std::string error;
    REQUIRE(c.start({"cmake", "-E", "environment"}, o, d.file("out.txt"), &error));
    CHECK(c.started());
    CHECK_FALSE(c.start({"cmake", "--version"}, o, d.file("again.txt"), &error));
    CHECK(error == "already started");
    while (!c.poll())
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    CHECK(c.poll());
    CHECK(c.exitCode() == 0);
    c.kill(); // it has ended: the code stays
    CHECK(c.exitCode() == 0);
    const std::string out = d.read("out.txt");
    CHECK(out.find("LVD_TEST_VAR=of the child") != std::string::npos);
    CHECK(out.find("/lvd/first") < out.find("/lvd/second"));
    CHECK(out.find("/lvd/second") != std::string::npos);

    ChildProcess dir;
    REQUIRE(dir.start({"cmake", "-E", "touch", "here.txt"}, o, d.file("touch.txt"), &error));
    while (!dir.poll())
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    CHECK(std::filesystem::exists(d.file("here.txt")));
}

TEST_CASE("a child process that cannot start says why") {
    const TempDir d;
    ChildProcess c;
    std::string error;
    CHECK_FALSE(c.start({}, {}, d.file("out.txt"), &error));
    CHECK(error == "empty command");
    CHECK_FALSE(c.start({"cmake"}, {}, d.file("no/such/folder/out.txt"), &error));
    CHECK(error.find("cannot write") == 0);
    CHECK_FALSE(c.start({"definitely_not_a_program_xyz"}, {}, d.file("out.txt"), &error));
    CHECK(error.find("cannot start 'definitely_not_a_program_xyz'") == 0);
    CHECK_FALSE(c.started());
}

TEST_CASE("a child process is ended by kill and with its object") {
    const TempDir d;
    std::string error;
    const auto start = std::chrono::steady_clock::now();
    {
        ChildProcess killed, left;
        REQUIRE(killed.start({"cmake", "-E", "sleep", "60"}, {}, d.file("a.txt"), &error));
        REQUIRE(left.start({"cmake", "-E", "sleep", "60"}, {}, d.file("b.txt"), &error));
        CHECK_FALSE(killed.poll());
        killed.kill();
        CHECK(killed.poll());
        CHECK(killed.exitCode() == -1);
        CHECK_FALSE(left.poll());
    }
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(30));
}

#ifndef _WIN32
TEST_CASE("a program ended by a signal gives 128 and the signal, as in a shell") {
    const TempDir d;
    const std::string p = d.program("dies", "kill -9 $$");
    ProcessOptions o;
    o.capture = true;
    const ProcessResult r = runProcess({p}, o);
    CHECK(r.started);
    CHECK(r.exitCode == 137);
    ChildProcess c;
    std::string error;
    REQUIRE(c.start({p}, {}, d.file("out.txt"), &error));
    while (!c.poll())
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    CHECK(c.exitCode() == 137);
}
#endif
