#pragma once

// ============================================================================
// Track 3: Stellaris v4.6.2 (9281) Trigger Lifecycle Load-Time Stability Guard
// ============================================================================
// Scoped strictly to Corona Borealis v4.6.2 (9281), ImageBase 0x140000000
// (TimeDateStamp=0x6b12a621, SizeOfImage=0x03a68000). Never active on v3.14
// (b9c5) or unrecognized binaries. Gated behind explicit INI/env options:
//   MTS_OPT_LOAD_GUARD=1          (master switch, default 0)
//   MTS_OPT_LOAD_GUARD_VALIDATE=1 (default 1 when master=1)
//   MTS_OPT_LOAD_GUARD_RESOLVE=1  (default 1 when master=1)
//
// Binary-verified on Stellaris v4.6.2 (9281):
//   1. ValidateAllTriggers (0x003DBA80, already detoured by S4A6d_TriggerMgrValidate):
//      - 0x01B67D00 (S2, 121 vtables): [parent+0x78] -> vt[1]
//      - 0x01B01980 (A4,   2 vtables): [parent+0xC8] -> vt[1]; if true [parent+0xD0] -> vt[17]
//        (A4 crash site 0x01B01A63: call qword ptr [rax+0x88])
//      - 0x01B84BF0 (sib,  3 vtables): ([parent+0x78] + 0x08) -> vt[1]
//      - 0x01B0E8E0 (sib,  2 vtables): [parent+0x230] -> vt[1]
//      - 0x01B4B010 (sib,  1 vtable ): [parent+0x450] -> vt[1]
//      - 0x01BD2920 (sib,  1 vtable ): [parent+0x78] -> vt[1]
//      - 0x01BFBB80 (bonus,4 vtables): if [parent+0x480] != 0, [parent+0x458] -> vt[1]
//   2. ResolveAllTriggers (0x003DBAF0) + CTrigger::~CTrigger (0x003DC710):
//      - Swaps m_PendingTriggers (mgr+0x28) into a stack-local table during up to 10 passes,
//        invokes vt[13] (+0x68), then copies surviving entries into m_ResolvedTriggers (mgr+0x08).
//      - ~CTrigger only unlinks from mgr+0x08 and mgr+0x28, never the stack-local table.
//      - Per-pass TombstoneSet records triggers destroyed during vt[13] (including cascading
//        dtors), skipping both vt[13] invocation and m_ResolvedTriggers insertion for stale
//        pointers while clearing between passes so recycled addresses remain valid.
//
// NOTE: Boot-Sim-1216/I2, K8, and Delivery-1219/M2g crash at 0x01BBC8E3 (inside 0x01BBC890),
// which reads [rdi+0x38] from a separate global array ([0x03357608]+0x58) reached indirectly
// via CScriptedTrigger::Resolve (0x01B01AE0). It is NOT masked here.
//
// SEH discipline: narrow EXCEPTION_ACCESS_VIOLATION-only __try/__except around pointer probes
// only. Never catches faults inside game virtual methods.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace mts::load_guard {

