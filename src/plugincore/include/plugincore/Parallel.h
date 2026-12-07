// STYM2149 — plugincore: jobs split over the processor's cores (Indus, 25/11/2026 22:12-22:15)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The exports and imports made of parts that do not depend on each other (the stems of a project, the subsongs of a
// file, the titles of the Player's playlist) run them on several threads of the worker, each part on its own copy of
// what it reads; the results are then put together in their order, so a file is the same byte for byte whatever the
// number of threads.
#pragma once

#include <cstddef>
#include <functional>

namespace stym::plugin {

// Threads for `jobs` parts: one per core but one (left to the audio and the interface), 8 at most, never more than
// the parts, 1 at least.
int parallelWorkers(size_t jobs) noexcept;

// Runs fn(k) for each k of [0, n), on up to `workers` threads, the caller's among them; returns once all have run. An
// exception thrown by fn stops the parts not yet started and is thrown again here (the first one).
void parallelFor(size_t n, int workers, const std::function<void(size_t)>& fn);

}  // namespace stym::plugin
