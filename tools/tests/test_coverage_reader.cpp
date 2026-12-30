// SPDX-License-Identifier: GPL-3.0-or-later
// The readers behind parseExportXml and parseExportJson: escapes, damaged documents, and the queries on odd
// databases. The documents are small and written here; test_coverage.cpp reads real output of nvc.
#include <catch2/catch_test_macros.hpp>
#include <coverage.hpp>

using namespace lvd::tools::cov;

namespace {

std::string xmlError(const std::string& text) {
    const ParseResult r = parseExportXml(text);
    return r.ok() ? std::string("(no error)") : r.error;
}

std::string jsonError(const std::string& text) {
    const ParseResult r = parseExportJson(text);
    return r.ok() ? std::string("(no error)") : r.error;
}

bool has(const std::string& text, const char* part) {
    INFO(text);
    return text.find(part) != std::string::npos;
}

/// The name of the library scope whose name attribute holds `raw`.
std::string xmlName(const std::string& raw) {
    const ParseResult r = parseExportXml("<scope name=\"" + raw + "\"></scope>");
    REQUIRE(r.ok());
    return r.db.library;
}

/// An export with one scope; `name` and `extra` are JSON text.
std::string jsonDoc(const std::string& name, const std::string& extra = {}) {
    return "{\"v\":1," + extra + "\"files\":[],\"scopes\":[{\"name\":" + name +
           ",\"parent\":-1}],\"bins\":[]}";
}

std::string jsonName(const std::string& raw) {
    const ParseResult r = parseExportJson(jsonDoc("\"" + raw + "\""));
    INFO(r.error);
    REQUIRE(r.ok());
    return r.db.library;
}

} // namespace

TEST_CASE("coverage xml: entities in names") {
    CHECK(xmlName("a&lt;b&gt;c&amp;d&quot;e&apos;f") == "a<b>c&d\"e'f");
    CHECK(xmlName("&#65;&#x42;&#X43;") == "ABC");
    // nvc does not escape names: what is no entity stays as it is
    CHECK(xmlName("a & b") == "a & b");
    CHECK(xmlName("a&nbsp;b") == "a&nbsp;b");
    CHECK(xmlName("a&#0;&#x80;&#12z;&#;b") == "a&#0;&#x80;&#12z;&#;b");
    CHECK(xmlName("x&thisisfartoolong;y") == "x&thisisfartoolong;y");
}

TEST_CASE("coverage xml: a damaged document names the problem and the place") {
    CHECK(has(xmlError("<scope name=\"W\"><!-- never closed"), "unterminated comment at offset 16"));
    CHECK(has(xmlError("<?xml version='1.0'"), "unterminated declaration at offset 0"));
    CHECK(has(xmlError("<scope name=\"W\"></scope <"), "bad closing tag"));
    CHECK(has(xmlError("<scope name=\"W\">< statement/>"), "bad tag"));
    CHECK(has(xmlError("<scope name=\"W\""), "unterminated tag"));
    CHECK(has(xmlError("<scope =\"W\">"), "bad attribute"));
    CHECK(has(xmlError("<scope name>"), "attribute without value"));
    CHECK(has(xmlError("<scope name=W>"), "attribute value without quotes"));
    CHECK(has(xmlError("<scope name=\"W>"), "unterminated attribute value"));
    CHECK(has(xmlError("</scope>"), "unbalanced </scope>"));
    CHECK(has(xmlError("<scope name=\"A\"/><scope name=\"B\"/>"), "content after the top-level scope"));
    CHECK(has(xmlError(""), "no <scope> element"));
}

TEST_CASE("coverage xml: comments, declarations and unknown elements are skipped") {
    const ParseResult r = parseExportXml("<?xml version='1.0'?><!DOCTYPE x><!-- a > b -->\n"
                                         "<scope name = 'WORK'><note text=\"x\"/>"
                                         "<scope name=\"T\" block_name=\"T-A\" line=\"7\">"
                                         "<statement hier=\"WORK.T.S1\" data=\"3\"/></scope></scope>");
    INFO(r.error);
    REQUIRE(r.ok());
    REQUIRE(r.db.bins.size() == 1);
    CHECK(r.db.bins[0].label == "S1");
    CHECK(r.db.bins[0].hits == 3);
    CHECK(r.db.bins[0].line == 7);
}

TEST_CASE("coverage xml: an empty library is a database without bins") {
    const ParseResult r = parseExportXml("<scope name=\"WORK\"/>");
    REQUIRE(r.ok());
    CHECK(r.db.library == "WORK");
    CHECK(r.db.empty());
    CHECK(r.db.topInstances().empty());
    CHECK(r.db.totals().overall() < 0);
}

TEST_CASE("coverage export: a bin outside the path of its scope keeps its bin name") {
    const ParseResult x =
        parseExportXml("<scope name=\"WORK\"><branch hier=\"OTHER.P0.BIN_TRUE\" data=\"1\"/>"
                       "<branch hier=\"OTHER.P1\" data=\"1\"/></scope>");
    REQUIRE(x.ok());
    REQUIRE(x.db.bins.size() == 2);
    CHECK(x.db.bins[0].label == "BIN_TRUE");
    CHECK(x.db.bins[1].label.empty());

    const ParseResult j =
        parseExportJson("{\"v\":1,\"files\":[],\"scopes\":[{\"name\":\"WORK\",\"parent\":-1}],\"bins\":["
                        "{\"kind\":\"branch\",\"scope\":0,\"hier\":\"OTHER.P0.BIN_TRUE\",\"hits\":1},"
                        "{\"kind\":\"branch\",\"scope\":0,\"hier\":\"OTHER.P1\",\"hits\":1}]}");
    INFO(j.error);
    REQUIRE(j.ok());
    REQUIRE(j.db.bins.size() == 2);
    CHECK(j.db.bins[0].label == "BIN_TRUE");
    CHECK(j.db.bins[1].label.empty());
}