// Verified v4.6.2 (9281) RVAs
namespace rva {
inline constexpr uint32_t kValidateAllTriggers   = 0x003DBA80u;
inline constexpr uint32_t kResolveAllTriggers    = 0x003DBAF0u;
inline constexpr uint32_t kTriggerDtor           = 0x003DC710u;

// Internal helpers called directly by ResolveAllTriggers (never hooked)
inline constexpr uint32_t kResolveInitA          = 0x003DB7D0u;
inline constexpr uint32_t kResolveEffects        = 0x009330A0u;
inline constexpr uint32_t kGetEmptyTrigBuckets   = 0x003DFB20u;
inline constexpr uint32_t kTrigSetInsert         = 0x003E06A0u;
inline constexpr uint32_t kOperatorDelete        = 0x021ECDDCu;

// ValidateAllTriggers leaf / nested targets (intercepted inside S4A6d, zero extra hooks)
inline constexpr uint32_t kA4ScriptedValidate    = 0x01B01980u; // 2 vtables
inline constexpr uint32_t kSib1B0E8E0            = 0x01B0E8E0u; // 2 vtables
inline constexpr uint32_t kSib1B4B010            = 0x01B4B010u; // 1 vtable
inline constexpr uint32_t kS2NestedValidate      = 0x01B67D00u; // 121 vtables
inline constexpr uint32_t kSib1B84BF0            = 0x01B84BF0u; // 3 vtables
inline constexpr uint32_t kSib1BD2920            = 0x01BD2920u; // 1 vtable
inline constexpr uint32_t kSib1BFBB80            = 0x01BFBB80u; // 4 vtables (conditional)

inline constexpr uint32_t kMinGuardedValidateRva = kA4ScriptedValidate;
inline constexpr uint32_t kMaxGuardedValidateRva = kSib1BFBB80;

// CTriggerManager Robin-Hood hash set offsets (verified in 0x003DBA80 / 0x003DBAF0 / 0x003DC710)
inline constexpr size_t   kMgrResolvedSetOff     = 0x08u; // +0x10 data, +0x18 count, +0x1C mask, +0x20 extra
inline constexpr size_t   kMgrPendingSetOff      = 0x28u; // +0x30 data, +0x38 count, +0x3C mask, +0x40 extra
inline constexpr size_t   kSetBucketsOff         = 0x08u;
inline constexpr size_t   kSetCountOff           = 0x10u;
inline constexpr size_t   kSetMaskOff            = 0x14u;
inline constexpr size_t   kSetExtraOff           = 0x18u;
inline constexpr size_t   kBucketStride          = 0x10u;
inline constexpr size_t   kBucketActiveOff       = 0x04u;
inline constexpr size_t   kBucketPtrOff          = 0x08u;
inline constexpr int32_t  kMaxResolvePasses      = 10;
} // namespace rva

// Verified 12-byte prologue signatures (both steal exactly 5 bytes: `48 89 5c 24 18`,
// `mov [rsp+0x18], rbx` -- zero short jumps, zero ret, zero RIP-relative operands).
inline constexpr uint8_t kSigResolveAllTriggers[12] = {
    0x48, 0x89, 0x5c, 0x24, 0x18, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55
};
inline constexpr uint8_t kSigTriggerDtor[12] = {
    0x48, 0x89, 0x5c, 0x24, 0x18, 0x57, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b
};

struct VerifyEntry {
    const char*    name;
    uint32_t       rva;
    const uint8_t* expected_bytes;
    size_t         len;
};

inline constexpr VerifyEntry kVerifyEntries[] = {
    { "LG1_ResolveAllTriggers", rva::kResolveAllTriggers, kSigResolveAllTriggers, sizeof(kSigResolveAllTriggers) },
    { "LG2_TriggerDtor",        rva::kTriggerDtor,        kSigTriggerDtor,        sizeof(kSigTriggerDtor)        },
};

enum class Status : unsigned {
    ok = 0,
    missing_object,
    missing_table,
    unreadable_table,
    invalid_method,
    unreadable_reference
};

enum class SiteId : size_t {
    S2_1B67D00 = 0,
    A4_1B01980_A,
    A4_1B01980_B,
    Sib_1B84BF0,
    Sib_1B0E8E0,
    Sib_1B4B010,
    Sib_1BD2920,
    Sib_1BFBB80,
    Count
};

inline const char* site_name(SiteId id) noexcept {
    switch (id) {
        case SiteId::S2_1B67D00:   return "s2_1b67d00";
        case SiteId::A4_1B01980_A: return "a4_1b01980_a";
        case SiteId::A4_1B01980_B: return "a4_1b01980_b";
        case SiteId::Sib_1B84BF0:  return "sib_1b84bf0";
        case SiteId::Sib_1B0E8E0:  return "sib_1b0e8e0";
        case SiteId::Sib_1B4B010:  return "sib_1b4b010";
        case SiteId::Sib_1BD2920:  return "sib_1bd2920";
        case SiteId::Sib_1BFBB80:  return "sib_1bfbb80";
        default:                   return "unknown";
    }
}

using OtherCodeFn = bool (*)(uintptr_t) noexcept;

