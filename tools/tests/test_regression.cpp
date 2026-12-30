// SPDX-License-Identifier: GPL-3.0-or-later
#include "project.hpp"
#include "regression.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>

using namespace lvd::tools;
using namespace lvd::tools::regress;

namespace {

proj::Project sample() {
    return proj::parseProject(R"([project]
name = demo
vhdl = 2008
timeout = 50
[library base]
file = pkg.vhd
[library work]
file = tb.vhd
[test plain]
top = tb
generic = N=3
generic = /tb/u1/W=8
generic = TITLE="say ""hi"" x"
generic = MASK=16#FF#
plusarg = +fast
stop_time = 1 ms
wave = on
[test scripted]
top = work.tb
commands = run -all
plusarg = +n=1
plusarg = "+t=a b"
seeds = 7 9
seed_generic = SEED
coverage = on
timeout = 5
expect = PASS(ED)?
)")
        .project;
}

PlanOptions options() {
    PlanOptions o;
    o.projectDir = "/p";
    o.nvcGlobalArgs = {"-L", "/nvc/lib"};
    o.compatTcl = "/x/lvdcompat.tcl";
    o.libraries = {{"base", "/p/libs/base"}, {"work", "/p/libs/work"}, {"unisim", "/v/unisim"}};
    return o;
}

bool contains(const std::vector<std::string>& v, const std::string& s) {
    return std::find(v.begin(), v.end(), s) != v.end();
}

std::ptrdiff_t indexOf(const std::vector<std::string>& v, const std::string& s) {
    return std::find(v.begin(), v.end(), s) - v.begin();
}

} // namespace

TEST_CASE("regression plan: one job per seed with nvc arguments", "[regress]") {
    const PlanResult r = planJobs(sample(), options());
    REQUIRE(r.ok());
    REQUIRE(r.jobs.size() == 3);
    const Job& plain = r.jobs[0];
    CHECK(plain.id == "plain");
    CHECK(plain.dir == "/p/lvdsim_regression/plain");
    CHECK(plain.logFile == "/p/lvdsim_regression/plain/run.log");
    CHECK(plain.waveFile == "/p/lvdsim_regression/plain/wave.fst");
    CHECK(plain.coverFile.empty());
    CHECK(plain.timeoutSec == 50);
    const auto& a = plain.nvcArgs;
    CHECK(a[0] == "-L");
    CHECK(contains(a, "--std=08"));
    CHECK(contains(a, "--work=work:/p/libs/work"));
    CHECK(contains(a, "--map=base:/p/libs/base"));
    CHECK(contains(a, "--map=unisim:/v/unisim"));
    CHECK(contains(a, "--jit"));
    CHECK(contains(a, "--no-save"));
    CHECK(contains(a, "-gN=3"));
    CHECK(contains(a, "-gu1.W=8"));
    CHECK(contains(a, "-gTITLE=say \"hi\" x")); // values as vsim -g reads them
    CHECK(contains(a, "-gMASK=255"));
    CHECK(contains(a, "--stop-time=1ms"));
    CHECK(contains(a, "--wave=/p/lvdsim_regression/plain/wave.fst"));
    CHECK(indexOf(a, "-e") < indexOf(a, "tb"));
    CHECK(indexOf(a, "tb") < indexOf(a, "-r"));
    CHECK(indexOf(a, "-r") < indexOf(a, "+fast")); // plus arguments of a plain run follow -r

    const Job& s7 = r.jobs[1];
    CHECK(s7.id == "scripted@7");
    CHECK(s7.seed == 7u);
    CHECK(s7.dir == "/p/lvdsim_regression/scripted_s7");
    CHECK(s7.coverFile == "/p/lvdsim_regression/scripted_s7/coverage.ncdb");
    CHECK(s7.waveFile.empty());
    CHECK(s7.timeoutSec == 5);
    REQUIRE(s7.files.size() == 2); // as for vsim -c -do: the commands, and the script that runs them with do
    CHECK(s7.files[0].path == "/p/lvdsim_regression/scripted_s7/lvdsim_vsim_cmds.do");
    CHECK(s7.files[0].contents == "run -all\n");
    CHECK(s7.files[1].contents.find("do {" + s7.files[0].path + "}\n") != std::string::npos);
    CHECK(contains(s7.nvcArgs, "--seed=7"));
    CHECK(contains(s7.nvcArgs, "-gSEED=7"));
    CHECK(contains(s7.nvcArgs, "--cover-file=/p/lvdsim_regression/scripted_s7/coverage.ncdb"));
    CHECK(indexOf(s7.nvcArgs, "--do") < indexOf(s7.nvcArgs, "/x/lvdcompat.tcl"));
    CHECK(indexOf(s7.nvcArgs, "/x/lvdcompat.tcl") < indexOf(s7.nvcArgs, s7.files[1].path));
    CHECK(indexOf(s7.nvcArgs, s7.files[1].path) < indexOf(s7.nvcArgs, "+n=1")); // plus arguments come last
    CHECK(indexOf(s7.nvcArgs, "+n=1") + 1 == indexOf(s7.nvcArgs, "+t=a b"));
    CHECK(s7.nvcArgs.back() == "+t=a b");
    CHECK(r.jobs[2].id == "scripted@9");
}

