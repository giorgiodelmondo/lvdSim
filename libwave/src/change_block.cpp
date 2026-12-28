// SPDX-License-Identifier: GPL-3.0-or-later
#include "change_block.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <numeric>

namespace lvd::wave::block {

namespace {

static_assert(std::endian::native == std::endian::little);

constexpr std::size_t kGroup = 16;     // changes per full time
constexpr std::size_t kMaxTable = 256; // distinct distances
constexpr std::size_t kPadding = 9;    // readBits may load this far beyond a field

enum class TimeMode : std::uint8_t { Regular, Table, Direct };

struct Header {
    Time start;
    std::uint64_t unit;        // step (Regular) or common divisor of the distances
    std::uint32_t tableOffset; // distinct distances in units
    std::uint32_t groupOffset; // full times, relative to start, in units
    std::uint32_t deltaOffset;
    std::uint32_t valueOffset;
    std::uint32_t rowBits; // stored bits per value
    TimeMode timeMode;
    std::uint8_t deltaBits;
    std::uint8_t groupBits;
    std::uint8_t toggles : 1; // logic: some bit is of kind Toggle
    std::uint8_t plain : 1;   // logic: at most 64 bits, all of kind TwoState: the row is the number
};
static_assert(sizeof(Header) == 40);

// One bit of a logic value: the kind in the top two bits, below it the value (Constant), the value at change
// 0 (Toggle) or the position in the row
enum BitKind : std::uint32_t { Constant = 0, Toggle = 1, TwoState = 2, NineState = 3 };
constexpr std::uint32_t kPositionMask = 0x3FFFFFFFu;
constexpr std::uint32_t describe(BitKind k, std::uint32_t v) {
    return (static_cast<std::uint32_t>(k) << 30) | v;
}

const Header& header(const std::uint8_t* b) noexcept {
    return *reinterpret_cast<const Header*>(b);
}

std::uint64_t readBits(const std::uint8_t* p, std::uint64_t pos, unsigned bits) noexcept {
    if (bits == 0)
        return 0;
    p += pos >> 3;
    const unsigned shift = pos & 7;
    std::uint64_t v;
    std::memcpy(&v, p, 8);
    v >>= shift;
    if (shift + bits > 64)
        v |= static_cast<std::uint64_t>(p[8]) << (64 - shift);
    return bits == 64 ? v : v & ((std::uint64_t{1} << bits) - 1);
}

// Writes fields one after the other
class BitWriter {
public:
    explicit BitWriter(std::vector<std::uint8_t>& out)
        : out_(out) {}
    void put(std::uint64_t v, unsigned bits) {
        if (bits > 32) {
            put(v & 0xFFFFFFFFu, 32);
            v >>= 32;
            bits -= 32;
        }
        acc_ |= v << n_;
        n_ += bits;
        while (n_ >= 8) {
            out_.push_back(static_cast<std::uint8_t>(acc_));
            acc_ >>= 8;
            n_ -= 8;
        }
    }
    void finish() {
        if (n_ > 0)
            out_.push_back(static_cast<std::uint8_t>(acc_));
        acc_ = 0;
        n_ = 0;
    }

private:
    std::vector<std::uint8_t>& out_;
    std::uint64_t acc_ = 0;
    unsigned n_ = 0;
};

void align8(std::vector<std::uint8_t>& out) {
    out.resize((out.size() + 7) & ~std::size_t{7}, 0);
}

unsigned bitsFor(std::uint64_t v) {
    return static_cast<unsigned>(std::bit_width(v));
}

// Distinct distances of a block, with a small hash table
class DeltaTable {
public:
    /// Index of v, or -1 if the table is full.
    int add(std::uint64_t v) {
        std::size_t h = (v * 0x9E3779B97F4A7C15ull) >> 55; // 9 bits
        while (slots_[h] != 0) {
            if (values_[slots_[h] - 1u] == v)
                return slots_[h] - 1;
            h = (h + 1) & 511u;
        }
        if (size_ == kMaxTable)
            return -1;
        values_[size_] = v;
        slots_[h] = static_cast<std::uint16_t>(++size_);
        return static_cast<int>(size_ - 1);
    }
    std::size_t size() const { return size_; }
    std::uint64_t operator[](std::size_t i) const { return values_[i]; }

private:
    std::array<std::uint64_t, kMaxTable> values_;
    std::array<std::uint16_t, 512> slots_{};
    std::size_t size_ = 0;
};

// Starts the block: header and times. The caller sets the fields of the values.
Header encodeTimes(std::vector<std::uint8_t>& out, const Time* t, std::size_t n) {
    Header h{};
    h.start = t[0];
    out.assign(sizeof(Header), 0);

    std::uint64_t unit = 0, largest = 0;
    bool regular = true;
    for (std::size_t i = 1; i < n; ++i) {
        const std::uint64_t d = t[i] - t[i - 1];
        regular = regular && d == t[1] - t[0];
        largest = std::max(largest, d);
        if (unit == 0 || d % unit != 0)
            unit = std::gcd(unit, d);
    }
    if (regular) {
        h.timeMode = TimeMode::Regular;
        h.unit = n > 1 ? t[1] - t[0] : 0;
        return h;
    }
    h.unit = unit; // not 0: at least one distance is not 0

    DeltaTable table;
    bool useTable = true;
    for (std::size_t i = 1; i < n && useTable; ++i)
        useTable = table.add((t[i] - t[i - 1]) / unit) >= 0;
    const unsigned direct = bitsFor(largest / unit);
    const unsigned coded = bitsFor(table.size() - 1);
    useTable = useTable && coded * n + 64 * table.size() < direct * n;

    h.timeMode = useTable ? TimeMode::Table : TimeMode::Direct;
    h.deltaBits = static_cast<std::uint8_t>(useTable ? coded : direct);
    h.groupBits = static_cast<std::uint8_t>(bitsFor((t[(n - 1) / kGroup * kGroup] - t[0]) / unit));
    if (useTable) {
        h.tableOffset = static_cast<std::uint32_t>(out.size());
        out.resize(out.size() + table.size() * 8);
        for (std::size_t i = 0; i < table.size(); ++i) {
            const std::uint64_t v = table[i];
            std::memcpy(out.data() + h.tableOffset + i * 8, &v, 8);
        }
    }
    BitWriter w(out);
    h.groupOffset = static_cast<std::uint32_t>(out.size());
    for (std::size_t i = 0; i < n; i += kGroup)
        w.put((t[i] - t[0]) / unit, h.groupBits);
    w.finish();
    h.deltaOffset = static_cast<std::uint32_t>(out.size());
    w.put(0, h.deltaBits); // change 0 has no distance
    for (std::size_t i = 1; i < n; ++i) {
        const std::uint64_t d = (t[i] - t[i - 1]) / unit;
        w.put(useTable ? static_cast<std::uint64_t>(table.add(d)) : d, h.deltaBits);
    }
    w.finish();
    return h;
}

void finish(std::vector<std::uint8_t>& out, const Header& h) {
    out.resize(out.size() + kPadding, 0);
    std::memcpy(out.data(), &h, sizeof h);
}

std::uint64_t delta(const std::uint8_t* b, const Header& h, std::size_t i) noexcept {
    const std::uint64_t code = readBits(b + h.deltaOffset, std::uint64_t{i} * h.deltaBits, h.deltaBits);
    if (h.timeMode == TimeMode::Direct)
        return code;
    std::uint64_t v;
    std::memcpy(&v, b + h.tableOffset + code * 8, 8);
    return v;
}

std::uint32_t descriptor(const std::uint8_t* b, const Header& h, std::uint32_t bitIndex) noexcept {
    std::uint32_t d;
    std::memcpy(&d, b + h.valueOffset + std::size_t{bitIndex} * 4, 4);
    return d;
}

// The rows of logic values follow the bit descriptions; their offset is in the word before these
const std::uint8_t* rows(const std::uint8_t* b, const Header& h) noexcept {
    std::uint32_t width;
    std::memcpy(&width, b + h.valueOffset - 4, 4);
    return b + h.valueOffset + std::size_t{width} * 4;
}

} // namespace

void encodeLogic(std::vector<std::uint8_t>& out, const Time* times, std::size_t n, const std::uint8_t* packed,
                 std::uint32_t width) {
    Header h = encodeTimes(out, times, n);
    align8(out);
    out.resize(out.size() + 4);
    std::memcpy(out.data() + out.size() - 4, &width, 4);
    h.valueOffset = static_cast<std::uint32_t>(out.size());

    // Which bits change, toggle every time, or are ever something else than 0 and 1; two bits per byte
    const std::size_t stride = (std::size_t{width} + 1) / 2;
    std::vector<std::uint8_t> diff(stride, 0), every(stride, 0xFF), any(packed, packed + stride);
    for (std::size_t i = 1; i < n; ++i) {
        const std::uint8_t* a = packed + (i - 1) * stride;
        const std::uint8_t* c = packed + i * stride;
        for (std::size_t k = 0; k < stride; ++k) {
            const auto x = static_cast<std::uint8_t>(a[k] ^ c[k]);
            diff[k] |= x;
            every[k] &= x;
            any[k] |= c[k];
        }
    }

    struct Field {
        std::uint32_t byte;
        std::uint8_t shift, bits;
    };
    std::vector<Field> fields;
    std::uint32_t rowBits = 0;
    out.resize(out.size() + std::size_t{width} * 4);
    for (std::uint32_t i = 0; i < width; ++i) {
        const std::size_t k = i / 2;
        const unsigned shift = (i & 1u) * 4;
        const auto nibble = [&](std::uint8_t v) { return static_cast<std::uint32_t>((v >> shift) & 0xFu); };
        std::uint32_t d;
        if (nibble(diff[k]) == 0) {
            d = describe(Constant, nibble(packed[k]));
        } else if (nibble(any[k]) <= 1) {
            if (nibble(every[k]) == 1) {
                d = describe(Toggle, nibble(packed[k]));
                h.toggles = 1;
            } else {
                d = describe(TwoState, rowBits);
                fields.push_back({static_cast<std::uint32_t>(k), static_cast<std::uint8_t>(shift), 1});
                rowBits += 1;
            }
        } else {
            d = describe(NineState, rowBits);
            fields.push_back({static_cast<std::uint32_t>(k), static_cast<std::uint8_t>(shift), 4});
            rowBits += 4;
        }
        std::memcpy(out.data() + h.valueOffset + std::size_t{i} * 4, &d, 4);
    }
    h.rowBits = rowBits;
    h.plain = rowBits == width && width <= 64 && fields.size() == width;
    BitWriter w(out);
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint8_t* row = packed + i * stride;
        for (const Field& f : fields)
            w.put((row[f.byte] >> f.shift) & (f.bits == 1 ? 1u : 0xFu), f.bits);
    }
    w.finish();
    finish(out, h);
}

