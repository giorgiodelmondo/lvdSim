// SPDX-License-Identifier: GPL-3.0-or-later
#include "parse_real.hpp"

#include <lvdwave/fst_loader.hpp>
#include <lvdwave/vcd_loader.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace lvd::wave {

namespace {

/// Names of files arrive as UTF-8; std::fopen would read them in the code page of Windows.
std::FILE* openFile(const std::string& path) {
#ifdef _WIN32
    const std::filesystem::path p(std::u8string(path.begin(), path.end()));
    return _wfopen(p.c_str(), L"rb");
#else
    return std::fopen(path.c_str(), "rb");
#endif
}

/// The same name for fstapi, which opens files with std::fopen; empty when the code page cannot write it.
std::string eightBitName(const std::string& path) {
#ifdef _WIN32
    try {
        return std::filesystem::path(std::u8string(path.begin(), path.end())).string();
    } catch (const std::exception&) {
        return {};
    }
#else
    return path;
#endif
}

struct FileCloser {
    void operator()(std::FILE* f) const noexcept { std::fclose(f); }
};
using FilePtr = std::unique_ptr<std::FILE, FileCloser>;

bool isSpace(char c) noexcept {
    return c == ' ' || (c >= '\t' && c <= '\r');
}

/// The words of a file, read in blocks. A word is valid until the next call.
class WordReader {
public:
    WordReader(std::FILE* f, const std::atomic<bool>* cancel)
        : file_(f)
        , cancel_(cancel)
        , buf_(kBlock) {}

    /// The next word, empty at the end of the file.
    std::string_view next() {
        for (;;) {
            while (pos_ < len_ && isSpace(buf_[pos_])) {
                if (buf_[pos_] == '\n')
                    ++line_;
                ++pos_;
            }
            if (pos_ < len_)
                break;
            if (!fill(pos_))
                return {};
        }
        std::size_t end = pos_;
        for (;;) {
            while (end < len_ && !isSpace(buf_[end]))
                ++end;
            if (end < len_)
                break;
            const std::size_t have = end - pos_;
            if (!fill(pos_)) { // the last word of the file, with no line end after it
                atEnd_ = true;
                end = len_;
                break;
            }
            end = pos_ + have;
        }
        const std::string_view w(buf_.data() + pos_, end - pos_);
        pos_ = end;
        return w;
    }

    /// The text from here to the line end, and whether there is a line end. Valid until the next call; what
    /// was used of it is taken with skip().
    std::pair<std::string_view, bool> restOfLine() {
        std::size_t end = pos_;
        for (;;) {
            while (end < len_ && buf_[end] != '\n')
                ++end;
            if (end < len_)
                return {std::string_view(buf_.data() + pos_, end - pos_), true};
            const std::size_t have = end - pos_;
            if (!fill(pos_))
                return {std::string_view(buf_.data() + pos_, len_ - pos_), false};
            end = pos_ + have;
        }
    }
    void skip(std::size_t n) noexcept { pos_ += n; }

    std::uint64_t line() const noexcept { return line_; }
    std::uint64_t bytes() const noexcept { return bytes_; }
    /// The last word ended with the file: it may have been cut.
    bool lastWordOpen() const noexcept { return atEnd_; }
    bool failed() const noexcept { return failed_; }
    bool cancelled() const noexcept { return cancel_ != nullptr && cancel_->load(std::memory_order_relaxed); }

private:
    static constexpr std::size_t kBlock = std::size_t{1} << 20;

    /// Keeps the bytes from `keep` on, moved to the front, and reads more behind them.
    bool fill(std::size_t keep) {
        const std::size_t rest = len_ - keep;
        if (keep != 0) {
            std::memmove(buf_.data(), buf_.data() + keep, rest);
            pos_ -= keep;
            len_ = rest;
        }
        if (len_ == buf_.size())
            buf_.resize(buf_.size() * 2); // one word longer than the block (a very wide vector)
        const std::size_t n = cancelled() ? 0 : std::fread(buf_.data() + len_, 1, buf_.size() - len_, file_);
        failed_ = failed_ || (n == 0 && std::ferror(file_) != 0);
        len_ += n;
        bytes_ += n;
        return n != 0;
    }

