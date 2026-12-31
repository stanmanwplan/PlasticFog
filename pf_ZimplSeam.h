//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_ZimplSeam -- what the two solver managers need in order to call the
//  Z1 facade instead of popen(), and nothing more.
//
//  It exists because setupRmp() and setupSubprob() need the same four things
//  and neither manager is allowed to grow them privately:
//
//    1. the backend choice (PF_ZIMPL_BACKEND, default inprocess),
//    2. the service-owned pf_ZimplArtifact_Cache instance (ruling ZD4: the
//       facade is stateless, the cache is the state, and one process wants
//       exactly one),
//    3. the per-campaign materialization directory (the ONLY place a
//       PlasticFog-side Zimpl product is written to a filesystem), and
//    4. the foreign-stdout protection described below.
//
//  ----------------------------------------------------------------------
//  THE FOREIGN-STDOUT PROTECTION
//
//  The InProcess backend takes fd 1 for the duration of a compile --
//  pf_ZimplBridge.cpp's pf_ZimplFdCapture dup2()s a scratch file over
//  STDOUT_FILENO -- because Zimpl's numb_exit() prints on a path that is not
//  verbosity-gated.  That redirection is PROCESS-WIDE, and it is held while
//  the OpenDDS listener threads are running.
//
//  Those threads do write to stdout: pf_ReducedCosts_Listener and
//  pf_SubprobSolution_Listener print under "#if Debug_Output >= 1" when the
//  CMake option PF_DEBUG_OUTPUT is ON (OFF by default; pf_Globals.h's own
//  value is a guarded default of 0).  Without protection, anything
//  they printed during a compile would be swallowed into the bridge's
//  diagnostics instead of reaching the service's stdout.
//
//  Every such writer uses std::cout, so the protection is to give std::cout
//  its own route to the REAL stdout: dup() fd 1 and point std::cout's
//  streambuf at the dup.  THE RULE: a process-wide stream is never
//  swapped after a DDS thread exists.  So the route is installed ONCE, by
//  installForeignStdoutGuard() in the service's main() before the participant
//  is created, and left in place for the process lifetime; compile() swaps
//  nothing.  A consequence:
//  std::cout does not share C stdio's buffer, so its lines and printf's
//  reach fd 1 in the order each is flushed; under the runners' `stdbuf -oL`
//  that is a line at a time.
//
//  C-level writers (printf/fprintf(stdout)) are NOT covered, and do not need
//  to be: pf_RmpService and pf_SubService compile none.
//
//  The CliProcess backend needs none of this: it redirects the CHILD's
//  streams inside the child shell and never touches the parent's fd 1 or cwd
//  (pf_ZimplCompiler.cpp, the "cd '<staging>' && zimpl ... > out 2> err"
//  command), which is what makes the cross-backend stdout diff a real test.
//  See docs/design/pf_zimpl_seam.md for the full threading argument.
//  ----------------------------------------------------------------------
//

#pragma once