void encodeReal(std::vector<std::uint8_t>& out, const Time* times, std::size_t n, const double* values) {
    Header h = encodeTimes(out, times, n);
    align8(out);
    h.valueOffset = static_cast<std::uint32_t>(out.size());
    bool constant = true;
    for (std::size_t i = 1; i < n && constant; ++i)
        constant = std::memcmp(&values[i], &values[0], sizeof(double)) == 0;
    h.rowBits = constant ? 0 : 64;
    const auto* p = reinterpret_cast<const std::uint8_t*>(values);
    out.insert(out.end(), p, p + (constant ? 1 : n) * sizeof(double));
    finish(out, h);
}

void encodeText(std::vector<std::uint8_t>& out, const Time* times, std::size_t n, const std::uint32_t* ids) {
    Header h = encodeTimes(out, times, n);
    h.valueOffset = static_cast<std::uint32_t>(out.size());
    h.rowBits = bitsFor(*std::max_element(ids, ids + n));
    BitWriter w(out);
    for (std::size_t i = 0; i < n; ++i)
        w.put(ids[i], h.rowBits);
    w.finish();
    finish(out, h);
}

Time time(const std::uint8_t* b, std::size_t i) noexcept {
    const Header& h = header(b);
    if (h.timeMode == TimeMode::Regular)
        return h.start + i * h.unit;
    const std::size_t g = i / kGroup;
    std::uint64_t v = readBits(b + h.groupOffset, std::uint64_t{g} * h.groupBits, h.groupBits);
    for (std::size_t k = g * kGroup + 1; k <= i; ++k)
        v += delta(b, h, k);
    return h.start + v * h.unit;
}