    std::FILE* file_;
    const std::atomic<bool>* cancel_;
    std::vector<char> buf_;
    std::size_t pos_ = 0, len_ = 0;
    std::uint64_t line_ = 1, bytes_ = 0;
    bool atEnd_ = false, failed_ = false;
};

/// Identifier codes are short strings of printable characters. Read as a number in base 94 they are dense in
/// practice, so a table finds the signal without hashing.
class IdTable {
public:
    SignalId find(std::string_view id) const {
        if (const std::size_t code = codeOf(id); code != kNoCode)
            return code < dense_.size() ? dense_[code] : kNoSignal;
        const auto it = sparse_.find(std::string(id));
        return it == sparse_.end() ? kNoSignal : it->second;
    }
    void set(std::string_view id, SignalId s) {
        const std::size_t code = codeOf(id);
        if (code == kNoCode) {
            sparse_[std::string(id)] = s;
            return;
        }
        if (code >= dense_.size())
            dense_.resize(std::max(code + 1, dense_.size() * 2), kNoSignal);
        dense_[code] = s;
    }

private:
    static constexpr std::size_t kNoCode = static_cast<std::size_t>(-1);
    static std::size_t codeOf(std::string_view id) noexcept {
        if (id.empty() || id.size() > 3) // up to 94^3 + 94^2 + 94 = 839,514 entries
            return kNoCode;
        std::size_t code = 0;
        for (const char c : id) {
            const auto u = static_cast<unsigned char>(c);
            if (u < 33 || u > 126)
                return kNoCode;
            code = code * 94 + (u - 32u);
        }
        return code;
    }
    std::vector<SignalId> dense_;
    std::unordered_map<std::string, SignalId> sparse_;
};

int scopeType(std::string_view word) { // the scope codes of FST files, which the GUI knows
    static constexpr std::pair<std::string_view, int> kTypes[] = {
        {"module", 0}, {"task", 1},  {"function", 2}, {"begin", 3},     {"fork", 4},     {"generate", 5},
        {"struct", 6}, {"union", 7}, {"class", 8},    {"interface", 9}, {"package", 10}, {"program", 11}};
    for (const auto& [name, type] : kTypes)
        if (word == name)
            return type;
    return 0;
}

std::optional<int> unitExponent(std::string_view unit) {
    static constexpr std::pair<std::string_view, int> kUnits[] = {{"s", 0},   {"ms", -3},  {"us", -6},
                                                                  {"ns", -9}, {"ps", -12}, {"fs", -15}};
    for (const auto& [name, exp] : kUnits)
        if (unit == name)
            return exp;
    return std::nullopt;
}

/// What a decimal number outside the range of a double stands for: std::from_chars says only that it is
/// outside.
double realOutOfRange(std::string_view s) {
    const bool negative = s.starts_with('-');
    if (negative)
        s.remove_prefix(1);
    const std::size_t e = s.find_first_of("eE");
    long long exponent = 0;
    if (e != std::string_view::npos) {
        std::string_view x = s.substr(e + 1);
        if (x.starts_with('+'))
            x.remove_prefix(1);
        if (std::from_chars(x.data(), x.data() + x.size(), exponent).ec != std::errc{})
            exponent = x.starts_with('-') ? -1'000'000'000'000 : 1'000'000'000'000;
        s = s.substr(0, e);
    }
    // The decimal exponent of the first digit that is not zero.
    const std::size_t point = std::min(s.find('.'), s.size());
    const std::size_t digit = std::min(s.find_first_of("123456789"), s.size());
    exponent += digit < point ? static_cast<long long>(point - digit) - 1
                              : static_cast<long long>(point) - static_cast<long long>(digit);
    const double v = exponent > 0 ? std::numeric_limits<double>::infinity() : 0.0;
    return negative ? -v : v;
}

class VcdParser {
public:
    VcdParser(std::FILE* f, const std::string& path, const std::atomic<bool>* cancel)
        : in_(f, cancel)
        , path_(path) {}

