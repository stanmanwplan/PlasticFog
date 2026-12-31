//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_Shared_Tests -- the shared-object slot.
//
// THE CONTRACT UNDER TEST. An empty slot loads null. A store while a loader
// holds a copy leaves the copy alive: the old object's destructor runs only
// when the last copy is dropped, and the next load sees the new value.
// store(null) retires the object, which dies with its last copy. One loader
// thread and one storer thread spinning against each other never see a torn
// pointer: every loaded value is one the storer published. The binary is also
// run under the TSan tree (0 reports is its second verdict).

#include "pf_Shared.h"

#include <atomic>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    g_Checks++;
    if (!condition)
    {
        g_Failures++;
        std::cout << "FAIL  " << what << "\n";
    }
    else
    {
        std::cout << "ok    " << what << "\n";
    }
}

std::atomic<int> g_Destroyed{0};

/** A value whose destructor is counted, so "the object died" is observable. */
struct Counted
{
    explicit Counted(int v) : value(v) {}
    ~Counted() { g_Destroyed.fetch_add(1); }
    Counted(const Counted&) = delete;
    Counted& operator=(const Counted&) = delete;
    const int value;
};

} // namespace

int main()
{
    // 1. An empty slot loads null.
    {
        pf_Shared<const Counted> slot;
        check(slot.load() == nullptr, "an empty slot loads null");
    }

    // 2. A store while a loader holds a copy: the copy survives, the old
    //    object dies only when that copy is dropped, the next load is new.
    g_Destroyed = 0;
    {
        pf_Shared<const Counted> slot(std::make_shared<const Counted>(1));
        std::shared_ptr<const Counted> held = slot.load();
        check(held && held->value == 1, "the loader's copy holds value 1");

        slot.store(std::make_shared<const Counted>(2));
        check(g_Destroyed.load() == 0, "store while a copy is held: the old object is still alive");
        check(held->value == 1, "the held copy still reads value 1 after the store");

        std::shared_ptr<const Counted> next = slot.load();
        check(next && next->value == 2, "the next load sees value 2");

        held.reset();
        check(g_Destroyed.load() == 1, "dropping the last copy destroys the old object");

        // 3. store(null) retires; the object dies with its last copy.
        slot.store(nullptr);
        check(slot.load() == nullptr, "store(null): the slot loads null");
        check(g_Destroyed.load() == 1, "store(null) while a copy is held: the object is still alive");
        check(next->value == 2, "the held copy still reads value 2 after the retire");
        next.reset();
        check(g_Destroyed.load() == 2, "dropping the last copy after store(null) destroys the object");
    }

    // 4. One loader and one storer spinning: every load is null (before the
    //    first store) or a value the storer published, in order.
    g_Destroyed = 0;
    {
        const int rounds = 5000;
        pf_Shared<const Counted> slot;
        std::atomic<bool> done{false};
        std::atomic<int> bad{0};
        std::atomic<long> loads{0};

        std::thread loader([&]() {
            int last = 0;
            while (!done.load())
            {
                const std::shared_ptr<const Counted> seen = slot.load();
                loads.fetch_add(1);
                if (!seen)
                {
                    if (last != 0) bad.fetch_add(1);   // nothing retires in this case
                    continue;
                }
                // The value is the previous one or a later one, never torn.
                if (seen->value < last || seen->value < 1 || seen->value > rounds) bad.fetch_add(1);
                last = seen->value;
            }
        });

        std::thread storer([&]() {
            for (int i = 1; i <= rounds; i++)
            {
                slot.store(std::make_shared<const Counted>(i));
            }
            done.store(true);
        });

        storer.join();
        loader.join();

        const std::shared_ptr<const Counted> last = slot.load();
        check(bad.load() == 0, "concurrent load/store: every loaded value was one the storer published, in order ("
              + std::to_string(loads.load()) + " loads)");
        check(last && last->value == rounds, "concurrent load/store: the slot ends on the last value stored");
        check(g_Destroyed.load() == rounds - 1, "concurrent load/store: every replaced object was destroyed ("
              + std::to_string(g_Destroyed.load()) + ")");
    }

    std::cout << "\npf_Shared: " << g_Checks << " checks, " << g_Failures << " failures\n";
    return g_Failures == 0 ? 0 : 1;
}