std::size_t countUntil(const std::uint8_t* b, std::size_t n, Time t) noexcept {
    const Header& h = header(b);
    if (t < h.start)
        return 0;
    if (h.timeMode == TimeMode::Regular)
        return h.unit == 0
                   ? n
                   : static_cast<std::size_t>(std::min<std::uint64_t>(n - 1, (t - h.start) / h.unit)) + 1;
    const std::uint64_t limit = (t - h.start) / h.unit;
    // The last group that starts at or before t
    std::size_t lo = 0, hi = (n + kGroup - 1) / kGroup;
    while (hi - lo > 1) {
        const std::size_t mid = lo + (hi - lo) / 2;
        if (readBits(b + h.groupOffset, std::uint64_t{mid} * h.groupBits, h.groupBits) <= limit)
            lo = mid;
        else
            hi = mid;
    }
    std::uint64_t v = readBits(b + h.groupOffset, std::uint64_t{lo} * h.groupBits, h.groupBits);
    std::size_t i = lo * kGroup + 1;
    const std::size_t end = std::min(n, (lo + 1) * kGroup);
    for (; i < end; ++i) {
        v += delta(b, h, i);
        if (v > limit)
            break;
    }
    return i;
}

Logic bit(const std::uint8_t* b, std::size_t i, std::uint32_t bitIndex) noexcept {
    const Header& h = header(b);
    const std::uint32_t d = descriptor(b, h, bitIndex);
    const std::uint32_t v = d & kPositionMask;
    switch (static_cast<BitKind>(d >> 30)) {
    case Constant:
        return static_cast<Logic>(v);
    case Toggle:
        return static_cast<Logic>(v ^ (i & 1u));
    case TwoState:
        return static_cast<Logic>(readBits(rows(b, h), std::uint64_t{i} * h.rowBits + v, 1));
    case NineState:
        break;
    }
    return static_cast<Logic>(readBits(rows(b, h), std::uint64_t{i} * h.rowBits + v, 4));
}

