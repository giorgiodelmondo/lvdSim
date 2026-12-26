// SPDX-License-Identifier: GPL-3.0-or-later
#include <lvdwave/fst_loader.hpp>

#include <cstring>
#include <new>
#include <stdexcept>
#include <vector>

extern "C" {
#include <fstapi.h>
}

namespace lvd::wave {

namespace {

struct Context {
    WaveStore* store = nullptr;
    std::vector<SignalId> byHandle;  // fst handle -> primary signal (kNoSignal if unknown)
    const std::atomic<bool>* cancel = nullptr;
    bool noMemory = false;
    /// The reader cannot be stopped between two blocks; what it still brings is passed over.
    bool stopped() const noexcept {
        return noMemory || (cancel != nullptr && cancel->load(std::memory_order_relaxed));
    }
};

SignalKind kindForVarType(unsigned char vt) {
    switch (vt) {
        case FST_VT_VCD_REAL:
        case FST_VT_VCD_REAL_PARAMETER:
        case FST_VT_SV_SHORTREAL:
            return SignalKind::Real;
        case FST_VT_GEN_STRING:
            return SignalKind::String;
        default:
            return SignalKind::Logic;
    }
}

// FST "implicit" is what every producer writes when it has no direction, so it stays Unknown.
PortDirection directionForVarDir(unsigned char vd) {
    switch (vd) {
        case FST_VD_INPUT:
            return PortDirection::In;
        case FST_VD_OUTPUT:
            return PortDirection::Out;
        case FST_VD_INOUT:
            return PortDirection::InOut;
        case FST_VD_BUFFER:
            return PortDirection::Buffer;
        case FST_VD_LINKAGE:
            return PortDirection::Linkage;
        default:
            return PortDirection::Unknown;
    }
}

void addValue(Context* c, uint64_t time, fstHandle handle, const unsigned char* value) {
    if (handle >= c->byHandle.size()) return;
    const SignalId id = c->byHandle[handle];
    if (id == kNoSignal) return;

    Signal& s = c->store->mutableSignal(id);
    c->store->extendTimeRange(time);
    switch (s.kind()) {
        case SignalKind::Logic:
            s.appendLogic(time, std::string_view(reinterpret_cast<const char*>(value)));
            break;
        case SignalKind::Real: {
            double d;
            std::memcpy(&d, value, sizeof d);  // native doubles mode
            s.appendReal(time, d);
            break;
        }
        case SignalKind::String:
            s.appendText(time, std::string_view(reinterpret_cast<const char*>(value)));
            break;
    }
}

void addValueVarLen(Context* c, uint64_t time, fstHandle handle, const unsigned char* value, uint32_t len) {
    if (handle >= c->byHandle.size()) return;
    const SignalId id = c->byHandle[handle];
    if (id == kNoSignal) return;

    Signal& s = c->store->mutableSignal(id);
    c->store->extendTimeRange(time);
    const std::string_view v(reinterpret_cast<const char*>(value), len);
    if (s.kind() == SignalKind::String) s.appendText(time, v);
    else if (s.kind() == SignalKind::Logic) s.appendLogic(time, v);
}

// No exception may pass through the C code of the reader.
void onValue(void* user, uint64_t time, fstHandle handle, const unsigned char* value) {
    auto* c = static_cast<Context*>(user);
    if (c->stopped())
        return;
    try {
        addValue(c, time, handle, value);
    } catch (const std::exception&) {
        c->noMemory = true;
    }
}

void onValueVarLen(void* user, uint64_t time, fstHandle handle, const unsigned char* value, uint32_t len) {
    auto* c = static_cast<Context*>(user);
    if (c->stopped())
        return;
    try {
        addValueVarLen(c, time, handle, value, len);
    } catch (const std::exception&) {
        c->noMemory = true;
    }
}

struct Reader {
    fstReaderContext* r;
    ~Reader() {
        if (r != nullptr)
            fstReaderClose(r);
    }
};

Result<WaveStore> load(const std::string& path, const std::atomic<bool>* cancel) {
    const Reader reader{fstReaderOpen(path.c_str())};
    fstReaderContext* r = reader.r;
    if (r == nullptr) return Result<WaveStore>::failure("cannot open FST file (missing, unreadable or not finalised): " + path);

    WaveStore store;
    store.setTimescaleExponent(fstReaderGetTimescale(r));

    Context ctx;
    ctx.store = &store;
    ctx.cancel = cancel;
    ctx.byHandle.assign(static_cast<std::size_t>(fstReaderGetMaxHandle(r)) + 1, kNoSignal);

    ScopeId current = kRootScope;
    while (const fstHier* h = fstReaderIterateHier(r)) {
        switch (h->htyp) {
            case FST_HT_SCOPE:
                current = store.addScope(current, std::string(h->u.scope.name, h->u.scope.name_length), h->u.scope.typ);
                break;
            case FST_HT_UPSCOPE:
                if (current != kRootScope) current = store.scope(current).parent;
                break;
            case FST_HT_VAR: {
                const auto& v = h->u.var;
                std::string name(v.name, v.name_length);
                if (v.handle >= ctx.byHandle.size()) break;
                const SignalId existing = ctx.byHandle[v.handle];
                SignalId entry = kNoSignal;
                if (existing != kNoSignal) {
                    entry = store.addAlias(current, std::move(name), existing);
                } else {
                    const SignalKind k = kindForVarType(v.typ);
                    entry = ctx.byHandle[v.handle] = store.addSignal(current, std::move(name), k, v.length);
                }
                store.setDirection(entry, directionForVarDir(v.direction));
                break;
            }
            default:
                break;  // attributes (array groupings, source stems) are not needed for display
        }
    }

    fstReaderIterBlocksSetNativeDoublesOnCallback(r, 1);
    fstReaderSetFacProcessMaskAll(r);
    fstReaderIterBlocks2(r, onValue, onValueVarLen, &ctx, nullptr);

    if (ctx.noMemory)
        throw std::bad_alloc();
    if (ctx.stopped())
        return Result<WaveStore>::failure("reading " + path + " was cancelled");
    store.extendTimeRange(fstReaderGetStartTime(r));
    store.extendTimeRange(fstReaderGetEndTime(r));
    return store;
}

} // namespace

Result<WaveStore> loadFst(const std::string& path, const std::atomic<bool>* cancel) {
    try {
        return load(path, cancel);
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
    return Result<WaveStore>::failure("not enough memory to load " + path);
}

}  // namespace lvd::wave