    Result<WaveStore> run(LoadReport* report) {
        const bool good = header() && body();
        if (report != nullptr) {
            report->bytes = in_.bytes();
            report->lines = in_.line();
            for (const auto& [text, note] : notes_)
                report->warnings.push_back(
                    "line " + std::to_string(note.line) + ": " + text +
                    (note.count > 1 ? ", " + std::to_string(note.count) + " times" : ""));
        }
        if (in_.cancelled())
            return Result<WaveStore>::failure("reading " + path_ + " was cancelled");
        if (!good)
            return Result<WaveStore>::failure(error_);
        return std::move(store_);
    }

private:
    static constexpr std::uint32_t kMaxWidth = 1u << 24;

    bool fail(const std::string& why) {
        error_ = path_ + ", line " + std::to_string(in_.line()) + ": " + why;
        return false;
    }
    void note(const std::string& text) {
        Note& n = notes_[text];
        if (n.count++ == 0)
            n.line = in_.line();
    }
    static std::string quoted(std::string_view w) {
        std::string s = "'";
        for (const char c : w.substr(0, 40))
            s += c >= 32 && c < 127 ? c : '?';
        return s + (w.size() > 40 ? "...'" : "'");
    }

    /// Reads up to $end; false (with the error) when the file ends first.
    bool words(std::vector<std::string>& out, const char* section) {
        out.clear();
        for (;;) {
            const std::string_view w = in_.next();
            if (w.empty())
                return fail(std::string("the file ends inside ") + section);
            if (w == "$end")
                return true;
            out.emplace_back(w);
        }
    }
    bool skip(const char* section) {
        for (;;) {
            const std::string_view w = in_.next();
            if (w.empty())
                return fail(std::string("the file ends inside ") + section);
            if (w == "$end")
                return true;
        }
    }

    bool header() {
        std::vector<std::string> w;
        bool first = true;
        for (;;) {
            const std::string_view key = in_.next();
            if (key.empty())
                return fail(in_.failed() ? "the file cannot be read"
                            : first      ? "the file is empty"
                                         : "the file ends before $enddefinitions");
            if (key.front() != '$')
                return fail(first ? "this is not a VCD file (it starts with " + quoted(key) + ")"
                                  : "expected a declaration, found " + quoted(key));
            first = false;
            if (key == "$enddefinitions") {
                if (!haveTimescale_)
                    note("no $timescale in the file, the times are taken as femtoseconds");
                return skip("$enddefinitions");
            }
            if (key == "$timescale") {
                if (!words(w, "$timescale") || !timescale(w))
                    return false;
                haveTimescale_ = true;
            } else if (key == "$scope") {
                if (!words(w, "$scope"))
                    return false;
                const int type = w.empty() ? 0 : scopeType(w[0]);
                if (w.size() < 2) { // each one is a scope of its own: nothing tells which are the same
                    note("$scope without a name, called unnamed");
                    ++unnamed_;
                    enterScope("unnamed" + (unnamed_ > 1 ? "_" + std::to_string(unnamed_) : ""), type);
                } else { // escaped identifiers can hold no blank, so the name is one word
                    enterScope(w[1], type);
                }
            } else if (key == "$upscope") {
                if (!skip("$upscope"))
                    return false;
                if (scope_ == kRootScope)
                    return fail("$upscope without $scope");
                scope_ = store_.scope(scope_).parent;
            } else if (key == "$var") {
                if (!words(w, "$var") || !variable(w))
                    return false;
            } else if (key == "$dumpports" || key == "$dumpportsall") {
                return fail("port dumps (extended VCD) are not supported");
            } else if (!skip("a declaration")) { // $date, $version, $comment and unknown sections
                return false;
            }
        }
    }

    bool timescale(const std::vector<std::string>& w) {
        std::string t;
        for (const std::string& s : w)
            t += s;
        std::size_t digits = 0;
        while (digits < t.size() && std::isdigit(static_cast<unsigned char>(t[digits])))
            ++digits;
        const std::string number = t.substr(0, digits);
        const auto unit = unitExponent(std::string_view(t).substr(digits));
        const int zeros = number.empty() || number == "1" ? 0 : number == "10" ? 1 : number == "100" ? 2 : -1;
        if (!unit || zeros < 0)
            return fail("unknown $timescale " + quoted(t));
        store_.setTimescaleExponent(*unit + zeros);
        return true;
    }