TEST_CASE("regression plan: selection, overrides and errors", "[regress]") {
    PlanOptions o = options();
    o.only = {"scripted@9"};
    o.wave = true;
    o.coverage = false;
    o.timeoutSec = 3;
    o.outDir = "/out";
    PlanResult r = planJobs(sample(), o);
    REQUIRE(r.jobs.size() == 1);
    CHECK(r.jobs[0].waveFile == "/out/scripted_s9/wave.fst");
    CHECK(r.jobs[0].coverFile.empty());
    CHECK(r.jobs[0].timeoutSec == 3);

    o.only = {"nope"};
    CHECK_FALSE(planJobs(sample(), o).ok());

    proj::Project p = sample();
    p.tests[0].top = "lost.tb";
    CHECK_FALSE(planJobs(p, options()).ok());
    p.tests[0].top = "work.tb base.other";
    CHECK_FALSE(planJobs(p, options()).ok());
}

TEST_CASE("regression verdict", "[regress]") {
    Job j;
    j.timeoutSec = 9;
    CHECK(evaluate(j, true, false, 0, "** Note: 0ms+0: hello\n", 1).status == Status::Passed);
    Outcome o = evaluate(j, true, false, 0, "** Error: 10ns+0: bad\n   Process :tb at tb.vhd:3\n", 1);
    CHECK(o.status == Status::Failed);
    CHECK(o.message == "1 error");
    CHECK(o.firstProblem == "10ns+0: bad");
    CHECK(evaluate(j, true, false, 1, "", 1).message == "exit code 1");
    CHECK(evaluate(j, true, false, 0, "** Failure: x\n** Failure: y\n", 1).message == "2 failures");
    CHECK(evaluate(j, true, true, -1, "", 9).status == Status::TimedOut);
    CHECK(evaluate(j, true, true, -1, "", 9).message == "timed out after 9 s");
    CHECK(evaluate(j, false, false, -1, "", 0, "cannot start 'nvc'").status == Status::NotStarted);
    j.expect = "TEST (PASSED|OK)";
    CHECK(evaluate(j, true, false, 0, "** Note: TEST OK\n", 1).status == Status::Passed);
    CHECK(evaluate(j, true, false, 0, "nothing\n", 1).message == "expected output not found");
    j.expect = "(";
    CHECK(evaluate(j, true, false, 0, "x", 1).message == "invalid expect pattern");
}

TEST_CASE("A stop in a batch run ends it without failing", "[regress]") {
    // VHDL std.env.stop and Verilog $stop both end a batch run with a note and exit code 0; in a --do script
    // the shell also prints the stop line and a prompt (no input, so it goes on). The verdict is the usual
    // one: errors, failures, the exit code and the expected output decide, the stop itself does not.
    Job j;
    j.timeoutSec = 9;
    const std::string vhdl = "** Note: 10fs+1: STOP called\n   Procedure STOP [] at env-body.vhd:32\n"
                             "   Process :vstop3:_p0 at vstop3.vhd:8\n";
    const std::string verilog =
        "** Note: 10fs+0: $stop called\n   Initial procedure 'initial#4#2' at vstop2.v:6\n"
        "$stop in /initial#4#2 at vstop2.v:6\n% ";
    CHECK(evaluate(j, true, false, 0, vhdl, 1).status == Status::Passed);
    CHECK(evaluate(j, true, false, 0, verilog, 1).status == Status::Passed);
    CHECK(evaluate(j, true, false, 0, verilog, 1).firstProblem.empty());
    CHECK(evaluate(j, true, false, 0, "** Error: 5fs+0: bad\n" + verilog, 1).status == Status::Failed);
    CHECK(evaluate(j, true, false, 3, "** Note: 10fs+1: STOP called with status 3\n", 1).message ==
          "exit code 3");
}

