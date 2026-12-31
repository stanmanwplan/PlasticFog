//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ScopeOwner.h -- AN OWNER FOR AN OBJECT HELD THROUGH A RAW POINTER VARIABLE.
//
// Several builders hand a matrix back through a `T*&` argument, and the caller then loads, solves and deletes it.
// A load or a solve that throws leaves by another way than the delete. The scope owner is bound to the VARIABLE, before
// the builder fills it, and deletes whatever the variable holds when the scope ends -- on every way out.

#ifndef PF_SCOPE_OWNER_H
#define PF_SCOPE_OWNER_H

template <typename T>
class pf_DeleteAtScopeEnd
{
public:
    explicit pf_DeleteAtScopeEnd(T*& held) : m_Held(held) {}
    ~pf_DeleteAtScopeEnd() { freeNow(); }

    /** Deletes what the variable holds at the call (where the object is done with before the scope ends). */
    void freeNow()
    {
        delete m_Held;
        m_Held = nullptr;
    }
    pf_DeleteAtScopeEnd(const pf_DeleteAtScopeEnd&) = delete;
    pf_DeleteAtScopeEnd& operator=(const pf_DeleteAtScopeEnd&) = delete;

private:
    T*& m_Held;
};

#endif