#include "pf_ZimplArtifact_Cache.h"
#include "pf_ZimplCompiler.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace pf_ZimplSeam
{
    /// PF_ZIMPL_BACKEND: "cli" -> CliProcess, anything else (including unset)
    /// -> InProcess.  In-process is the default; cli is the documented
    /// fallback and the permanent parity switch.
    pf_ZimplBackendKind backendFromEnv();

    /// "inprocess" or "cli", for the timing line and for diagnostics.
    const char* backendName(pf_ZimplBackendKind kind);

    /// One long-lived facade per backend.  Instances are stateless and the
    /// serialization is process-wide, so sharing is free.
    pf_ZimplCompiler& compiler(pf_ZimplBackendKind kind);

    /// The service-owned artifact cache.  Constructed without a source
    /// registry: no sources are registered, so nothing is pinned and the
    /// cache is a pure LRU under PF_ZIMPL_CACHE_MB.
    pf_ZimplArtifact_Cache& cache();

    /// The foreign-stdout protection: when the backend is InProcess, point
    /// std::cout at a dup of fd 1 for the rest of the process.  Called by a
    /// service's main() BEFORE it creates its DDS participant, so the swap
    /// precedes every DDS thread; a second call does nothing.
    void installForeignStdoutGuard();

    /// digest -> cache -> compile -> put, with cacheHit reported from a
    /// non-blocking peek taken before the call.  It swaps no stream: the
    /// foreign-stdout protection is installForeignStdoutGuard()'s.
    pf_ZimplCompileResult compile(
        const pf_ZimplCompileRequest& request,
        pf_ZimplBackendKind           backend,
        bool&                         cacheHit);

    /// How a node makes its model of a revision: patched, unchanged, cached
    /// or recompiled, what the revision changes in it, and how long it takes.
    ///
    ///   outcome      patched     the held model with the revision's values written in (pf_ZimplPatch)
    ///                unchanged   the revision changes nothing the model reads; the held model is its model
    ///                cached      an earlier model of the same inputs, from the artifact cache
    ///                recompiled  compiled from the revision's sources and data
    ///   changeClass  costs, bounds, sides or a '+' join of them; structure; none; first (the node's first model);
    ///                unknown (the revision's values could not be read; the compile reports why)
    struct RevisionRecord
    {
        std::string outcome;
        std::string changeClass;
        std::string reason;
        size_t      columns = 0;     ///< patched: columns whose lines changed
        size_t      rows    = 0;     ///< patched: rows whose lines changed
        double      patchMs = 0.0;   ///< the patch, or the attempt that ended in a compile
        double      totalMs = 0.0;   ///< the whole of it, the compile included
    };

    /// compile() for a node that keeps its model from one revision to the
    /// next.  `site` names the compile within the process (the master's
    /// model, one of its local blocks, a leaf's model): the model last made
    /// there is held, and a revision whose data changed is patched into it
    /// (pf_ZimplPatch) when the in-process backend is in use; otherwise, and
    /// whenever the patch declines, the revision is compiled as compile()
    /// compiles it.  The record says which.
    pf_ZimplCompileResult compileRevision(
        const pf_ZimplCompileRequest& request,
        pf_ZimplBackendKind           backend,
        const std::string&            site,
        bool&                         cacheHit,
        RevisionRecord&               record);

    /// The record as one structured line on the manager's stdout, beside the
    /// timing line:
    ///
    ///   PF_ZIMPL revision role=<r> revision=<n> outcome=<o> class=<c> columns=<n> rows=<n> patchMs=<t> totalMs=<t> reason="<why>"
    void emitRevision(
        const char*           role,
        const std::string&    revision,
        const RevisionRecord& record);

    /// The one structured line the seam adds to each
    /// manager's stdout:
    ///
    ///   PF_ZIMPL timing backend=<b> cacheHit=<0|1> totalMs=<t> stageMs=...
    void emitTiming(
        const char*                          role,
        pf_ZimplBackendKind                  backend,
        bool                                 cacheHit,
        const pf_ZimplCompileResult::Timing& timing);

    /// The result's diagnostics flattened into one string, for the
    /// "zimpl_output=" field the removed popen code emitted.
    std::string diagnosticsText(const pf_ZimplCompileResult& result);

    /**
     * THE WARNING BUFFER.  Zimpl's own warnings, one entry
     * per "--- Warning <n>: ..." line in the result's diagnostics, in order.
     * Zimpl prints them to stderr unconditionally, whatever the verbosity,
     * and the bridge (and the CLI backend) capture that stream, so they are
     * here on a successful compile and on a cache hit alike.  Nothing else in
     * the tree reads them.
     */
    std::vector<std::string> warningLines(const pf_ZimplCompileResult& result);

    /**
     * zimpl.second_objective.  Whether a warning line is
     * Zimpl's Warning 223, "Objective function <name> overwrites existing
     * one": a second objective statement in one compile unit REPLACED the
     * first, and Zimpl keeps the LAST.
     */
    bool isSecondObjectiveWarning(const std::string& warningLine);

    /**
     * Append a virtual file, or replace the bytes of one already carrying that
     * logical name.
     *
     * This exists because the module graph hands the RMP the SAME data file
     * once per associated subproblem -- pf_OpService_OverallProblem_Listener
     * accumulates into one vector and re-publishes it inside the per-subproblem
     * loop -- and hands each subproblem its own duplicates the same way.  The
     * files written to disk in turn would let a repeat simply
     * overwrite the previous one, the LAST write being what Zimpl reads.  The
     * facade rejects a request carrying two files of one name, so the
     * duplicates are collapsed here, last-wins, which is what the filesystem
     * would do.
     *
     * Vector order does not affect the request digest: pf_ZimplCompiler
     * hashes the files in logicalName order.
     */
    void addOrReplaceVirtualFile(
        std::vector<pf_ZimplVirtualFile>& files,
        const std::string&                logicalName,
        const std::string&                bytes);

    /**
     * PF_ZIMPL_DUMP_DIR -- freeze one compile request to a filesystem, for the
     * staging-parity goldens.
     *
     * When the variable is unset or empty this function does exactly one
     * getenv() and returns.  No directory is created, no file is written, no
     * line is logged, and the compile that follows is not affected in any way.
     *
     * When it is set, the request is written under
     *
     *   <PF_ZIMPL_DUMP_DIR>/<serviceId>/m<moduleId>-c<seq>/
     *       request.txt      the scalar fields and one line per file
     *       sources/<name>   the exact bytes of each source file
     *       data/<name>      the exact bytes of each data file
     *
     * seq is the SAME per-module sequence MaterializeDir uses, so a second
     * setup of one module gets its own directory rather than overwriting the
     * first.  A logicalName carrying a path separator is written under a
     * sanitized name and the mapping is stated in request.txt.
     *
     * If the directory cannot be created, ONE structured line goes to stderr
     * through pf_Error's logger and the compile proceeds unchanged.  Nothing
     * is removed at teardown: the dump is a debugging artifact and the human
     * deletes it.
     *
     * The role string is "rmp" or "subprob", matching emitTiming().
     *
     * THIS IS AN ADAPTER.  The format itself lives in
     * pf_StagingDump::writeUnit(), because pf_App --dry-run --dump-staging has
     * to write the same bytes and holds no pf_ZimplCompileRequest.  Everything
     * this function still does is convert.
     *
     * blocksByServiceId. A MASTER unit also writes blocks.txt, one
     * "<serviceId> <block>" line per associated child in ascending block order,
     * taken from pf_Rmp_Module::m_AssociatedSubprobsBlocks, which
     * pf_RmpService_Rmp_Listener::on_data_available() filled by arrival order.
     * It is a separate FILE and not a line in request.txt, so no staging-parity
     * golden byte depends on it. A subproblem unit passes nothing and
     * gets no blocks.txt; a master with no associated children gets an empty
     * one.
     */
    void dumpRequest(
        const pf_ZimplCompileRequest& request,
        const char*                   role,
        const std::string&            serviceId,
        const std::string&            moduleId,
        unsigned long long            seq,
        const std::unordered_map<unsigned long long, int>& blocksByServiceId =
            std::unordered_map<unsigned long long, int>());

    /**
     * The per-campaign materialization directory.
     *
     *   <root>/<serviceId>/p<pid>/<campaign>/     mode 0700
     *
     * root is PF_ZIMPL_MATERIALIZE_DIR when set, otherwise the account's own
     * /dev/shm/pf_zimpl-<uid>/run (pf_ZimplShm.h), otherwise -- when that
     * cannot be used -- the process working directory, which is the CLI-era
     * behaviour and is reported with a structured warning by the caller.
     * The p<pid> level keeps every process's files its own; open() first
     * removes the p<pid> directories of the service's processes that have
     * gone.
     *
     * Removal is by ENUMERATED unlink of the files this object wrote (R12);
     * no globbing, no recursive delete.  It happens when open() is called
     * again for the same module and when the object is destroyed, and any
     * directory still open at normal process exit is removed by a static
     * registry.
     */
    class MaterializeDir
    {
    public:
        MaterializeDir();
        ~MaterializeDir();

        /// Removes whatever this object had open, then creates the new
        /// directory.  Returns false with error set on failure.  usedFallback
        /// reports that /dev/shm is unavailable and the working directory is
        /// used instead.
        bool open(
            const std::string& serviceId,
            const std::string& campaign,
            std::string&       error,
            bool&              usedFallback);

        /// One plain write into the directory, recorded for removal.
        bool write(
            const std::string& name,
            const std::string& bytes,
            std::string&       error);

        /// Enumerated unlink of everything write() produced, then rmdir.
        void close();

        bool               isOpen() const;
        const std::string& path() const;
        std::string        pathFor(const std::string& name) const;

    private:
        MaterializeDir(const MaterializeDir&);
        MaterializeDir& operator=(const MaterializeDir&);

        std::string              m_Path;
        std::vector<std::string> m_Files;
    };
}
