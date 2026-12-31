//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_TeardownList_Tests -- the list a service's main frees
// after its participant's teardown.
//
// THE CONTRACT UNDER TEST. adopt() returns the object it is given and a null
// pointer is not adopted. releaseAll() deletes every adopted object exactly
// once, the LAST adopted FIRST -- a filtered topic after the DataReader made on it
// is freed before it, the participant made first is freed last -- and a second
// call deletes nothing. A list destroyed without releaseAll() deletes NOTHING:
// that is the unwinding path, where a listener may still reach the objects.

#include "pf_TeardownList.h"

#include <iostream>
#include <string>
#include <vector>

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

std::vector<int> g_Order;

/** An object whose destruction is recorded, with its identity, in g_Order. */
struct Recorded
{
    explicit Recorded(int id) : m_Id(id) {}
    ~Recorded() { g_Order.push_back(m_Id); }
    Recorded(const Recorded&) = delete;
    Recorded& operator=(const Recorded&) = delete;
    const int m_Id;
};

/** A second type, so the list is seen to delete each object as its own type. */
struct Other
{
    explicit Other(int id) : m_Id(id) {}
    ~Other() { g_Order.push_back(100 + m_Id); }
    const int m_Id;
};

} // namespace

int main()
{
    // 1. adopt() returns what it is given; a null pointer is not adopted.
    {
        g_Order.clear();
        pf_TeardownList list;
        Recorded* one = new Recorded(1);
        check(list.adopt(one) == one, "adopt() returns the object it was given");
        check(list.adopt(static_cast<Recorded*>(nullptr)) == nullptr, "adopt(nullptr) returns null");
        check(list.size() == 1U, "a null pointer is not adopted (size 1)");
        list.releaseAll();
        check(g_Order == std::vector<int>({1}), "releaseAll() deletes the adopted object");
    }

    // 2. The reverse of the adoption order, across types, each exactly once.
    {
        g_Order.clear();
        pf_TeardownList list;
        list.adopt(new Recorded(1));   // the participant
        list.adopt(new Other(2));      // a topic
        list.adopt(new Recorded(3));   // a filtered topic
        list.adopt(new Other(4));      // the DataReader made on it
        check(list.size() == 4U, "four objects adopted");
        list.releaseAll();
        check(g_Order == std::vector<int>({104, 3, 102, 1}),
              "releaseAll() deletes the last adopted first, each as its own type");
        check(list.size() == 0U, "the list is empty after releaseAll()");
        list.releaseAll();
        check(g_Order.size() == 4U, "a second releaseAll() deletes nothing");
    }

    // 3. Objects adopted after a release are released by the next call.
    {
        g_Order.clear();
        pf_TeardownList list;
        list.adopt(new Recorded(1));
        list.releaseAll();
        list.adopt(new Recorded(2));
        list.releaseAll();
        check(g_Order == std::vector<int>({1, 2}), "a later adoption is freed by the later release");
    }

    // 4. Destroyed without releaseAll(): nothing is deleted (the unwinding path).
    {
        g_Order.clear();
        Recorded* survivor = new Recorded(7);
        {
            pf_TeardownList list;
            list.adopt(survivor);
        }
        check(g_Order.empty(), "a list destroyed without releaseAll() deletes nothing");
        delete survivor;
        check(g_Order == std::vector<int>({7}), "the object it held was still alive afterwards");
    }

    std::cout << "\npf_TeardownList: " << g_Checks << " checks, " << g_Failures << " failures\n";
    return g_Failures == 0 ? 0 : 1;
}