inline bool readable_table(uintptr_t table, size_t slot_index) noexcept {
    if (table < 0x10000u || (table & 7u) != 0u) return false;
    if (slot_index > (UINTPTR_MAX / sizeof(uintptr_t)) - 1u) return false;
    const size_t required = (slot_index + 1u) * sizeof(uintptr_t);
    if (table > UINTPTR_MAX - required) return false;

    MEMORY_BASIC_INFORMATION page{};
    if (VirtualQuery(reinterpret_cast<const void*>(table), &page, sizeof(page)) != sizeof(page)) {
        return false;
    }
    if (page.State != MEM_COMMIT || (page.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0u) {
        return false;
    }
    const uintptr_t base = reinterpret_cast<uintptr_t>(page.BaseAddress);
    if (table < base) return false;
    const size_t off = table - base;
    if (off > page.RegionSize || page.RegionSize - off < required) {
        return false;
    }
    constexpr DWORD kReadMask =
        PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
        PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    return (page.Protect & kReadMask) != 0u;
}

inline Status validate_child_vslot(
    const void* parent,
    size_t      child_ptr_off,
    size_t      subobj_off,
    size_t      slot_index,
    uintptr_t   ro_lo,
    uintptr_t   ro_hi,
    uintptr_t   code_lo,
    uintptr_t   code_hi,
    OtherCodeFn other_image_code) noexcept
{
    if (!parent) return Status::missing_object;
    if (slot_index > (UINTPTR_MAX / sizeof(uintptr_t)) - 1u) return Status::unreadable_table;
    const size_t required = (slot_index + 1u) * sizeof(uintptr_t);

    uintptr_t table = 0;
    uintptr_t method = 0;
    __try {
        const uintptr_t child = *reinterpret_cast<const uintptr_t*>(
            static_cast<const uint8_t*>(parent) + child_ptr_off);
        if (child == 0u || (child & 7u) != 0u) {
            return Status::missing_object;
        }
        if (subobj_off != 0u && child > UINTPTR_MAX - subobj_off) {
            return Status::unreadable_reference;
        }
        const uintptr_t obj = child + subobj_off;
        if ((obj & 7u) != 0u) {
            return Status::missing_object;
        }
        table = *reinterpret_cast<const uintptr_t*>(obj);
        if (table == 0u || (table & 7u) != 0u) {
            return Status::missing_table;
        }
        const bool own = (ro_lo != 0u && table >= ro_lo && table < ro_hi && (ro_hi - table) >= required);
        if (!own && !readable_table(table, slot_index)) {
            return Status::unreadable_table;
        }
        method = reinterpret_cast<const uintptr_t*>(table)[slot_index];
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION
                    ? EXCEPTION_EXECUTE_HANDLER
                    : EXCEPTION_CONTINUE_SEARCH)
    {
        return Status::unreadable_reference;
    }

    if (method != 0u &&
        ((code_lo != 0u && method >= code_lo && method < code_hi) ||
         (other_image_code != nullptr && other_image_code(method))))
    {
        return Status::ok;
    }
    return Status::invalid_method;
}

inline Status validate_conditional_child_vslot(
    const void* parent,
    size_t      cond_qword_off,
    size_t      child_ptr_off,
    size_t      slot_index,
    uintptr_t   ro_lo,
    uintptr_t   ro_hi,
    uintptr_t   code_lo,
    uintptr_t   code_hi,
    OtherCodeFn other_image_code) noexcept
{
    if (!parent) return Status::missing_object;
    uintptr_t flag = 0;
    __try {
        flag = *reinterpret_cast<const uintptr_t*>(
            static_cast<const uint8_t*>(parent) + cond_qword_off);
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION
                    ? EXCEPTION_EXECUTE_HANDLER
                    : EXCEPTION_CONTINUE_SEARCH)
    {
        return Status::unreadable_reference;
    }
    if (flag == 0u) return Status::ok;
    return validate_child_vslot(
        parent, child_ptr_off, 0u, slot_index, ro_lo, ro_hi, code_lo, code_hi, other_image_code);
}

// Per-pass local counters (flushed once per ValidateAllTriggers call -> zero per-item atomics)
struct ValidatePassCounters {
    uint64_t checked[static_cast<size_t>(SiteId::Count)] = {};
    uint64_t invalid[static_cast<size_t>(SiteId::Count)] = {};
    uint64_t a4_b_missing_null = 0;
};

struct ValidateCheckResult {
    bool   allow_call   = true;
    SiteId failed_site  = SiteId::S2_1B67D00;
    Status status       = Status::ok;
    bool   a4_b_is_null = false;
};

// Inspect a single ValidateAllTriggers target before invoking trig->vt[12](trig).
// Returns allow_call=true immediately in one range compare for the ~1,170 unguarded vtables.
inline ValidateCheckResult check_validate_target(
    const void*           trig,
    uintptr_t             fn_va,
    uintptr_t             exe_base,
    uintptr_t             ro_lo,
    uintptr_t             ro_hi,
    uintptr_t             code_lo,
    uintptr_t             code_hi,
    OtherCodeFn           other_image_code,
    ValidatePassCounters& pass) noexcept
{
    ValidateCheckResult out{};
    if (exe_base == 0u || fn_va < exe_base) return out;
    const uintptr_t rel = fn_va - exe_base;
    if (rel < rva::kMinGuardedValidateRva || rel > rva::kMaxGuardedValidateRva) {
        return out;
    }

    auto record_single = [&](SiteId sid, Status st) noexcept {
        const size_t i = static_cast<size_t>(sid);
        ++pass.checked[i];
        if (st != Status::ok) {
            ++pass.invalid[i];
            out.allow_call  = false;
            out.failed_site = sid;
            out.status      = st;
        }
    };

    switch (static_cast<uint32_t>(rel)) {
        case rva::kS2NestedValidate:
            record_single(
                SiteId::S2_1B67D00,
                validate_child_vslot(trig, 0x78u, 0u, 1u, ro_lo, ro_hi, code_lo, code_hi, other_image_code));
            return out;

        case rva::kA4ScriptedValidate: {
            const Status sa = validate_child_vslot(
                trig, 0xC8u, 0u, 1u, ro_lo, ro_hi, code_lo, code_hi, other_image_code);
            record_single(SiteId::A4_1B01980_A, sa);
            if (sa != Status::ok) return out;

            const Status sb = validate_child_vslot(
                trig, 0xD0u, 0u, 17u, ro_lo, ro_hi, code_lo, code_hi, other_image_code);
            const size_t bi = static_cast<size_t>(SiteId::A4_1B01980_B);
            ++pass.checked[bi];
            if (sb != Status::ok) {
                ++pass.invalid[bi];
                out.allow_call  = false;
                out.failed_site = SiteId::A4_1B01980_B;
                out.status      = sb;
                if (sb == Status::missing_object) {
                    // Check whether [trig+0xD0] is strictly nullptr (can happen if Resolve returned early)
                    __try {
                        const uintptr_t ptr_b = *reinterpret_cast<const uintptr_t*>(
                            static_cast<const uint8_t*>(trig) + 0xD0u);
                        if (ptr_b == 0u) {
                            out.a4_b_is_null = true;
                            ++pass.a4_b_missing_null;
                        }
                    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION
                                    ? EXCEPTION_EXECUTE_HANDLER
                                    : EXCEPTION_CONTINUE_SEARCH)
                    {
                    }
                }
            }
            return out;
        }

        case rva::kSib1B84BF0:
            // Verified: mov rcx, [rcx+0x78]; add rcx, 0x08; mov rax, [rcx]; jmp [rax+0x08]
            record_single(
                SiteId::Sib_1B84BF0,
                validate_child_vslot(trig, 0x78u, 0x08u, 1u, ro_lo, ro_hi, code_lo, code_hi, other_image_code));
            return out;

        case rva::kSib1B0E8E0:
            record_single(
                SiteId::Sib_1B0E8E0,
                validate_child_vslot(trig, 0x230u, 0u, 1u, ro_lo, ro_hi, code_lo, code_hi, other_image_code));
            return out;

        case rva::kSib1B4B010:
            record_single(
                SiteId::Sib_1B4B010,
                validate_child_vslot(trig, 0x450u, 0u, 1u, ro_lo, ro_hi, code_lo, code_hi, other_image_code));
            return out;

        case rva::kSib1BD2920:
            record_single(
                SiteId::Sib_1BD2920,
                validate_child_vslot(trig, 0x78u, 0u, 1u, ro_lo, ro_hi, code_lo, code_hi, other_image_code));
            return out;

        case rva::kSib1BFBB80:
            // Verified: if [rcx+0x480] != 0 -> [rcx+0x458]->vt[1]
            record_single(
                SiteId::Sib_1BFBB80,
                validate_conditional_child_vslot(
                    trig, 0x480u, 0x458u, 1u, ro_lo, ro_hi, code_lo, code_hi, other_image_code));
            return out;

        default:
            return out;
    }
}

// Exact FNV-1a 32-bit pointer hash matching 0x003DBBF3..0x003DBC62 byte-for-byte.
inline uint32_t fnv1a_ptr_hash(uintptr_t ptr_val) noexcept {
    uint8_t b[8]{};
    std::memcpy(b, &ptr_val, sizeof(b));
    uint32_t h = (static_cast<uint32_t>(b[0]) ^ 0x811c9dc5u) * 0x01000193u;
    for (size_t i = 1; i < 8u; ++i) {
        h = (h ^ static_cast<uint32_t>(b[i])) * 0x01000193u;
    }
    return h;
}

// Allocator-independent open-addressed pointer hash set (VirtualAlloc-backed so recording
// inside CTrigger::~CTrigger never re-enters CRT / mimalloc heap locks).
class TombstoneSet {
public:
    static constexpr size_t kInitialCap = 1024u;

    TombstoneSet() noexcept = default;
    TombstoneSet(const TombstoneSet&) = delete;
    TombstoneSet& operator=(const TombstoneSet&) = delete;

    ~TombstoneSet() noexcept { release(); }

    void clear() noexcept {
        if (slots_ && count_ > 0u) {
            std::memset(slots_, 0, cap_ * sizeof(uintptr_t));
        }
        count_ = 0u;
        overflow_ = false;
    }

    void release() noexcept {
        if (slots_) {
            VirtualFree(slots_, 0, MEM_RELEASE);
            slots_ = nullptr;
        }
        cap_ = 0u;
        count_ = 0u;
        overflow_ = false;
    }

    bool insert(uintptr_t key) noexcept {
        if (key == 0u) return false;
        if (!slots_) {
            if (!grow(kInitialCap)) {
                overflow_ = true;
                return false;
            }
        } else if ((count_ + 1u) * 2u > cap_) {
            if (cap_ > (SIZE_MAX / 2u) / sizeof(uintptr_t) || !grow(cap_ * 2u)) {
                overflow_ = true;
                return false;
            }
        }
        const size_t mask = cap_ - 1u;
        size_t idx = hash_idx(key) & mask;
        for (;;) {
            const uintptr_t cur = slots_[idx];
            if (cur == key) return true;
            if (cur == 0u) {
                slots_[idx] = key;
                ++count_;
                return true;
            }
            idx = (idx + 1u) & mask;
        }
    }

    bool contains(uintptr_t key) const noexcept {
        if (key == 0u || !slots_ || count_ == 0u) return false;
        const size_t mask = cap_ - 1u;
        size_t idx = hash_idx(key) & mask;
        for (;;) {
            const uintptr_t cur = slots_[idx];
            if (cur == key) return true;
            if (cur == 0u) return false;
            idx = (idx + 1u) & mask;
        }
    }

    size_t size() const noexcept { return count_; }
    size_t capacity() const noexcept { return cap_; }
    bool   overflowed() const noexcept { return overflow_; }

private:
    static inline size_t hash_idx(uintptr_t x) noexcept {
        x ^= x >> 33;
        x *= 0xff51afd7ed558ccdULL;
        x ^= x >> 33;
        x *= 0xc4ceb9fe1a85ec53ULL;
        x ^= x >> 33;
        return static_cast<size_t>(x);
    }

    bool grow(size_t new_cap) noexcept {
        void* mem = VirtualAlloc(
            nullptr, new_cap * sizeof(uintptr_t), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!mem) return false;
        auto* next = static_cast<uintptr_t*>(mem);
        const size_t new_mask = new_cap - 1u;
        if (slots_) {
            for (size_t i = 0; i < cap_; ++i) {
                const uintptr_t k = slots_[i];
                if (k == 0u) continue;
                size_t j = hash_idx(k) & new_mask;
                while (next[j] != 0u) j = (j + 1u) & new_mask;
                next[j] = k;
            }
            VirtualFree(slots_, 0, MEM_RELEASE);
        }
        slots_ = next;
        cap_   = new_cap;
        return true;
    }

    uintptr_t* slots_    = nullptr;
    size_t     cap_      = 0u;
    size_t     count_    = 0u;
    bool       overflow_ = false;
};

struct ResolveCallbacks {
    void* (*get_empty_buckets)() noexcept = nullptr;
    void  (*insert_resolved)(void* resolved_set, void* out_res, uint32_t hash, void* const* ptr_addr) noexcept = nullptr;
    void  (*free_buckets)(void* buf) noexcept = nullptr;
    void  (*invoke_resolve)(void* trig) noexcept = nullptr;
    void  (*on_depth_warning)(int32_t max_passes, int32_t pending_left, int32_t resolved_cnt) noexcept = nullptr;
};

struct ResolveRunStats {
    uint64_t passes         = 0;
    uint64_t checked        = 0;
    uint64_t skipped_call   = 0;
    uint64_t skipped_insert = 0;
    uint64_t invalid_vt     = 0;
    uint64_t depth_warnings = 0;
    uint64_t overflowed     = 0;
};

// Pure, unit-testable multi-pass ResolveAllTriggers core matching 0x003DBB14..0x003DBD6D,
// enhanced with per-pass tombstone filtering so triggers destroyed during vt[13] are neither
// invoked later in the same pass nor copied dead into m_ResolvedTriggers (mgr+0x08).
inline ResolveRunStats run_resolve_all_core(
    uint8_t*                mgr_bytes,
    TombstoneSet&           tombstones,
    uintptr_t               ro_lo,
    uintptr_t               ro_hi,
    uintptr_t               code_lo,
    uintptr_t               code_hi,
    OtherCodeFn             other_image_code,
    const ResolveCallbacks& cb) noexcept
{
    ResolveRunStats stats{};
    if (!mgr_bytes || !cb.get_empty_buckets || !cb.insert_resolved || !cb.invoke_resolve) {
        return stats;
    }

    uint8_t* const resolved_set = mgr_bytes + rva::kMgrResolvedSetOff;
    uint8_t* const pending_set  = mgr_bytes + rva::kMgrPendingSetOff;

    void* const sentinel_empty = cb.get_empty_buckets();
    void*       empty_buckets  = sentinel_empty;
    int32_t     empty_mask     = 0;
    uint8_t     empty_extra    = 0;

    int32_t passes_left = rva::kMaxResolvePasses;
    while (*reinterpret_cast<const int32_t*>(pending_set + rva::kSetCountOff) > 0) {
        // Swap m_PendingTriggers into local variables and replace with empty reusable buffer
        uint8_t* const local_buckets = *reinterpret_cast<uint8_t* const*>(pending_set + rva::kSetBucketsOff);
        const int32_t  local_mask    = *reinterpret_cast<const int32_t*>(pending_set + rva::kSetMaskOff);
        const uint8_t  local_extra   = pending_set[rva::kSetExtraOff];

        *reinterpret_cast<void**>(pending_set + rva::kSetBucketsOff)   = empty_buckets;
        *reinterpret_cast<int32_t*>(pending_set + rva::kSetCountOff)   = 0;
        *reinterpret_cast<int32_t*>(pending_set + rva::kSetMaskOff)    = empty_mask;
        pending_set[rva::kSetExtraOff]                                 = empty_extra;

        if (!local_buckets) {
            break;
        }

        // Fresh tombstone set per pass: prevents stale freed addresses from blocking a newly
        // allocated live trigger created at the same address for pass K+1.
        tombstones.clear();
        ++stats.passes;

        const int64_t end_slots = static_cast<int64_t>(local_mask) + static_cast<int64_t>(local_extra) + 1LL;
        if (end_slots > 0) {
            // Loop 1: invoke vt[13] (+0x68) on each active, non-destroyed trigger
            for (int64_t i = 0; i < end_slots; ++i) {
                uint8_t* const slot = local_buckets + i * static_cast<int64_t>(rva::kBucketStride);
                if (slot[rva::kBucketActiveOff] == 0u) continue;
                void* const trig = *reinterpret_cast<void* const*>(slot + rva::kBucketPtrOff);
                ++stats.checked;

                const uintptr_t tval = reinterpret_cast<uintptr_t>(trig);
                if (tval == 0u || (tval & 7u) != 0u) {
                    slot[rva::kBucketActiveOff] = 0u;
                    ++stats.invalid_vt;
                    continue;
                }
                if (tombstones.contains(tval)) {
                    slot[rva::kBucketActiveOff] = 0u;
                    ++stats.skipped_call;
                    continue;
                }

                // Minimal vtable[13] safety check (zero VirtualQuery for game .rdata/.text)
                uintptr_t vt = 0, fn13 = 0;
                bool vt_ok = false;
                __try {
                    vt = *reinterpret_cast<const uintptr_t*>(trig);
                    if (vt != 0u && (vt & 7u) == 0u) {
                        constexpr size_t kReq13 = 14u * sizeof(uintptr_t);
                        const bool own_ro = (ro_lo != 0u && vt >= ro_lo && vt < ro_hi && (ro_hi - vt) >= kReq13);
                        if (own_ro || readable_table(vt, 13u)) {
                            fn13 = reinterpret_cast<const uintptr_t*>(vt)[13];
                            vt_ok = true;
                        }
                    }
                } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION
                                ? EXCEPTION_EXECUTE_HANDLER
                                : EXCEPTION_CONTINUE_SEARCH)
                {
                    vt_ok = false;
                }
                if (!vt_ok || fn13 == 0u ||
                    !((code_lo != 0u && fn13 >= code_lo && fn13 < code_hi) ||
                      (other_image_code != nullptr && other_image_code(fn13))))
                {
                    slot[rva::kBucketActiveOff] = 0u;
                    ++stats.invalid_vt;
                    continue;
                }

                cb.invoke_resolve(trig);
            }

            // Loop 2: insert surviving active triggers into m_ResolvedTriggers (mgr+0x08)
            for (int64_t i = 0; i < end_slots; ++i) {
                uint8_t* const slot = local_buckets + i * static_cast<int64_t>(rva::kBucketStride);
                if (slot[rva::kBucketActiveOff] == 0u) continue;
                void* const trig = *reinterpret_cast<void* const*>(slot + rva::kBucketPtrOff);
                const uintptr_t tval = reinterpret_cast<uintptr_t>(trig);
                if (tval == 0u || tombstones.contains(tval)) {
                    slot[rva::kBucketActiveOff] = 0u;
                    ++stats.skipped_insert;
                    continue;
                }
                alignas(16) uint8_t out_res[32]{};
                const uint32_t h = fnv1a_ptr_hash(tval);
                cb.insert_resolved(resolved_set, out_res, h,
                                   reinterpret_cast<void* const*>(slot + rva::kBucketPtrOff));
            }

            // Clear all active flags strictly before sentinel at [end_slots]
            for (int64_t i = 0; i < end_slots; ++i) {
                local_buckets[i * static_cast<int64_t>(rva::kBucketStride) + rva::kBucketActiveOff] = 0u;
            }
        }

        if (tombstones.overflowed()) {
            ++stats.overflowed;
        }

        empty_buckets = local_buckets;
        empty_mask    = local_mask;
        empty_extra   = local_extra;

        const int32_t pending_now = *reinterpret_cast<const int32_t*>(pending_set + rva::kSetCountOff);
        if (pending_now <= 0) {
            break;
        }
        --passes_left;
        if (passes_left <= 0) {
            ++stats.depth_warnings;
            if (cb.on_depth_warning) {
                const int32_t resolved_cnt = *reinterpret_cast<const int32_t*>(resolved_set + rva::kSetCountOff);
                cb.on_depth_warning(rva::kMaxResolvePasses, pending_now, resolved_cnt);
            }
            break;
        }
    }

    tombstones.clear();
    if (empty_buckets && empty_buckets != sentinel_empty && cb.free_buckets) {
        cb.free_buckets(empty_buckets);
    }
    return stats;
}

