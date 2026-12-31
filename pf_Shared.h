//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <atomic>
#include <memory>

/**
 * THE SHARED-OBJECT RULE.
 *
 * pf_Shared<T> is the ONE slot through which a DDS callback reaches an object
 * the main thread owns. It holds a std::shared_ptr<T> that is replaced and
 * read atomically: the tree compiles as C++17, so the member is read and
 * written only through std::atomic_load / std::atomic_store (C++20's
 * std::atomic<std::shared_ptr<T>> is the same contract).
 *
 * THE CONTRACT.
 *   - load() returns the current pointer: a copy that keeps the object alive
 *     for as long as the caller holds it.
 *   - store(p) replaces it; store(nullptr) retires it.
 *   - A DDS callback loads the slot ONCE and works on the copy it got. It
 *     never dereferences the slot twice, so one callback never sees two
 *     objects.
 *   - Main replaces or retires the object by storing a new pointer or null,
 *     never by deleting it. The old object dies when its last holder -- the
 *     slot or a callback's copy -- lets go.
 *   - Nothing is mutated in place across the seam. A writer publishes a NEW
 *     value, which is why T is normally const. A state object both sides
 *     must mutate keeps its own mutex; the slot then decides only its
 *     lifetime (pf_ReplyTable's case).
 *
 * docs/design/shared_object_rule.md is the record.
 */
template <typename T>
class pf_Shared
{
public:
    pf_Shared() = default;
    explicit pf_Shared(std::shared_ptr<T> initial) : m_Current(std::move(initial)) {}

    pf_Shared(const pf_Shared&) = delete;
    pf_Shared& operator=(const pf_Shared&) = delete;

    /** The current object, or null; the copy keeps it alive. */
    std::shared_ptr<T> load() const
    {
        return std::atomic_load(&m_Current);
    }

    /** Replaces the current object; null retires it. */
    void store(std::shared_ptr<T> next)
    {
        std::atomic_store(&m_Current, std::move(next));
    }

private:
    std::shared_ptr<T> m_Current;
};
