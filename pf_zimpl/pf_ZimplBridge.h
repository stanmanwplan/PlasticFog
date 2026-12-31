//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_ZimplBridge -- one in-process Zimpl compile.
//
//  This is the layer that replicates zimpl(1)'s main() against the linked
//  Zimpl front end, per decisions D1-D4 of
//  docs/design/zimpl_inprocess_survey.md.  It knows nothing about requests,
//  digests, staging policy or backends; it takes a directory that already
//  holds the model, and returns the .mps and .tbl as buffers.
//
//  Two properties of the call are not local to it, and both are consequences
//  of Zimpl being a process-global singleton (survey S6):
//
//    * The caller MUST hold pf_ZimplBridge_mutex() for the whole call.  The
//      jmp_buf, the generated parser, the constraint-name statics, optind and
//      the working directory are all process-scoped.
//    * The call changes the process working directory for its duration.  The
//      MPS NAME field is the entry filename exactly as typed (S4) and data
//      files named in "read" statements resolve against the process CWD (S7),
//      so byte parity with the CLI requires compiling from inside the staging
//      directory under the bare relative entry name.  Any other thread doing
//      relative I/O during the compile window is affected.  See the caveat in
//      docs/design/pf_zimpl_compiler.md.
//

#pragma once

#include <cstddef>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

/// Constraint-name format.  Default is upstream's CON_FORM_NAME, which is what
/// the subproblem compile uses; Full is "-n cf", which the RMP compile uses and
/// whose output the RMP's .tbl parser depends on.
enum class pf_ZimplConNameForm
{
    Default = 0,
    Full    = 1
};

/// Everything one compile needs.  The staging directory must already contain
/// the entry file and every input it names.
struct pf_ZimplBridgeInput
{
    std::string              stagingDir;                                  ///< absolute; the bridge chdir()s here
    std::string              entryFileName;                               ///< bare relative name, AS TYPED
    std::vector<std::string> defines;                                     ///< "name=value", applied like -D
    pf_ZimplConNameForm      conNameForm  = pf_ZimplConNameForm::Default;
    bool                     generateTbl  = true;                         ///< the CLI writes it unconditionally (S9)
    unsigned long            seed         = 13021967UL;                   ///< upstream's default (S5)
    int                      verbosity    = 0;                            ///< VERB_QUIET; anything else reaches stdout
    bool                     captureStderr = true;                        ///< collect Zimpl's diagnostics
    std::vector<std::string> digestSymbols;                               ///< parameters and sets to digest after a compile
};

/// What one compile produced.  On failure both buffers are empty.
struct pf_ZimplBridgeOutput
{
    bool        ok           = false;
    int         failureCode  = 0;      ///< the value zpl_exit() is called with
    std::string mps;
    std::string tbl;
    std::string diagnostics;           ///< Zimpl's stderr, plus a structured summary line
    double      compileMs    = 0.0;    ///< parse + execute
    double      writeMs      = 0.0;    ///< prog_tostr + zlp_write + zlp_transtable
    double      totalMs      = 0.0;
    std::map<std::string, std::string> symbolDigests;   ///< digestSymbols' values, each as a SHA-256 of its exact text
};

/// The one process-wide compile mutex (survey D7).  Both compiler backends take
/// it, so in-process and CLI compiles serialise against each other too.
std::mutex& pf_ZimplBridge_mutex();

/// Compile once.  Returns out.ok.  Never throws, never calls exit(), and never
/// writes to stdout.
bool pf_ZimplBridge_compile(const pf_ZimplBridgeInput& in, pf_ZimplBridgeOutput& out);

/// One statement the bridge runs from its text, as Zimpl's loader would have read it.
struct pf_ZimplBridgeStatement
{
    int         type = 0;      ///< Zimpl's StmtType (stmt.h)
    std::string fileName;
    std::string text;
};

/// A number of the model as the writers print it: whether it is exactly zero, and its double (mpq_get_d).
struct pf_ZimplBridgeNumber
{
    bool   zero  = true;
    double value = 0.0;
};

/// One column of an evaluated model, by its full name.
struct pf_ZimplBridgeColumn
{
    std::string          name;
    int                  varClass = 0;     ///< VarClass
    int                  varType  = 0;     ///< VarType
    pf_ZimplBridgeNumber cost;             ///< as the MPS writer prints it: negated when the model maximizes
    pf_ZimplBridgeNumber lower;
    pf_ZimplBridgeNumber upper;
};

/// One row of an evaluated model, by its full name, after the scaling the MPS writer applies.
struct pf_ZimplBridgeRow
{
    std::string          name;
    int                  conType = 0;      ///< ConType
    int                  size    = 0;      ///< its matrix entries
    bool                 special = false;  ///< a nonlinear term or an indicator
    pf_ZimplBridgeNumber lhs;
    pf_ZimplBridgeNumber rhs;
    pf_ZimplBridgeNumber range;            ///< rhs - lhs, exact before it is rounded
    pf_ZimplBridgeNumber scale;
};

/// What one evaluation produced.
struct pf_ZimplBridgeEvaluation
{
    bool                               ok          = false;
    int                                failureCode = 0;
    std::string                        diagnostics;
    std::map<std::string, std::string> symbolDigests;   ///< after the first stage
    bool                               secondStage = false;
    std::vector<pf_ZimplBridgeColumn>  columns;         ///< after the second stage
    std::vector<pf_ZimplBridgeRow>     rows;
    bool                               special     = false;   ///< a nonlinear objective term or an SOS
    std::string                        programText;     ///< the MPS header of headerStatements, when given
    double                             firstMs     = 0.0;
    double                             secondMs    = 0.0;
    double                             readMs      = 0.0;
    double                             totalMs     = 0.0;
};

/// Given the first stage's digests, the statements of the second stage; false runs none.
using pf_ZimplBridgeDecision =
    std::function<bool(const std::map<std::string, std::string>& digests, std::vector<pf_ZimplBridgeStatement>& secondStage)>;

/// Run a program the caller assembles from statements, in two stages within one Zimpl session: the first stage, the
/// digests of digestNames, the second stage the decision asks for, and the columns and rows the session holds then.
/// The staging directory, defines and name form are those of a compile; nothing is written.  The caller MUST hold
/// pf_ZimplBridge_mutex().  Returns out.ok.
bool pf_ZimplBridge_evaluate(const pf_ZimplBridgeInput&                  in,
                             const std::vector<pf_ZimplBridgeStatement>& firstStage,
                             const std::vector<std::string>&             digestNames,
                             const pf_ZimplBridgeDecision&               decide,
                             const std::vector<pf_ZimplBridgeStatement>* headerStatements,
                             pf_ZimplBridgeEvaluation&                   out);

/// The pinned upstream commit and this bridge's own revision, both of which
/// participate in the request digest.
extern const char* const pf_ZimplBridge_zimplCommit;
extern const char* const pf_ZimplBridge_revision;