// Persistent telemetry snapshot (exported into opt_s4_ai stats/JSON)
struct TelemetrySnapshot {
    bool     enabled                = false;
    bool     validate_enabled       = false;
    bool     resolve_hooked         = false;
    bool     dtor_hooked            = false;
    uint64_t site_checked[static_cast<size_t>(SiteId::Count)] = {};
    uint64_t site_invalid[static_cast<size_t>(SiteId::Count)] = {};
    uint64_t a4_b_missing_null      = 0;
    uint64_t resolve_passes         = 0;
    uint64_t resolve_checked        = 0;
    uint64_t resolve_skipped_call   = 0;
    uint64_t resolve_skipped_insert = 0;
    uint64_t resolve_invalid_vt     = 0;
    uint64_t resolve_depth_warnings = 0;
    uint64_t resolve_overflowed     = 0;
    uint64_t dtor_recorded          = 0;
};

struct TelemetryAtomics {
    std::atomic<uint64_t> site_checked[static_cast<size_t>(SiteId::Count)]{};
    std::atomic<uint64_t> site_invalid[static_cast<size_t>(SiteId::Count)]{};
    std::atomic<uint64_t> a4_b_missing_null{0};
    std::atomic<uint64_t> resolve_passes{0};
    std::atomic<uint64_t> resolve_checked{0};
    std::atomic<uint64_t> resolve_skipped_call{0};
    std::atomic<uint64_t> resolve_skipped_insert{0};
    std::atomic<uint64_t> resolve_invalid_vt{0};
    std::atomic<uint64_t> resolve_depth_warnings{0};
    std::atomic<uint64_t> resolve_overflowed{0};
    std::atomic<uint64_t> dtor_recorded{0};