TEST_CASE("JUnit XML and results file", "[regress]") {
    std::vector<Job> jobs(4);
    jobs[0].id = jobs[0].test = "ok";
    jobs[1].id = "bad@1";
    jobs[1].test = "bad";
    jobs[2].id = jobs[2].test = "slow";
    jobs[3].id = jobs[3].test = "never";
    std::vector<Outcome> out(4);
    out[0].status = Status::Passed;
    out[0].message = "passed";
    out[0].seconds = 0.5;
    out[1].status = Status::Failed;
    out[1].message = "1 error";
    out[1].firstProblem = "a < b & \"c\"";
    out[2].status = Status::TimedOut;
    out[2].message = "timed out after 2 s";
    out[3].status = Status::NotStarted;
    out[3].message = "cannot start";
    const std::string x = junitXml("demo", jobs, out, "2026-01-01T00:00:00");
    CHECK(x.find("<testsuites name=\"demo\" tests=\"4\" failures=\"1\" errors=\"2\" skipped=\"0\"") !=
          std::string::npos);
    CHECK(x.find("timestamp=\"2026-01-01T00:00:00\"") != std::string::npos);
    CHECK(x.find("<testcase name=\"ok\" classname=\"demo.ok\" time=\"0.500\"/>") != std::string::npos);
    CHECK(x.find("message=\"1 error: a &lt; b &amp; &quot;c&quot;\"") != std::string::npos);
    CHECK(x.find("<error type=\"timeout\"") != std::string::npos);
    CHECK(x.find("<error type=\"not-started\"") != std::string::npos);

    const std::string res = writeResults(jobs, out);
    CHECK(failedIds(res) == std::vector<std::string>{"bad@1", "slow", "never"});
}

TEST_CASE("regression plan: folders of runs never meet", "[regress]") {
    const proj::Project p = proj::parseProject("[library work]\n[test t]\ntop = tb\nseeds = 1\n"
                                               "[test t_s1]\ntop = tb\n[test T_S1]\ntop = tb\n")
                                .project;
    PlanOptions o = options();
    PlanResult r = planJobs(p, o);
    REQUIRE(r.jobs.size() == 3);
    CHECK(r.jobs[0].dir == "/p/lvdsim_regression/t_s1");
    CHECK(r.jobs[1].dir == "/p/lvdsim_regression/t_s1_2");
    CHECK(r.jobs[2].dir == "/p/lvdsim_regression/T_S1_3");
    o.only = {"T_S1"}; // the same folder when it runs alone
    r = planJobs(p, o);
    REQUIRE(r.jobs.size() == 1);
    CHECK(r.jobs[0].dir == "/p/lvdsim_regression/T_S1_3");
}

TEST_CASE("regression plan: odd names, no top level, no project folder", "[regress]") {
    proj::Project p = sample();
    p.tests.resize(1);
    p.tests[0].name = "a b/c";
    PlanOptions o = options();
    o.projectDir.clear();
    PlanResult r = planJobs(p, o);
    REQUIRE(r.jobs.size() == 1);
    CHECK(r.jobs[0].dir == "lvdsim_regression/a_b_c");
    p.tests[0].top = " ";
    r = planJobs(p, o);
    REQUIRE(r.errors.size() == 1);
    CHECK(r.errors[0] == "test 'a b/c' has no top level");
}

TEST_CASE("regression: names and end of every status", "[regress]") {
    const std::pair<Status, const char*> all[] = {
        {Status::Pending, "pending"},    {Status::Running, "running"},  {Status::Passed, "passed"},
        {Status::Failed, "failed"},      {Status::TimedOut, "timeout"}, {Status::NotStarted, "error"},
        {Status::Cancelled, "cancelled"}};
    for (const auto& [s, name] : all) {
        CHECK(std::string(statusName(s)) == name);
        CHECK(isDone(s) == (s != Status::Pending && s != Status::Running));
    }
    const Outcome o = evaluate({}, true, false, 2, "** Fatal: gone\n", 1);
    CHECK(o.message == "exit code 2, 1 fatal");
    CHECK(o.firstProblem == "gone");
}

TEST_CASE("JUnit XML: escapes, skipped runs and the end of a long log", "[regress]") {
    const TempDir d;
    std::string log;
    for (int i = 1; i <= 300; ++i)
        log += "line " + std::to_string(i) + "\n";
    std::vector<Job> jobs(3);
    jobs[0].id = jobs[0].test = "a>'b'\x01";
    jobs[0].logFile = d.write("run.log", log);
    jobs[1].id = "stopped";
    jobs[2].id = "waiting";
    std::vector<Outcome> out(3);
    out[0].status = Status::Failed;
    out[0].message = "exit code 1";
    out[0].firstProblem = "x < \"y\"";
    out[1].status = Status::Cancelled;
    const std::string x = junitXml("", jobs, out);
    CHECK(x.find("<testsuites name=\"lvdsim\" tests=\"3\" failures=\"1\" errors=\"0\" skipped=\"2\"") !=
          std::string::npos);
    CHECK(x.find("name=\"a&gt;&apos;b&apos; \"") != std::string::npos);
    CHECK(x.find("message=\"exit code 1: x &lt; &quot;y&quot;\"") != std::string::npos);
    CHECK(x.find("<skipped message=\"cancelled\"/>") != std::string::npos);
    CHECK(x.find("<skipped message=\"pending\"/>") != std::string::npos);
    CHECK(x.find("line 300\n</system-out>") != std::string::npos);
    CHECK(x.find("line 101\n") != std::string::npos);
    CHECK(x.find("line 100\n") == std::string::npos); // the last 200 lines
    CHECK(x.find("timestamp") == std::string::npos);

    CHECK(failedIds("no tab here\na\tfailed\nb\tpassed\t1\tpassed\nc\terror\t0\tx") ==
          std::vector<std::string>{"a", "c"});
}