namespace {

template <bool Weak>
bool readWord(const std::uint8_t* b, std::size_t i, std::uint32_t width, std::uint64_t& value) noexcept {
    const Header& h = header(b);
    const std::uint8_t* r = rows(b, h);
    const std::uint64_t row = std::uint64_t{i} * h.rowBits;
    if (h.plain != 0) {
        value = readBits(r, row, h.rowBits);
        return true;
    }
    const std::uint64_t low = readBits(r, row, std::min<std::uint32_t>(h.rowBits, 64));
    std::uint64_t v = 0;
    for (std::uint32_t k = 0; k < width; ++k) {
        const std::uint32_t d = descriptor(b, h, k);
        const std::uint32_t p = d & kPositionMask;
        std::uint64_t code;
        switch (static_cast<BitKind>(d >> 30)) {
        case Constant:
            code = p;
            break;
        case Toggle:
            code = p ^ (i & 1u);
            break;
        case TwoState:
            code = p < 64 ? (low >> p) & 1u : readBits(r, row + p, 1);
            break;
        default:
            code = readBits(r, row + p, 4);
            break;
        }
        if (code > 1) {
            if (!Weak || !isKnown(static_cast<Logic>(code)))
                return false;
            code = bitValue(static_cast<Logic>(code)) ? 1 : 0;
        }
        v |= code << k;
    }
    value = v;
    return true;
}

} // namespace

bool word(const std::uint8_t* b, std::size_t i, std::uint32_t width, std::uint64_t& value) noexcept {
    return readWord<true>(b, i, width, value);
}

bool binaryWord(const std::uint8_t* b, std::size_t i, std::uint32_t width, std::uint64_t& value) noexcept {
    return readWord<false>(b, i, width, value);
}

bool sameLogic(const std::uint8_t* b, std::size_t i, std::size_t j) noexcept {
    const Header& h = header(b);
    if (h.toggles != 0 && ((i ^ j) & 1u) != 0)
        return false;
    const std::uint8_t* r = rows(b, h);
    for (std::uint32_t k = 0; k < h.rowBits; k += 64) {
        const unsigned n = std::min<std::uint32_t>(64, h.rowBits - k);
        if (readBits(r, std::uint64_t{i} * h.rowBits + k, n) !=
            readBits(r, std::uint64_t{j} * h.rowBits + k, n))
            return false;
    }
    return true;
}

double real(const std::uint8_t* b, std::size_t i) noexcept {
    const Header& h = header(b);
    double v;
    std::memcpy(&v, b + h.valueOffset + (h.rowBits == 0 ? 0 : i * sizeof v), sizeof v);
    return v;
}

std::uint32_t text(const std::uint8_t* b, std::size_t i) noexcept {
    const Header& h = header(b);
    return static_cast<std::uint32_t>(readBits(b + h.valueOffset, std::uint64_t{i} * h.rowBits, h.rowBits));
}

} // namespace lvd::wave::block