TEST_CASE("coverage: queries with a scope that does not exist give nothing") {
    const ParseResult r =
        parseExportXml("<scope name=\"WORK\"><scope name=\"T\" block_name=\"T-A\" file=\"t.vhd\" line=\"2\">"
                       "<scope name=\"G(1)\"><scope name=\"U\" block_name=\"U-A\">"
                       "<statement hier=\"WORK.T.G(1).U.S\" data=\"0\"/></scope></scope></scope></scope>");
    REQUIRE(r.ok());
    const Database& db = r.db;
    for (const int bad : {-1, 99}) {
        CHECK(db.childInstances(bad).empty());
        CHECK(db.instanceBins(bad).empty());
        CHECK(db.counts(bad, true).allTotal() == 0);
        CHECK(lineCoverage(db, bad, 0).empty());
        CHECK(db.mainFile(bad) == -1);
    }
    // an index in parentheses belongs to its word; an empty path is the library
    const int u = db.findScope("/t/g(1)/u");
    REQUIRE(u >= 0);
    CHECK(displayPath(db, u) == "/t/g(1)/u");
    CHECK(db.childInstances(db.findScope("t")) == std::vector<int>{u});
    CHECK(db.findScope("/t/g(2)/u") == -1);
    CHECK(db.findScope("") == 0);
    CHECK(db.findScope("/") == 0);
    CHECK(displayPath(db, 0) == "/");
    CHECK(Database{}.findScope("") == -1);
    CHECK(Database{}.findScope("t") == -1);
    CHECK(Database{}.topInstances().empty());
}

TEST_CASE("coverage json: escapes in names") {
    CHECK(jsonName("a\\n\\r\\t\\b\\f\\/\\\\\\\"z") == "a\n\r\t\b\f/\\\"z");
    CHECK(jsonName("\\u0041\\u00e9") == "A\xE9"); // ISO-8859-1 of nvc stays one byte
    CHECK(jsonName("\\u0394") == "\xCE\x94");
    CHECK(jsonName("\\u20AC") == "\xE2\x82\xAC");
}

TEST_CASE("coverage json: a damaged document names the problem") {
    CHECK(has(jsonError(jsonDoc("\"a\\u12")), "bad \\u escape"));
    CHECK(has(jsonError("{\"v\\u1"), "short \\u escape"));
    CHECK(has(jsonError(jsonDoc("\"\\q\"")), "bad escape"));
    CHECK(has(jsonError("{\"v"), "unterminated string"));
    CHECK(has(jsonError("{\"v\\"), "unterminated string"));
    CHECK(has(jsonError("{\"v\" 1}"), "expected ':'"));
    CHECK(has(jsonError("{\"v\":1 \"mask\":0}"), "expected ',' or '}'"));
    CHECK(has(jsonError("{v:1}"), "expected a member name"));
    CHECK(has(jsonError("{\"v\":[1 2]}"), "expected ',' or ']'"));
    CHECK(has(jsonError("{\"v\":[1,"), "unexpected end"));
    CHECK(has(jsonError("{\"v\":}"), "expected a value"));
    CHECK(has(jsonError("{\"v\":tru}"), "unexpected character"));
    CHECK(has(jsonError("{\"v\":1} x"), "text after the JSON value"));
    CHECK(
        has(jsonError("{\"v\":" + std::string(100, '[') + std::string(100, ']') + "}"), "nested too deeply"));
    CHECK(has(jsonError("{}"), "unknown coverage export version"));
    CHECK(has(jsonError("[]"), "not a JSON object"));
    CHECK(has(jsonError("{\"v\":1,\"files\":[null],\"scopes\":[],\"bins\":[]}"),
              "a file name is not a string"));
}

TEST_CASE("coverage json: numbers") {
    // members nobody asks for may hold any number
    for (const char* good : {"0", "-12", "1.5", "2e3", "-2.5E-3", "123456789012345678901234567890"}) {
        INFO(good);
        CHECK(jsonError(jsonDoc("\"W\"", std::string("\"extra\":") + good + ",")) == "(no error)");
    }
    for (const char* bad : {"-", "1.2.3", "1e", "--1", "1-2", "+1"}) {
        INFO(bad);
        CHECK(has(jsonError(jsonDoc("\"W\"", std::string("\"extra\":") + bad + ",")), "bad number"));
    }
    // a real where an integer belongs is not taken for one
    CHECK(has(jsonError("{\"v\":1.0}"), "unknown coverage export version"));
}

TEST_CASE("coverage: every kind has its own label, element and option") {
    const std::vector<const char*> labels = {"Stmt", "Branch", "Expr", "Toggle", "FSM", "Func"};
    for (std::size_t i = 0; i < kAllKinds.size(); ++i) {
        const Kind k = kAllKinds[i];
        CHECK(std::string(kindLabel(k)) == labels[i]);
        CHECK(parseKinds(kindElement(k)) == std::vector<Kind>{k});
        CHECK(parseKinds(kindOption(k)) == std::vector<Kind>{k});
    }
}