namespace {

/// Runs of cmake in the place of nvc.
Job cmakeJob(const TempDir& d, const std::string& id, std::vector<std::string> args) {
    Job j;
    j.id = j.test = id;
    j.dir = d.file(id);
    j.logFile = j.dir + "/run.log";
    j.nvcArgs = std::move(args);
    return j;
}

} // namespace

TEST_CASE("regression runner: results of several runs, one at a time", "[regress]") {
    const TempDir d;
    std::vector<Job> jobs = {cmakeJob(d, "good", {"-E", "echo", "PASSED here"}),
                             cmakeJob(d, "bad", {"-E", "no_such_command_xyz"}),
                             cmakeJob(d, "env", {"-E", "environment"})};
    jobs[0].expect = "PASS(ED)? h";
    jobs[2].files.push_back({d.file("env/start.do"), "run -all\n"});
    d.write("env/wave.fst", "of the last run");
    jobs[2].waveFile = d.file("env/wave.fst");
    RunnerConfig c;
    c.nvc = "cmake";
    c.jobs = 0; // taken as one
    c.process.env.emplace_back("NVC_MAX_THREADS", "3");
    Runner r(jobs, c);
    int most = 0;
    std::vector<int> ended;
    r.onStarted = [&](int) { most = std::max(most, r.running()); };
    r.onFinished = [&](int i) { ended.push_back(i); };
    r.runToEnd(1);
    CHECK(r.finished());
    CHECK(most == 1);
    CHECK(ended == std::vector<int>{0, 1, 2});
    CHECK(r.outcomes()[0].status == Status::Passed);
    CHECK(r.outcomes()[1].status == Status::Failed);
    CHECK(r.outcomes()[2].status == Status::Passed);
    CHECK(d.read("env/start.do") == "run -all\n");
    CHECK_FALSE(std::filesystem::exists(d.file("env/wave.fst"))); // not taken for one of this run
    const std::string env = readLog(jobs[2].logFile);
    CHECK(env.find("NVC_MAX_THREADS=3") != std::string::npos); // the caller's value stays
    CHECK(env.find("TMPDIR=" + jobs[2].dir) != std::string::npos);
}

TEST_CASE("regression runner: a program that is not there", "[regress]") {
    const TempDir d;
    RunnerConfig c;
    c.nvc = "definitely_not_a_program_xyz";
    Runner r({cmakeJob(d, "one", {}), cmakeJob(d, "two", {})}, c);
    int ended = 0;
    r.onFinished = [&](int) { ++ended; };
    r.runToEnd(1);
    CHECK(ended == 2);
    for (const Outcome& o : r.outcomes()) {
        CHECK(o.status == Status::NotStarted);
        CHECK(o.message.find("cannot start 'definitely_not_a_program_xyz'") != std::string::npos);
    }
}

TEST_CASE("regression runner: cancel ends the running and the waiting runs", "[regress]") {
    const TempDir d;
    RunnerConfig c;
    c.nvc = "cmake";
    c.jobs = 2;
    const std::vector<std::string> sleep = {"-E", "sleep", "60"};
    Runner r({cmakeJob(d, "a", sleep), cmakeJob(d, "b", sleep), cmakeJob(d, "c", sleep)}, c);
    std::vector<int> ended;
    r.onFinished = [&](int i) { ended.push_back(i); };
    r.step();
    CHECK(r.running() == 2);
    CHECK_FALSE(r.finished());
    r.cancel();
    CHECK(r.finished());
    CHECK(r.running() == 0);
    CHECK(ended == std::vector<int>{0, 1});
    for (const Outcome& o : r.outcomes())
        CHECK(o.status == Status::Cancelled);
}

TEST_CASE("regression runner: a run past its time is ended", "[regress]") {
    const TempDir d;
    RunnerConfig c;
    c.nvc = "cmake";
    Job j = cmakeJob(d, "slow", {"-E", "sleep", "60"});
    j.timeoutSec = 0;
    Runner r({j}, c);
    r.runToEnd(5);
    CHECK(r.outcomes()[0].status == Status::TimedOut);
}
