//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_StagingDump -- ONE writer of the staging dump format.
//
//  The runtime dumps behind PF_ZIMPL_DUMP_DIR inside pf_ZimplSeam::dumpRequest,
//  which is where it holds a pf_ZimplCompileRequest, and pf_App --dry-run
//  --dump-staging writes the SAME bytes from a plan, with no compile request
//  and no Zimpl compiler linked at all.  Two writers of one format would
//  drift, so the format lives here and both callers pass through it:
//
//    pf_ZimplSeam::dumpRequest   converts a pf_ZimplCompileRequest and calls
//                                writeUnit().  It is an ADAPTER; the unset
//                                path is one getenv() and nothing else.
//    pf_App --dump-staging       converts a pf_StagingPlan unit and calls
//                                writeUnit().
//
//  This unit is DDS-FREE and COMPILER-FREE by construction: it includes only
//  standard headers and pf_Error.h, it names no module class, no DDS type, no
//  DIP type and no pf_Zimpl* type.  That is what lets pf_App reach it without
//  gaining a link edge on the Zimpl compiler.
//
//  ----------------------------------------------------------------------
//  THE FORMAT, which is a FROZEN artefact -- tests/fixtures/staging_parity/
//  holds four cases captured from the runtime, and
//  a re-dump of them has to come out byte for byte identical.  request.txt is,
//  in order:
//
//    role=<rmp|subprob>
//    entryFileName=<name>
//    conNameFormat=<Full|Default>
//    generateTbl=<1|0>
//    storageMode=<Hybrid|MemoryOnly>
//    sourceFiles=<n>
//    dataFiles=<n>
//    source <logicalName> <bytes>          one per source file, REQUEST ORDER
//    sanitized source <logical> -> <safe>  only when they differ
//    data <logicalName> <bytes>            one per data file, REQUEST ORDER
//    sanitized data <logical> -> <safe>    only when they differ
//
//  and the bytes land under sources/<safe> and data/<safe>.
//  ----------------------------------------------------------------------
//
//  blocks.txt, and why it is a SEPARATE FILE.
//
//  The goldens are pre-compile REQUESTS. They carry no .block, because the
//  block file is generated after Zimpl runs, and they carry no block NUMBERS,
//  because a request has no field for one. But block numbers are an ORDER --
//  block k is the k-th subproblem service the OverallProblem listener
//  associated with the master (pf_RmpService_Rmp_Listener::on_data_available()
//  assigns them by arrival of assocSubprob_seq) -- and that order has to be
//  reproduced. So the order gets its own captured artefact:
//
//    blocks.txt   MASTER units only.  One line per associated child,
//                 "<serviceId> <block>", ASCENDING BLOCK.  A master with no
//                 associated children writes an EMPTY blocks.txt.
//
//  request.txt carries no line for it, so every golden's request bytes are
//  untouched BY CONSTRUCTION rather than by inspection.
//
//  ----------------------------------------------------------------------
//  local.txt, and why it is written ONLY WHEN NON-EMPTY.
//
//    local.txt    MASTER units only, and ONLY when this master carries at
//                 least one LOCAL block.  One block id per line, in block
//                 order.  It says: these blocks are priced in this master's
//                 own process, and their models travelled to it on the
//                 RMP_MODULE's pf.local.<id>.* attributes rather than to a
//                 subproblem service.
//
//  blocks.txt is written for EVERY master, empty included, because "this
//  master associated no child" is a fact worth capturing.  local.txt is NOT,
//  and the reason is the goldens: staging parity is a `diff -r` against four
//  frozen trees, so an unconditional
//  local.txt would put an empty new file in every master directory of every
//  case.  A document that designates no local block therefore stages no
//  local.txt at all.
//  ----------------------------------------------------------------------
//

#pragma once

#include <string>
#include <vector>

namespace pf_StagingDump
{
    /// One virtual file as the request carries it: the MODEL's name for it and
    /// its exact bytes.  Deliberately not pf_ZimplVirtualFile: that type lives
    /// in the compiler's header and this unit must not include it.
    struct File
    {
        std::string logicalName;
        std::string bytes;
    };

    /// One (serviceId, block) pair for a master's blocks.txt.  The service id
    /// is TEXT because that is what the file holds and because the writer must
    /// not care how the caller spells an id.
    struct Block
    {
        std::string        serviceId;
        int                block = 0;
    };

    /// Mirrors pf_ZimplConNameForm without naming it.
    enum class ConNameForm
    {
        Default = 0,
        Full    = 1
    };

    /// Mirrors pf_ZimplStorageMode without naming it.
    enum class StorageMode
    {
        MemoryOnly = 0,
        Hybrid     = 1
    };

    /**
     * Write ONE compile unit into unitDir, creating unitDir, unitDir/sources
     * and unitDir/data.
     *
     * `role` is "rmp" or "subprob" and is written verbatim into request.txt.
     * It also decides blocks.txt: a "rmp" unit ALWAYS gets one (empty when
     * blocksByServiceId is empty), a "subprob" unit never does.
     *
     * `blocksByServiceId` must already be in ASCENDING BLOCK order; the writer
     * emits it as given rather than sorting, because the order IS the claim
     * and a writer that repaired it would hide a plan that got it wrong.
     *
     * `localBlockIds` is the LR extension: the block ids this master prices in
     * its own process, in block order, one per line in local.txt.  EMPTY --
     * which is what every caller that knows nothing about locality passes, the
     * runtime's PF_ZIMPL_DUMP_DIR seam included -- writes no file at all.
     *
     * A logicalName carrying '/' or '\\' is written under a sanitized name and
     * the mapping is stated in request.txt as a `sanitized` line.
     *
     * Returns true when every file is written.  On any failure ONE structured
     * line per failure goes to stderr through pf_Error's logger -- never
     * stdout, which the harnesses parse -- and the caller carries on: for the
     * seam that means the compile proceeds unchanged: a dump never changes
     * what is compiled.
     */
    bool writeUnit(
        const std::string&        unitDir,
        const std::string&        role,
        const std::string&        entryFileName,
        ConNameForm               conNameFormat,
        bool                      generateTbl,
        StorageMode               storageMode,
        const std::vector<File>&  sourceFiles,
        const std::vector<File>&  dataFiles,
        const std::vector<Block>& blocksByServiceId,
        const std::vector<std::string>& localBlockIds = std::vector<std::string>());

    /// The '/' and '\\' -> '_' mapping request.txt reports.  Exposed because a
    /// test and a harness both want to predict a golden's file name.
    std::string sanitizedName(const std::string& logicalName);
}
