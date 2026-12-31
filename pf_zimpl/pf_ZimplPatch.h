//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_ZimplPatch -- a revision whose data changed, applied to the compiled
//  model a node already holds instead of compiling the model again.
//
//  A revision is classified at each node by what it changes in the node's
//  model: its costs, its bounds, its right-hand sides, any combination of the
//  three, or its structure (a row or a column added or removed, an index set
//  changed, a matrix coefficient changed, anything else).  The first four are
//  applied to the held MPS and name table in place, by name; structure is
//  compiled again.  The rule that decides it: a patched model is byte for byte
//  the model a compile of the same revision produces, MPS and name table both.
//
//  The classification has two steps.  From the model's TEXT, before any value
//  is looked at (pf_ZimplModelText): the role of every position each parameter
//  and set is read at, and whether a changed text differs only in numbers at a
//  cost, bound or side position.  Then from the VALUES, compared exactly: the
//  revision's data statements are run in one Zimpl session, every parameter
//  and set is digested, and the digests are compared with the held revision's.
//  A changed parameter or set that the model reads at any position other than
//  a cost, a bound or a side is structure, whatever its new value.
//
//  For a value change the same session then runs the statements the change
//  reaches -- the constraints that read a changed side, the objective when a
//  cost changed, the variables whose bounds changed, and the variables those
//  statements name -- and the columns and rows it holds are written into the
//  held MPS by the MPS writer's own rules (ratmpswrite.c): an OBJECTIV entry,
//  an RHS entry and a BOUNDS entry each where the writer writes one, printed
//  as it prints them.  Where a value change would add or remove a line the
//  writer's rules do not let the patch place exactly (a column whose only
//  entry is its cost, a row whose type would change, a column that would join
//  or leave the name table), the revision is compiled instead, and the record
//  says why.
//
#pragma once

#include "pf_ZimplBridge.h"
#include "pf_ZimplCompiler.h"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace pf_ZimplPatch
{
    /// What a node holds of its last model, to patch the next revision from.
    struct Held
    {
        pf_ZimplCompileRequest             request;
        std::string                        mps;
        std::string                        tbl;
        std::map<std::string, std::string> symbolDigests;   ///< empty: not known; the patch computes them
    };

    enum class Outcome
    {
        Patched,     ///< the held model with the revision's values written in
        Unchanged,   ///< the revision changes no value the model reads: the held model is the revision's
        Recompile,   ///< compile the revision; `reason` says why
    };

    struct Result
    {
        Outcome                            outcome = Outcome::Recompile;
        std::string                        changeClass;   ///< costs, bounds, sides or a '+' join; "structure"; "none"
        std::string                        reason;        ///< why it recompiles, or what changed
        std::string                        mps;           ///< Patched and Unchanged: the revision's model
        std::string                        tbl;
        std::map<std::string, std::string> symbolDigests; ///< the revision's, when the evaluation ran
        size_t                             columns = 0;   ///< columns whose lines the patch rewrote
        size_t                             rows    = 0;   ///< rows whose lines the patch rewrote
        double                             evaluateMs = 0.0;
        double                             spliceMs   = 0.0;
        double                             totalMs    = 0.0;
        std::string                        diagnostics;   ///< Zimpl's, from the evaluation
    };

    /// The parameters and sets of the request's model: what a compile digests for the next revision.  Empty when
    /// the model's text cannot be read or holds a construct the patch does not follow.
    std::vector<std::string> digestNames(const pf_ZimplCompileRequest& request);

    /// Patch the held model to the revision `next`, or say why it is compiled instead.  Takes pf_ZimplBridge_mutex()
    /// for the evaluation; the caller holds no lock.
    Result patch(const Held& held, const pf_ZimplCompileRequest& next);

    /// What the splice writes, given the evaluated columns and rows.
    struct Splice
    {
        bool        ok = false;
        std::string reason;     ///< when not ok: the line the writer's rules do not let it place
        std::string mps;
        std::string tbl;
        size_t      columns = 0;
        size_t      rows    = 0;
    };

    /**
     * Write the evaluated values into a held MPS and name table.  `roles` says
     * which of costs, bounds and sides to write (pf_ZimplModelText's role
     * bits); `rowStatements` names the constraints the evaluation ran, whose
     * rows must be exactly the held rows of those names; `fullNames` is the
     * name form the held model is compiled in; `header`, when not null, replaces
     * the program text the MPS opens with.
     */
    Splice splice(const std::string& mps, const std::string& tbl, const pf_ZimplBridgeEvaluation& values,
                  unsigned roles, const std::vector<std::string>& rowStatements, bool fullNames,
                  const std::string* header);
}
