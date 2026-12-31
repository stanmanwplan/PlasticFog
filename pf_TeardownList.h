//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <cstddef>
#include <functional>
#include <utility>
#include <vector>

/**
 * THE OBJECTS A SERVICE'S MAIN FREES AFTER ITS PARTICIPANT'S
 * TEARDOWN.
 *
 * A service's main makes its DDS wrappers -- the participant, topics,
 * filtered topics, publisher, subscribers, writers, readers -- and the
 * objects that carry entities of their own, with `new`, and each holds a
 * reference to an entity: every reference
 * held at exit is a leak LSan counts (a leak row of the sanitizer table). They cannot be freed at just any
 * point. THE RULE (docs/design/dds_teardown.md):
 *
 *   1. the participant's teardown -- deleteParticipant(), or departOrderly()
 *      on pf_App's normal paths -- deletes every entity, in the order OpenDDS
 *      requires, and is the only place an entity is deleted;
 *   2. only then are the objects that referenced them destroyed. A wrapper's
 *      destructor never calls into DDS: it releases its `_var` references and
 *      frees what it keeps.
 *
 * pf_TeardownList holds rule 2's objects. adopt() takes ownership of one and
 * returns it, so an allocation site reads `T* x = list.adopt(new T);`.
 * releaseAll(), called by main right after the teardown, deletes them in the
 * REVERSE of the order they were adopted -- the last made is the first freed
 * -- and empties the list; a second call does nothing.
 *
 * THE DESTRUCTOR FREES NOTHING, on purpose. A list that is destroyed without
 * releaseAll() is being unwound past, or left by a path that did not tear the
 * participant down; a listener may still reach what it holds, so it is left
 * alive. Freeing is always the explicit call after the
 * teardown.
 */
class pf_TeardownList
{
public:
    pf_TeardownList() = default;
    ~pf_TeardownList() = default;

    pf_TeardownList(const pf_TeardownList&) = delete;
    pf_TeardownList& operator=(const pf_TeardownList&) = delete;

    /** Takes ownership of \p object (a null pointer is not adopted) and returns it. */
    template <typename T>
    T* adopt(T* object)
    {
        if (object != nullptr)
        {
            m_Deleters.push_back([object]() { delete object; });
        }
        return object;
    }

    /** Deletes every adopted object, the last adopted first, and empties the list. */
    void releaseAll()
    {
        while (!m_Deleters.empty())
        {
            std::function<void()> deleter = std::move(m_Deleters.back());
            m_Deleters.pop_back();
            deleter();
        }
    }

    /** The number of objects adopted and not yet released. */
    std::size_t size() const { return m_Deleters.size(); }

private:
    std::vector<std::function<void()>> m_Deleters;
};