    void enterScope(const std::string& name, int type) {
        // A scope may be opened again (some writers do it for every variable).
        const auto [it, added] = scopes_.try_emplace({scope_, name}, kNoScope);
        if (added)
            it->second = store_.addScope(scope_, name, type);
        scope_ = it->second;
    }

    bool variable(const std::vector<std::string>& w) {
        if (w.size() < 4)
            return fail("$var needs a type, a size, an identifier and a name");
        const std::string& type = w[0];
        std::uint32_t width = 0;
        const auto [end, ec] = std::from_chars(w[1].data(), w[1].data() + w[1].size(), width);
        if (ec != std::errc{} || end != w[1].data() + w[1].size() || width > kMaxWidth)
            return fail("bad size " + quoted(w[1]) + " of variable " + quoted(w[3]));

        SignalKind kind = SignalKind::Logic;
        if (type == "real" || type == "realtime" || type == "shortreal" || type == "real_parameter")
            kind = SignalKind::Real;
        else if (type == "string")
            kind = SignalKind::String;
        else if (type == "port")
            return fail("port dumps (extended VCD) are not supported");
        else if (width == 0)
            return fail("bad size 0 of variable " + quoted(w[3]));

        std::string name = w[3]; // "data", "data[7:0]", or "data" "[7:0]", or "data" "[7" ":" "0]"
        for (std::size_t i = 4; i < w.size(); ++i)
            name += w[i];
        const SignalId known = ids_.find(w[2]);
        if (known == kNoSignal) {
            ids_.set(w[2], store_.addSignal(scope_, std::move(name), kind, width));
            return true;
        }
        const auto fits = [&](SignalId id) {
            const Signal& s = store_.signal(id);
            return s.kind() == kind && (kind != SignalKind::Logic || s.width() == width);
        };
        if (fits(known)) {
            store_.addAlias(scope_, std::move(name), known);
            return true;
        }
        // One identifier, two types: each variable takes the values in its own width.
        std::vector<SignalId>& twins = twins_[known];
        if (const auto it = std::find_if(twins.begin(), twins.end(), fits); it != twins.end()) {
            store_.addAlias(scope_, std::move(name), *it);
            return true;
        }
        note("identifier " + quoted(w[2]) + " is declared twice with different types or sizes");
        twins.push_back(store_.addSignal(scope_, std::move(name), kind, width));
        return true;
    }

    bool body() {
        haveValues_ = false;
        for (;;) {
            const std::string_view w = in_.next();
            if (w.empty())
                break;
            const char c = w.front();
            if (c == '#') {
                Time t = 0;
                const auto [end, ec] = std::from_chars(w.data() + 1, w.data() + w.size(), t);
                if (in_.lastWordOpen()) { // "#12" may have been "#1200"
                    cutHere();
                    break;
                }
                if (ec == std::errc::result_out_of_range && end == w.data() + w.size()) {
                    note("time " + quoted(w) +
                         " is beyond the range of 64 bits, what comes before it is shown");
                    break;
                }
                inDump_ = false; // some writers leave out the $end of $dumpvars
                if (ec != std::errc{} || end != w.data() + w.size())
                    return fail("bad time " + quoted(w));
                if (t < now_)
                    return fail("the time goes back from " + std::to_string(now_) + " to " +
                                std::to_string(t));
                now_ = t;
                store_.extendTimeRange(t);
                continue;
            }
            if (c == '$') {
                if (w == "$comment") {
                    if (!skip("$comment")) // cut inside a comment: nothing is lost
                        break;
                } else if (w == "$dumpports" || w == "$dumpportson" || w == "$dumpportsoff" ||
                           w == "$dumpportsall") {
                    return fail("port dumps (extended VCD) are not supported");
                } else if (w == "$var" || w == "$scope") {
                    return fail("a declaration after $enddefinitions");
                } else {
                    // The values in $dumpvars, $dumpall, $dumpon and $dumpoff count, but they are the present
                    // ones: only those that differ are changes.
                    inDump_ = w.starts_with("$dump");
                }
                continue;
            }
            if (!change(w, c))
                return false;
            if (cut_)
                break;
        }
        if (in_.failed())
            return fail("the file cannot be read to its end");
        return true;
    }

