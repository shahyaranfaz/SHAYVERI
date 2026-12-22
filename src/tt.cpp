#include "tt.h"

#include <algorithm>
#include <bit>
#include <limits>
#include <memory>

namespace SHAYVERI {

TranspositionTable TT;
static thread_local TTEntry probe_scratch;

namespace {

constexpr U64 PRESENT_BIT = 1ULL << 63;
constexpr U64 AGE_MASK = 0xFFULL;
constexpr U64 KEY_MASK = ~(PRESENT_BIT | AGE_MASK);
constexpr U64 MOVE_MASK = (1ULL << 17) - 1;

U64 pack_payload(int score, int eval, int depth, TTFlag flag,
                 Move best, bool has_eval) {
    const I16 packed_score = static_cast<I16>(
        std::clamp(score, static_cast<int>(std::numeric_limits<I16>::min()),
                  static_cast<int>(std::numeric_limits<I16>::max())));
    const I16 packed_eval = static_cast<I16>(
        std::clamp(eval, static_cast<int>(std::numeric_limits<I16>::min()),
                  static_cast<int>(std::numeric_limits<I16>::max())));
    const U8 packed_depth =
        static_cast<U8>(std::clamp(depth, -1, 127) + 1);

    return static_cast<U16>(packed_score)
         | (static_cast<U64>(static_cast<U16>(packed_eval)) << 16)
         | ((static_cast<U64>(best) & MOVE_MASK) << 32)
         | (static_cast<U64>(packed_depth) << 49)
         | (static_cast<U64>(flag) << 57)
         | (static_cast<U64>(has_eval ? 1 : 0) << 59);
}

TTEntry unpack_entry(U64 key, U64 key_age, U64 payload) {
    TTEntry entry;
    entry.key = key;
    entry.score = static_cast<I16>(payload & 0xFFFFULL);
    entry.eval = static_cast<I16>((payload >> 16) & 0xFFFFULL);
    entry.best = static_cast<Move>((payload >> 32) & MOVE_MASK);
    entry.depth = static_cast<I8>(((payload >> 49) & 0xFFULL) - 1);
    entry.flag = static_cast<U8>((payload >> 57) & 0x3ULL);
    entry.has_eval = ((payload >> 59) & 1ULL) != 0;
    entry.age = static_cast<U8>(key_age & AGE_MASK);
    return entry;
}

U64 publication_value(U64 key, U8 age, unsigned index_bits) {
    return PRESENT_BIT | ((key >> index_bits) << 8) | age;
}

bool publication_matches(U64 key_age, U64 key, unsigned index_bits) {
    return (key_age & KEY_MASK)
        == (publication_value(key, 0, index_bits) & KEY_MASK);
}

// Slots are lockless. The key word holds publication ^ payload, so words from two
// different writes decode to a foreign key and read as a miss. Only payloads that
// differ solely in the low score byte can slip through, landing in the age bits.
U64 load_slot(const TTSlot &slot, U64 &payload) {
    const U64 key_age = slot.key_age.load(std::memory_order_relaxed);
    payload = slot.payload.load(std::memory_order_relaxed);
    return key_age ^ payload;
}

void publish_slot(TTSlot &slot, const TTEntry &entry, unsigned index_bits) {
    const U64 payload = pack_payload(
        entry.score, entry.eval, entry.depth,
        static_cast<TTFlag>(entry.flag), entry.best, entry.has_eval);
    slot.key_age.store(
        publication_value(entry.key, entry.age, index_bits) ^ payload,
        std::memory_order_relaxed);
    slot.payload.store(payload, std::memory_order_relaxed);
}

bool read_slot(const TTSlot &slot, U64 key, unsigned index_bits,
               TTEntry &entry) {
    U64 payload;
    const U64 publication = load_slot(slot, payload);
    if ((publication & PRESENT_BIT) == 0
        || !publication_matches(publication, key, index_bits))
        return false;
    entry = unpack_entry(key, publication, payload);
    return true;
}

SIZE_T round_down_power2(SIZE_T n) {
    SIZE_T p = 1;
    while ((p << 1) <= n) p <<= 1;
    return p;
}

} // namespace

void TranspositionTable::resize(SIZE_T mb) {
    const SIZE_T bytes = mb * 1024ULL * 1024ULL;
    SIZE_T n = round_down_power2(bytes / sizeof(TTBucket));
    if (n < 1024) n = 1024;

    table = std::make_unique<TTBucket[]>(n);
    bucket_count = n;
    mask = n - 1;
    index_bits = std::countr_zero(bucket_count);
    generation.store(0, std::memory_order_relaxed);
}

void TranspositionTable::clear() {
    if (!table) return;
    for (SIZE_T i = 0; i < bucket_count; ++i) {
        for (TTSlot &slot : table[i].entries) {
            slot.key_age.store(0, std::memory_order_relaxed);
            slot.payload.store(0, std::memory_order_relaxed);
        }
    }
    generation.store(0, std::memory_order_relaxed);
}

void TranspositionTable::new_search() {
    generation.fetch_add(1, std::memory_order_relaxed);
}

void TranspositionTable::prefetch(U64 key) const {
    if (!table || bucket_count == 0) return;
    __builtin_prefetch(&table[static_cast<SIZE_T>(key) & mask], 0, 1);
}

int TranspositionTable::hashfull() const {
    if (!table || bucket_count == 0) return 0;

    constexpr SIZE_T SAMPLE_SLOTS = 1000;
    const SIZE_T slots = std::min(
        SAMPLE_SLOTS, bucket_count * static_cast<SIZE_T>(TT_BUCKET_SIZE));
    const U8 age = generation.load(std::memory_order_relaxed);
    SIZE_T occupied = 0;

    for (SIZE_T i = 0; i < slots; ++i) {
        const TTSlot &slot = table[i / TT_BUCKET_SIZE].entries[i % TT_BUCKET_SIZE];
        U64 payload;
        const U64 publication = load_slot(slot, payload);
        if ((publication & PRESENT_BIT) != 0
            && static_cast<U8>(publication & AGE_MASK) == age)
            ++occupied;
    }

    return static_cast<int>(occupied * 1000 / slots);
}

const TTEntry *TranspositionTable::probe(U64 key) const {
    if (!table || bucket_count == 0 || key == 0) return nullptr;

    const TTBucket &bucket = table[static_cast<SIZE_T>(key) & mask];
    for (const TTSlot &slot : bucket.entries) {
        TTEntry entry;
        if (read_slot(slot, key, index_bits, entry)) {
            probe_scratch = entry;
            return &probe_scratch;
        }
    }
    return nullptr;
}

void TranspositionTable::store(U64 key, int depth, int score, TTFlag flag,
                               Move best, int eval, bool has_eval) {
    if (!table || bucket_count == 0 || key == 0) return;

    const SIZE_T bucket_index = static_cast<SIZE_T>(key) & mask;
    TTBucket &bucket = table[bucket_index];
    const U8 age = generation.load(std::memory_order_relaxed);

    auto update = [&](TTEntry &entry) {
        bool changed = false;
        if (depth >= static_cast<int>(entry.depth) || flag == TT_EXACT) {
            entry.depth = static_cast<I8>(std::clamp(depth, -1, 127));
            entry.score = score;
            entry.flag = static_cast<U8>(flag);
            if (best != MOVE_NONE) entry.best = best;
            if (has_eval) {
                entry.eval = eval;
                entry.has_eval = true;
            }
            changed = true;
        } else if (best != MOVE_NONE && entry.best == MOVE_NONE) {
            entry.best = best;
            if (has_eval) {
                entry.eval = eval;
                entry.has_eval = true;
            }
            changed = true;
        } else if (has_eval && !entry.has_eval) {
            entry.eval = eval;
            entry.has_eval = true;
            changed = true;
        }
        if (changed) entry.age = age;
    };

    TTSlot *victim = nullptr;
    int victim_depth = 0;
    bool victim_old = false;

    for (TTSlot &slot : bucket.entries) {
        U64 payload;
        const U64 publication = load_slot(slot, payload);
        if ((publication & PRESENT_BIT) == 0) {
            victim = &slot;
            break;
        }
        const TTEntry candidate = unpack_entry(key, publication, payload);
        if (publication_matches(publication, key, index_bits)) {
            TTEntry entry = candidate;
            update(entry);
            publish_slot(slot, entry, index_bits);
            return;
        }

        const bool candidate_old = candidate.age != age;
        if (!victim || (candidate_old && !victim_old)
            || (candidate_old == victim_old && candidate.depth < victim_depth)) {
            victim = &slot;
            victim_depth = candidate.depth;
            victim_old = candidate_old;
        }
    }

    TTEntry fresh;
    fresh.key = key;
    fresh.depth = static_cast<I8>(std::clamp(depth, -1, 127));
    fresh.score = score;
    fresh.flag = static_cast<U8>(flag);
    fresh.age = age;
    fresh.best = best;
    fresh.has_eval = has_eval;
    fresh.eval = has_eval ? eval : 0;
    publish_slot(*victim, fresh, index_bits);
}

void TranspositionTable::store_eval(U64 key, int eval) {
    if (!table || bucket_count == 0 || key == 0) return;

    const SIZE_T bucket_index = static_cast<SIZE_T>(key) & mask;
    TTBucket &bucket = table[bucket_index];
    const U8 age = generation.load(std::memory_order_relaxed);

    // Slots fill in order and are never emptied individually, so an empty slot
    // means the key is absent.
    for (TTSlot &slot : bucket.entries) {
        U64 payload;
        const U64 publication = load_slot(slot, payload);
        TTEntry entry;
        if ((publication & PRESENT_BIT) == 0) {
            entry.key = key;
        } else if (publication_matches(publication, key, index_bits)) {
            entry = unpack_entry(key, publication, payload);
        } else {
            continue;
        }
        entry.eval = eval;
        entry.has_eval = true;
        entry.age = age;
        publish_slot(slot, entry, index_bits);
        return;
    }
}

} // namespace SHAYVERI
