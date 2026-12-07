// STYM2149 — plugincore: fixed-size array kept on the heap
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The project instruments (4096; 255 earlier, 127 earlier) weigh well over 200 KB: in a std::array,
// every NonParamState made on a host thread's stack (File menu, editor, tests) would carry them. A HeapArray behaves
// like the std::array (indexing, iteration, size, equality) and keeps its elements on the heap. A moved-from one reads
// as N default elements and allocates them again at its first write.
// Copy on write: a copy shares the elements until one of the two writes (any non-const access), which then
// takes its own. Each edit of the state copied the 4096 instruments three or four times (about 75 MB) for the snapshots
// of the audio thread; they now share them. A thread that only reads (the audio thread) must read through a const
// HeapArray, so that it never copies (allocates) them.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <memory>

namespace stym::plugin {

template <class T, size_t N>
class HeapArray {
public:
    using value_type = T;
    using iterator = T*;
    using const_iterator = const T*;

    HeapArray() : p_(std::make_shared<std::array<T, N>>()) { (void)empty(); }
    // Not allocated: reads as N default elements, as a moved-from one, and allocates them at its first write (a member
    // that is always replaced before it is written; optimisation review 27/11/2026, OA16).
    struct Deferred {};
    static constexpr Deferred kDeferred{};
    explicit HeapArray(Deferred) { (void)empty(); }
    HeapArray(const HeapArray& o) = default;  // shared until a write
    HeapArray(HeapArray&& o) noexcept = default;
    HeapArray& operator=(const HeapArray& o) = default;
    HeapArray& operator=(HeapArray&& o) noexcept {
        p_.swap(o.p_);
        return *this;
    }

    // Elements default-initialised rather than value-initialised (no zero-fill before their constructors), for a
    // caller that then assigns every element whole (OA16).
    static HeapArray forOverwrite() {
        HeapArray a(kDeferred);
        a.p_ = std::shared_ptr<std::array<T, N>>(new std::array<T, N>);
        return a;
    }

    static constexpr size_t size() noexcept { return N; }
    T& operator[](size_t i) { return mut()[i]; }
    const T& operator[](size_t i) const { return get()[i]; }
    T* begin() { return mut().data(); }
    T* end() { return mut().data() + N; }
    const T* begin() const { return get().data(); }
    const T* end() const { return get().data() + N; }

    bool operator==(const HeapArray& o) const { return p_ == o.p_ || get() == o.get(); }
    // The array itself, for an interface that takes one.
    const std::array<T, N>& array() const { return get(); }
    std::array<T, N>& array() { return mut(); }

private:
    const std::array<T, N>& get() const { return p_ ? *p_ : empty(); }
    // The N default elements a moved-from HeapArray reads as. Made on the heap at the first construction (a host
    // thread, never the audio thread) and kept: a static array of them was constant-initialised into the binary, and
    // the 4096 instruments' one weighed 11.8 MB in each plugin format (light plugin).
    static const std::array<T, N>& empty() {
        static const std::array<T, N>* const kEmpty = new std::array<T, N>();
        return *kEmpty;
    }
    std::array<T, N>& mut() {
        if (!p_) {
            p_ = std::make_shared<std::array<T, N>>();
        } else if (p_.use_count() != 1) {
            p_ = std::make_shared<std::array<T, N>>(*p_);  // shared: this copy takes its own elements
        } else {
            // Alone: written in place. use_count() is a relaxed load: the fence orders the writes after the reads that
            // another thread made before it dropped its copy.
            std::atomic_thread_fence(std::memory_order_acquire);
        }
        return *p_;
    }

    std::shared_ptr<std::array<T, N>> p_;
};

}  // namespace stym::plugin