    bool change(std::string_view w, char c) {
        switch (c) {
        case 'b':
        case 'B':
        case 'r':
        case 'R':
        case 's':
        case 'S': {
            value_.assign(w.substr(1));
            if ((c == 's' || c == 'S') && !in_.lastWordOpen() && !textWithBlanks())
                return cutHere();
            const std::string_view id = in_.next();
            if (in_.lastWordOpen()) // "\"" may have been "\"#", another variable
                return cutHere();
            const SignalId s = ids_.find(id);
            if (s == kNoSignal) {
                if (id.empty())
                    return cutHere();
                note("value of an undeclared identifier");
                return true;
            }
            return vectorChange(s, c);
        }
        default:
            break;
        }
        if (std::strchr("01xXzZuUwWlLhH-", c) == nullptr)
            return fail("unexpected " + quoted(w));
        if (in_.lastWordOpen())
            return cutHere();
        const SignalId s = ids_.find(w.substr(1));
        if (s == kNoSignal) {
            if (w.size() < 2)
                return fail("a value without identifier");
            note("value of an undeclared identifier");
            return true;
        }
        store(s, SignalKind::Logic, [&](Signal& sig) { sig.appendLogic(now_, w.substr(0, 1)); });
        return true;
    }

    /// Gives a value to the variables of an identifier that are of this kind.
    template <typename Append>
    void store(SignalId id, SignalKind kind, Append append) {
        bool taken = false;
        const auto give = [&](SignalId s) {
            Signal& sig = store_.mutableSignal(s);
            if (sig.kind() != kind)
                return;
            taken = true;
            append(sig);
            if (inDump_)
                sig.dropRepeatedLast();
        };
        give(id);
        if (!twins_.empty())
            if (const auto it = twins_.find(id); it != twins_.end())
                std::for_each(it->second.begin(), it->second.end(), give);
        if (taken)
            stamp();
        else
            note("a value that does not fit the type of its variable");
    }

    /// A string value may hold blanks ("sa b c !"): the identifier is then the last word of the line. Adds
    /// the words before it to value_; false when the file ends inside the line.
    bool textWithBlanks() {
        const auto [line, ended] = in_.restOfLine();
        if (!ended)
            return false;
        const auto trimmed = [](std::string_view s) {
            while (!s.empty() && isSpace(s.back()))
                s.remove_suffix(1);
            return s;
        };
        const std::string_view text = trimmed(line);
        std::size_t last = text.size();
        while (last > 0 && !isSpace(text[last - 1]))
            --last;
        std::size_t first = 0;
        while (first < text.size() && isSpace(text[first]))
            ++first;
        // One word more is the usual form; further words may also be other changes on the same line.
        if (last <= first || ids_.find(text.substr(last)) == kNoSignal ||
            store_.signal(ids_.find(text.substr(last))).kind() != SignalKind::String)
            return true;
        note("a string value with blanks");
        value_ += text.substr(0, last - 1); // one blank separates the identifier
        in_.skip(last);
        return true;
    }

    bool vectorChange(SignalId id, char c) {
        const char kind = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (kind == 'b') {
            if (value_.empty() || value_.find_first_not_of("01xXzZuUwWlLhH-") != std::string::npos)
                return fail("bad vector value " + quoted(value_));
            store(id, SignalKind::Logic, [&](Signal& s) { s.appendLogic(now_, value_); });
        } else if (kind == 'r') {
            // Not strtod: it follows the locale, and a program may have set one with a decimal comma.
            const char* from = value_.data() + (value_.starts_with('+') ? 1 : 0);
            const char* to = value_.data() + value_.size();
            double v = 0.0;
            if (const auto [end, ec] = parseReal(from, to, v); ec == std::errc::invalid_argument || end != to)
                return fail("bad real value " + quoted(value_));
            else if (ec == std::errc::result_out_of_range) {
                v = realOutOfRange(std::string_view(from, to));
                note(v == 0.0 ? "a real value too small for a double, taken as 0"
                              : "a real value too large for a double, taken as infinity");
            }
            store(id, SignalKind::Real, [&](Signal& s) { s.appendReal(now_, v); });
        } else {
            store(id, SignalKind::String, [&](Signal& s) { s.appendText(now_, value_); });
        }
        return true;
    }