    void flush_validate_pass(const ValidatePassCounters& p) noexcept {
        for (size_t i = 0; i < static_cast<size_t>(SiteId::Count); ++i) {
            if (p.checked[i]) site_checked[i].fetch_add(p.checked[i], std::memory_order_relaxed);
            if (p.invalid[i]) site_invalid[i].fetch_add(p.invalid[i], std::memory_order_relaxed);
        }
        if (p.a4_b_missing_null) {
            a4_b_missing_null.fetch_add(p.a4_b_missing_null, std::memory_order_relaxed);
        }
    }

    void flush_resolve_run(const ResolveRunStats& s) noexcept {
        if (s.passes)         resolve_passes.fetch_add(s.passes, std::memory_order_relaxed);
        if (s.checked)        resolve_checked.fetch_add(s.checked, std::memory_order_relaxed);
        if (s.skipped_call)   resolve_skipped_call.fetch_add(s.skipped_call, std::memory_order_relaxed);
        if (s.skipped_insert) resolve_skipped_insert.fetch_add(s.skipped_insert, std::memory_order_relaxed);
        if (s.invalid_vt)     resolve_invalid_vt.fetch_add(s.invalid_vt, std::memory_order_relaxed);
        if (s.depth_warnings) resolve_depth_warnings.fetch_add(s.depth_warnings, std::memory_order_relaxed);
        if (s.overflowed)     resolve_overflowed.fetch_add(s.overflowed, std::memory_order_relaxed);
    }

