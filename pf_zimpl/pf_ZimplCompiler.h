//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_ZimplCompiler -- the compile facade.
//
//  One request shape, two backends that must agree byte for byte:
//
//    CliProcess  fork/exec of zimpl(1), which is what pf_RmpService and
//                pf_SubprobService do today.  It is the reference, and it
//                stays: it is the permanent parity switch and the fallback if
//                a vendor bump ever changes the in-process result.
//    InProcess   pf_ZimplBridge, the linked Zimpl front end.
//
//  Both stage the request's virtual files into a private directory and compile
//  there, because the working directory is part of the input: the MPS NAME
//  field is the entry filename as typed, and data files named in "read"
//  statements resolve against the process CWD
//  (docs/design/zimpl_inprocess_survey.md, S4 and S7).
//
//  Both take the same process-wide mutex (survey D7).  Zimpl is a
//  process-global singleton -- jmp_buf, generated parser, constraint-name
//  statics, GMP allocator -- and the CLI backend joins the queue so that the
//  two backends have uniform semantics rather than merely compatible ones.
//
//  Nothing from a request reaches a shell except the CliProcess backend's
//  validated tokens.  See validate() in the implementation: logical names are
//  ^[A-Za-z0-9._-]+$ with no leading '-' (an option) and no leading '#' (a
//  popen command pipe in Zimpl's own mio_open), no path separators, at most
//  200 characters.
//

#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "pf_ZimplBridge.h"

/// Which backend performed, or should perform, a compile.
enum class pf_ZimplBackendKind
{
    InProcess = 0,
    CliProcess = 1
};

/// A model input, named as the model names it.  Nothing here is a path.
struct pf_ZimplVirtualFile
{
    std::string logicalName;
    std::string bytes;
};

/// Where the products may live.
///
///   MemoryOnly  products are returned as buffers only; the staging directory
///               is removed before compile() returns, on every path.
///   Hybrid      as MemoryOnly, and on success the products are also left in
///               the staging directory, whose path is reported in
///               pf_ZimplCompileResult::stagingPath.  The CALLER then owns
///               that directory.  For a consumer that has to hand a real path
///               to something that only takes paths.
enum class pf_ZimplStorageMode
{
    MemoryOnly = 0,
    Hybrid     = 1
};

/// Provenance, carried through to diagnostics.  Not part of the digest: two
/// requests differing only in requestId are the same compile.
struct pf_ZimplRequestContext
{
    std::string problemId;
    std::string moduleId;
    std::string serviceId;
    std::string revision;
    std::string requestId;
};

/// One compile.
struct pf_ZimplCompileRequest
{
    std::string                      entryFileName;   ///< must be one of the request's files, source or data
    std::vector<pf_ZimplVirtualFile> sourceFiles;     ///< .zpl: the entry and anything it includes
    std::vector<pf_ZimplVirtualFile> dataFiles;       ///< anything a "read" statement names
    std::vector<std::string>         defines;         ///< "name=value", as -D would supply them
    pf_ZimplConNameForm              conNameFormat = pf_ZimplConNameForm::Default;
    bool                             generateTbl   = true;
    pf_ZimplStorageMode              storageMode   = pf_ZimplStorageMode::MemoryOnly;
    pf_ZimplRequestContext           context;
    /// Parameters and sets whose values the in-process compile digests for the next revision's patch.  Not part of
    /// the request's digest: it changes no product.
    std::vector<std::string>         digestSymbols;
};

/// One product of a compile.
struct pf_ZimplArtifact
{
    enum class Kind
    {
        Mps = 0,
        Tbl,
        StdoutText,
        StderrText
    };

    Kind        kind = Kind::Mps;
    std::string logicalName;
    std::string bytes;
};

/// What a compile produced.
///
/// On failure there are no Mps or Tbl artifacts, and the InProcess backend
/// produces no artifacts at all -- its diagnostics live in diagnostics[] and
/// it never writes to the process's stdout.  The CliProcess backend always
/// reports the child's streams as StdoutText/StderrText artifacts, because
/// reproducing what the child process did is its entire contract.
struct pf_ZimplCompileResult
{
    struct Timing
    {
        double stageMs   = 0.0;   ///< writing the virtual files out
        double compileMs = 0.0;   ///< parse + execute (or the child's run)
        double writeMs   = 0.0;   ///< producing .mps and .tbl
        double totalMs   = 0.0;
    };

    bool                          ok = false;
    pf_ZimplBackendKind           backendUsed = pf_ZimplBackendKind::InProcess;
    std::vector<pf_ZimplArtifact> artifacts;
    std::vector<std::string>      diagnostics;
    Timing                        timing;
    std::string                   requestDigest;   ///< 64 lowercase hex, SHA-256
    std::string                   stagingPath;     ///< set only for a successful Hybrid compile
    int                           exitStatus = 0;  ///< CliProcess: the child's status
    std::map<std::string, std::string> symbolDigests;   ///< InProcess: the request's digestSymbols, digested

    /// Convenience: the bytes of the first artifact of that kind, or "".
    const std::string* artifact(pf_ZimplArtifact::Kind kind) const;
};

/// The facade.  Create one per backend; instances are stateless and the
/// serialisation is process-wide, so sharing one is fine.
class pf_ZimplCompiler
{
public:
    virtual ~pf_ZimplCompiler();

    virtual pf_ZimplCompileResult compile(const pf_ZimplCompileRequest& request) = 0;

    virtual pf_ZimplBackendKind kind() const = 0;

    static std::unique_ptr<pf_ZimplCompiler> create(pf_ZimplBackendKind backend);

    /// The canonical digest of a request: SHA-256 over the file bytes in
    /// logicalName order, the defines, the options, the pinned Zimpl commit and
    /// the bridge revision.  Backend-independent by construction -- it
    /// identifies the compile, not the route.
    static std::string digest(const pf_ZimplCompileRequest& request);

    /// The name rule, exposed for callers that want to fail early.  Returns an
    /// empty string if the name is acceptable, otherwise the reason.
    static std::string validateLogicalName(const std::string& name);

protected:
    pf_ZimplCompiler();
};