    /// Values before the first time belong to time zero.
    void stamp() {
        if (!haveValues_) {
            haveValues_ = true;
            store_.extendTimeRange(now_);
        }
    }
    bool cutHere() {
        note("the file ends inside a value change or a time, the changes before it are shown");
        cut_ = true;
        return true;
    }

    struct Note {
        std::uint64_t line = 0;
        std::uint64_t count = 0;
    };
    WordReader in_;
    std::string path_;
    WaveStore store_;
    std::string error_;
    std::map<std::string, Note> notes_;
    std::map<std::pair<ScopeId, std::string>, ScopeId> scopes_;
    ScopeId scope_ = kRootScope;
    IdTable ids_;
    std::unordered_map<SignalId, std::vector<SignalId>>
        twins_; ///< more variables of an identifier, other types
    int unnamed_ = 0;
    Time now_ = 0;
    std::string value_;
    bool haveValues_ = false, cut_ = false, haveTimescale_ = false;
    bool inDump_ = false; ///< inside $dumpvars, $dumpall, $dumpon or $dumpoff
};

} // namespace

Result<WaveStore> loadVcd(const std::string& path, LoadReport* report, const std::atomic<bool>* cancel) {
    const FilePtr f(openFile(path));
    if (!f)
        return Result<WaveStore>::failure("cannot open " + path);
    try {
        return VcdParser(f.get(), path, cancel).run(report);
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
    return Result<WaveStore>::failure("not enough memory to load " + path);
}

WaveFileFormat detectWaveFile(const std::string& path) {
    const FilePtr f(openFile(path));
    if (!f)
        return WaveFileFormat::Unknown;
    char head[256];
    const std::size_t n = std::fread(head, 1, sizeof head, f.get());
    if (n == 0)
        return WaveFileFormat::Unknown;
    // An FST file starts with its header block (type 0, length 329), or with the wrapper of a compressed
    // file.
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(head[i]); };
    if (n >= 9 && ((byte(0) == 0 && byte(7) == 0x01 && byte(8) == 0x49) || byte(0) == 254))
        return WaveFileFormat::Fst;
    std::size_t i = 0;
    while (i < n && isSpace(head[i]))
        ++i;
    return i < n && head[i] == '$' ? WaveFileFormat::Vcd : WaveFileFormat::Unknown;
}

Result<WaveStore> loadWaveFile(const std::string& path, LoadReport* report, const std::atomic<bool>* cancel) {
    switch (detectWaveFile(path)) {
    case WaveFileFormat::Fst: {
        if (report != nullptr) {
            std::error_code ec;
            const auto size = std::filesystem::file_size(
                std::filesystem::path(std::u8string(path.begin(), path.end())), ec);
            report->bytes = ec ? 0 : static_cast<std::uint64_t>(size);
        }
        const std::string name = eightBitName(path);
        return name.empty() ? Result<WaveStore>::failure("cannot open " + path +
                                                         ": the path has characters an FST reader cannot use")
                            : loadFst(name, cancel);
    }
    case WaveFileFormat::Vcd:
        return loadVcd(path, report, cancel);
    case WaveFileFormat::Unknown:
        break;
    }
    const FilePtr f(openFile(path));
    if (!f)
        return Result<WaveStore>::failure("cannot open " + path);
    const int first = std::fgetc(f.get());
    if (first == EOF)
        return Result<WaveStore>::failure(path + " is empty");
    if (first == 0)
        return Result<WaveStore>::failure(path + " is not finished: an FST file can be read once the program "
                                                 "that writes it has closed it");
    return Result<WaveStore>::failure(path + " is neither an FST nor a VCD file");
}

} // namespace lvd::wave