    TelemetrySnapshot snapshot(bool enabled, bool validate_on, bool resolve_ok, bool dtor_ok) const noexcept {
        TelemetrySnapshot out{};
        out.enabled          = enabled;
        out.validate_enabled = validate_on;
        out.resolve_hooked   = resolve_ok;
        out.dtor_hooked      = dtor_ok;
        for (size_t i = 0; i < static_cast<size_t>(SiteId::Count); ++i) {
            out.site_checked[i] = site_checked[i].load(std::memory_order_relaxed);
            out.site_invalid[i] = site_invalid[i].load(std::memory_order_relaxed);
        }
        out.a4_b_missing_null      = a4_b_missing_null.load(std::memory_order_relaxed);
        out.resolve_passes         = resolve_passes.load(std::memory_order_relaxed);
        out.resolve_checked        = resolve_checked.load(std::memory_order_relaxed);
        out.resolve_skipped_call   = resolve_skipped_call.load(std::memory_order_relaxed);
        out.resolve_skipped_insert = resolve_skipped_insert.load(std::memory_order_relaxed);
        out.resolve_invalid_vt     = resolve_invalid_vt.load(std::memory_order_relaxed);
        out.resolve_depth_warnings = resolve_depth_warnings.load(std::memory_order_relaxed);
        out.resolve_overflowed     = resolve_overflowed.load(std::memory_order_relaxed);
        out.dtor_recorded          = dtor_recorded.load(std::memory_order_relaxed);
        return out;
    }

    void reset() noexcept {
        for (size_t i = 0; i < static_cast<size_t>(SiteId::Count); ++i) {
            site_checked[i].store(0, std::memory_order_relaxed);
            site_invalid[i].store(0, std::memory_order_relaxed);
        }
        a4_b_missing_null.store(0, std::memory_order_relaxed);
        resolve_passes.store(0, std::memory_order_relaxed);
        resolve_checked.store(0, std::memory_order_relaxed);
        resolve_skipped_call.store(0, std::memory_order_relaxed);
        resolve_skipped_insert.store(0, std::memory_order_relaxed);
        resolve_invalid_vt.store(0, std::memory_order_relaxed);
        resolve_depth_warnings.store(0, std::memory_order_relaxed);
        resolve_overflowed.store(0, std::memory_order_relaxed);
        dtor_recorded.store(0, std::memory_order_relaxed);
    }
};

} // namespace mts::load_guard
