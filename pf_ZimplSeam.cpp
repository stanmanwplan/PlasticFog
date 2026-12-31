//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_ZimplSeam -- implementation.  See the header for the contract and for
//  the foreign-stdout argument.
//

#include "pf_ZimplSeam.h"
#include "pf_ZimplShm.h"
#include "pf_ZimplPatch.h"

// dumpRequest()'s one failure path reports through the same structured
// stderr logger every other PlasticFog unit uses.  Header-only.
#include "pf_Error.h"

// The ONE writer of the dump format.  dumpRequest() converts and calls
// it; pf_App --dry-run --dump-staging calls it with a plan.  DDS-free and
// compiler-free, so including it here costs the seam nothing.
#include "pf_StagingDump.h"

// Every duration of the product is taken on the raw monotonic clock.
#include "pf_Clock.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <map>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <streambuf>
#include <string>
#include <unordered_map>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

namespace
{
    const char* const kBackendEnvVar     = "PF_ZIMPL_BACKEND";
    const char* const kMaterializeEnvVar = "PF_ZIMPL_MATERIALIZE_DIR";
    const char* const kDumpEnvVar        = "PF_ZIMPL_DUMP_DIR";
    const char* const kCwdRoot           = "pf_zimpl/run";

    //-----------------------------------------------------------------------
    // The directories of a service's processes that have gone: under
    // <root>/<serviceId>/, each p<pid> whose process no longer exists is
    // taken away with the campaign directories in it and the files in those
    // (one level of files each, the shape open() and write() make). A
    // directory of a running process, or of a pid this process cannot ask
    // about, is left alone.
    //-----------------------------------------------------------------------
    void sweepGoneProcesses(const std::string& serviceDir)
    {
        DIR* const dir = ::opendir(serviceDir.c_str());
        if (dir == NULL)
            return;
        std::vector<std::string> gone;
        while (const dirent* const entry = ::readdir(dir))
        {
            const std::string name = entry->d_name;
            if (name.size() < 2 || name[0] != 'p' ||
                name.find_first_not_of("0123456789", 1) != std::string::npos)
                continue;
            const long pid = std::strtol(name.c_str() + 1, NULL, 10);
            if (pid <= 0 || pid == static_cast<long>(::getpid()))
                continue;
            if (::kill(static_cast<pid_t>(pid), 0) != 0 && errno == ESRCH)
                gone.push_back(serviceDir + "/" + name);
        }
        ::closedir(dir);
        for (size_t g = 0; g < gone.size(); ++g)
        {
            DIR* const campaigns = ::opendir(gone[g].c_str());
            if (campaigns == NULL)
                continue;
            std::vector<std::string> campaignDirs;
            while (const dirent* const entry = ::readdir(campaigns))
            {
                const std::string name = entry->d_name;
                if (name != "." && name != "..")
                    campaignDirs.push_back(gone[g] + "/" + name);
            }
            ::closedir(campaigns);
            for (size_t c = 0; c < campaignDirs.size(); ++c)
            {
                DIR* const files = ::opendir(campaignDirs[c].c_str());
                if (files != NULL)
                {
                    std::vector<std::string> names;
                    while (const dirent* const entry = ::readdir(files))
                    {
                        const std::string name = entry->d_name;
                        if (name != "." && name != "..")
                            names.push_back(campaignDirs[c] + "/" + name);
                    }
                    ::closedir(files);
                    for (size_t f = 0; f < names.size(); ++f)
                        (void)::unlink(names[f].c_str());
                }
                (void)::rmdir(campaignDirs[c].c_str());
            }
            (void)::rmdir(gone[g].c_str());
        }
    }

    //-----------------------------------------------------------------------
    // A streambuf that writes straight to a descriptor.
    //
    // Deliberately unbuffered: it is shared by every thread that writes to
    // std::cout for the rest of the process, and a put area would be state
    // those threads race on.  Unbuffered, the only member any of them reads
    // is m_Fd, written once before the first of them exists.
    //-----------------------------------------------------------------------
    class pf_ZimplSeam_FdStreamBuf : public std::streambuf
    {
    public:
        explicit pf_ZimplSeam_FdStreamBuf(int fd)
            : m_Fd(fd)
        {
        }

    protected:
        int_type overflow(int_type c)
        {
            if (c == traits_type::eof())
                return traits_type::not_eof(c);

            const char ch = static_cast<char>(c);
            return (xsputn(&ch, 1) == 1) ? c : traits_type::eof();
        }

        std::streamsize xsputn(const char* s, std::streamsize n)
        {
            std::streamsize done = 0;

            while (done < n)
            {
                const ssize_t written =
                    ::write(m_Fd, s + done, static_cast<size_t>(n - done));

                if (written > 0)
                {
                    done += written;
                    continue;
                }
                if (written < 0 && errno == EINTR)
                    continue;

                break;
            }
            return done;
        }

    private:
        pf_ZimplSeam_FdStreamBuf(const pf_ZimplSeam_FdStreamBuf&);
        pf_ZimplSeam_FdStreamBuf& operator=(const pf_ZimplSeam_FdStreamBuf&);

        int m_Fd;
    };

    // Set by installForeignStdoutGuard() on the main thread, before any other
    // thread exists; read by nothing else.
    bool g_ForeignStdoutGuardInstalled = false;

    // The model last made at each compile site of this process, which the next revision there is patched from.
    std::mutex                                                             g_HeldMutex;
    std::map<std::string, std::shared_ptr<const pf_ZimplPatch::Held>>      g_Held;

    std::shared_ptr<const pf_ZimplPatch::Held> heldAt(const std::string& site)
    {
        std::lock_guard<std::mutex> guard(g_HeldMutex);
        auto it = g_Held.find(site);
        return it == g_Held.end() ? std::shared_ptr<const pf_ZimplPatch::Held>() : it->second;
    }

    void holdAt(const std::string& site, const pf_ZimplCompileRequest& request, const pf_ZimplCompileResult& result,
                const std::map<std::string, std::string>& digests)
    {
        const std::string* const mps = result.artifact(pf_ZimplArtifact::Kind::Mps);
        const std::string* const tbl = result.artifact(pf_ZimplArtifact::Kind::Tbl);
        if (!result.ok || mps == NULL || tbl == NULL) return;
        std::shared_ptr<pf_ZimplPatch::Held> held = std::make_shared<pf_ZimplPatch::Held>();
        held->request = request;
        held->request.digestSymbols.clear();
        held->mps = *mps;
        held->tbl = *tbl;
        held->symbolDigests = digests;
        std::lock_guard<std::mutex> guard(g_HeldMutex);
        g_Held[site] = held;
    }

    double msSince(const pf_RawClock::time_point& from)
    {
        return std::chrono::duration<double, std::milli>(pf_RawClock::now() - from).count();
    }

    //-----------------------------------------------------------------------
    // Directories still open at normal exit.
    //
    // ONE static, owning both the lock and the list, because the obvious
    // spelling -- a sweeper object plus a separate mutex-returning function
    // plus a separate vector-returning function -- destroys them in reverse
    // order of construction and the sweeper then locks a destroyed mutex.
    // That is a segfault at every service's teardown, and it is measured
    // rather than reasoned about.
    //
    // g_RegistryDestroyed has constant initialisation and therefore outlives
    // every dynamically initialised static, so a MaterializeDir destroyed
    // after the sweep still has something valid to test.
    //-----------------------------------------------------------------------
    bool g_RegistryDestroyed = false;

    class pf_ZimplSeam_DirRegistry
    {
    public:
        ~pf_ZimplSeam_DirRegistry()
        {
            const std::lock_guard<std::mutex> guard(m_Mutex);

            for (size_t i = 0; i < m_Dirs.size(); ++i)
            {
                if (m_Dirs[i] != NULL)
                    m_Dirs[i]->close();
            }
            m_Dirs.clear();
            g_RegistryDestroyed = true;
        }

        void add(pf_ZimplSeam::MaterializeDir* dir)
        {
            const std::lock_guard<std::mutex> guard(m_Mutex);
            m_Dirs.push_back(dir);
        }

        void remove(pf_ZimplSeam::MaterializeDir* dir)
        {
            const std::lock_guard<std::mutex> guard(m_Mutex);

            for (size_t i = 0; i < m_Dirs.size(); ++i)
            {
                if (m_Dirs[i] == dir)
                {
                    m_Dirs[i] = NULL;
                    return;
                }
            }
        }

    private:
        std::mutex                                 m_Mutex;
        std::vector<pf_ZimplSeam::MaterializeDir*> m_Dirs;
    };

    pf_ZimplSeam_DirRegistry& dirRegistry()
    {
        static pf_ZimplSeam_DirRegistry theRegistry;
        return theRegistry;
    }

    /// mkdir every component of path, tolerating components that exist.
    bool makeDirectoryPath(const std::string& path, std::string& error)
    {
        std::string partial;

        for (size_t i = 0; i <= path.size(); ++i)
        {
            if (i < path.size() && path[i] != '/')
            {
                partial += path[i];
                continue;
            }
            if (i < path.size())
            {
                partial += '/';
                if (partial == "/")
                    continue;
            }

            std::string component = partial;
            if (!component.empty() && component[component.size() - 1] == '/')
                component.erase(component.size() - 1);

            if (component.empty())
                continue;

            if (::mkdir(component.c_str(), 0700) != 0 && errno != EEXIST)
            {
                error = "mkdir(\"" + component + "\") failed: " +
                        std::strerror(errno);
                return false;
            }
        }
        return true;
    }

    //-----------------------------------------------------------------------
    // PF_ZIMPL_DUMP_DIR support.  Everything below runs only when the
    // variable is set; the gate itself is one getenv() in dumpRequest().
    //
    // The FORMAT -- the file names and the bytes -- is pf_StagingDump's,
    // because pf_App has to write the same bytes and cannot reach into this
    // translation unit.  dumpRequest() below is the conversion, which is all
    // an adapter is.  makeDirectoryPath() above stays here because
    // MaterializeDir calls it.
    //-----------------------------------------------------------------------
}

namespace pf_ZimplSeam
{
    pf_ZimplBackendKind backendFromEnv()
    {
        const char* const value = std::getenv(kBackendEnvVar);

        if (value != NULL && std::strcmp(value, "cli") == 0)
            return pf_ZimplBackendKind::CliProcess;

        return pf_ZimplBackendKind::InProcess;
    }

    const char* backendName(pf_ZimplBackendKind kind)
    {
        return (kind == pf_ZimplBackendKind::CliProcess) ? "cli" : "inprocess";
    }

    pf_ZimplCompiler& compiler(pf_ZimplBackendKind kind)
    {
        static std::unique_ptr<pf_ZimplCompiler> theInProcess =
            pf_ZimplCompiler::create(pf_ZimplBackendKind::InProcess);
        static std::unique_ptr<pf_ZimplCompiler> theCliProcess =
            pf_ZimplCompiler::create(pf_ZimplBackendKind::CliProcess);

        return (kind == pf_ZimplBackendKind::CliProcess) ? *theCliProcess
                                                         : *theInProcess;
    }

    pf_ZimplArtifact_Cache& cache()
    {
        static pf_ZimplArtifact_Cache theCache;
        return theCache;
    }

    pf_ZimplCompileResult compile(
        const pf_ZimplCompileRequest& request,
        pf_ZimplBackendKind           backend,
        bool&                         cacheHit)
    {
        const std::string digest = pf_ZimplCompiler::digest(request);

        // A non-blocking peek, which is exactly what get() is for: it answers
        // "is the answer already sitting there" without joining a flight.
        pf_ZimplCompileResult peeked;
        cacheHit = cache().get(digest, peeked);

        // No stream is swapped here: a service that compiles in
        // process installed installForeignStdoutGuard() before its first DDS
        // thread existed, and that buffer is the one std::cout already uses.
        return cache().compileCached(compiler(backend), request);
    }

    pf_ZimplCompileResult compileRevision(
        const pf_ZimplCompileRequest& request,
        pf_ZimplBackendKind           backend,
        const std::string&            site,
        bool&                         cacheHit,
        RevisionRecord&               record)
    {
        const pf_RawClock::time_point t0 = pf_RawClock::now();
        record = RevisionRecord();

        const std::string digest = pf_ZimplCompiler::digest(request);
        const std::shared_ptr<const pf_ZimplPatch::Held> held = heldAt(site);

        pf_ZimplCompileResult peeked;
        cacheHit = cache().get(digest, peeked);
        if (cacheHit)
        {
            pf_ZimplCompileResult result = cache().compileCached(compiler(backend), request);
            const bool same = held && pf_ZimplCompiler::digest(held->request) == digest;
            record.outcome     = same ? "unchanged" : "cached";
            record.changeClass = same ? "none" : (held ? "unknown" : "first");
            record.reason      = same ? "the revision's sources and data are the held model's"
                                      : "the artifact cache holds a model of these inputs";
            holdAt(site, request, result,
                   (same && result.symbolDigests.empty()) ? held->symbolDigests : result.symbolDigests);
            record.totalMs = msSince(t0);
            return result;
        }

        if (held && backend == pf_ZimplBackendKind::InProcess)
        {
            const pf_ZimplPatch::Result patched = pf_ZimplPatch::patch(*held, request);
            record.patchMs     = patched.totalMs;
            record.changeClass = patched.changeClass;
            record.reason      = patched.reason;
            if (patched.outcome != pf_ZimplPatch::Outcome::Recompile)
            {
                pf_ZimplCompileResult result;
                result.ok            = true;
                result.backendUsed   = pf_ZimplBackendKind::InProcess;
                result.requestDigest = digest;
                const std::string::size_type dot = request.entryFileName.find_last_of('.');
                const std::string base =
                    (dot == std::string::npos || dot == 0) ? request.entryFileName : request.entryFileName.substr(0, dot);
                pf_ZimplArtifact mps;
                mps.kind        = pf_ZimplArtifact::Kind::Mps;
                mps.logicalName = base + ".mps";
                mps.bytes       = patched.mps;
                result.artifacts.push_back(mps);
                pf_ZimplArtifact tbl;
                tbl.kind        = pf_ZimplArtifact::Kind::Tbl;
                tbl.logicalName = base + ".tbl";
                tbl.bytes       = patched.tbl;
                result.artifacts.push_back(tbl);
                if (!patched.diagnostics.empty()) result.diagnostics.push_back(patched.diagnostics);
                result.timing.compileMs = patched.evaluateMs;
                result.timing.writeMs   = patched.spliceMs;
                result.timing.totalMs   = patched.totalMs;
                result.symbolDigests    = patched.symbolDigests;

                result = cache().putIfAbsent(digest, [&result]() { return result; });
                holdAt(site, request, result, patched.symbolDigests);

                record.outcome = patched.outcome == pf_ZimplPatch::Outcome::Patched ? "patched" : "unchanged";
                record.columns = patched.columns;
                record.rows    = patched.rows;
                record.totalMs = msSince(t0);
                return result;
            }
        }
        else if (held)
        {
            record.changeClass = "unknown";
            record.reason      = "the command-line compiler compiles every revision";
        }
        else
        {
            record.changeClass = "first";
            record.reason      = "the first model compiled here";
        }

        pf_ZimplCompileRequest withDigests = request;
        if (backend == pf_ZimplBackendKind::InProcess) withDigests.digestSymbols = pf_ZimplPatch::digestNames(request);
        pf_ZimplCompileResult result = cache().compileCached(compiler(backend), withDigests);
        holdAt(site, request, result, result.symbolDigests);
        record.outcome = "recompiled";
        record.totalMs = msSince(t0);
        return result;
    }

    void emitRevision(
        const char*           role,
        const std::string&    revision,
        const RevisionRecord& record)
    {
        std::ostringstream line;

        line.setf(std::ios::fixed, std::ios::floatfield);
        line.precision(3);

        std::string reason = record.reason;
        std::replace(reason.begin(), reason.end(), '"', '\'');
        std::replace(reason.begin(), reason.end(), '\n', ' ');

        line << "PF_ZIMPL revision"
             << " role=" << role
             << " revision=" << (revision.empty() ? std::string("-") : revision)
             << " outcome=" << record.outcome
             << " class=" << record.changeClass
             << " columns=" << record.columns
             << " rows=" << record.rows
             << " patchMs=" << record.patchMs
             << " totalMs=" << record.totalMs
             << " reason=\"" << reason << "\""
             << "\n";

        std::cout << line.str();
        std::cout.flush();
    }

    void installForeignStdoutGuard()
    {
        if (g_ForeignStdoutGuardInstalled
            || backendFromEnv() != pf_ZimplBackendKind::InProcess)
            return;

        const int fd = ::dup(STDOUT_FILENO);
        if (fd < 0)
            return;

        std::cout.flush();

        // Never deleted and the dup never closed: std::cout holds the buffer
        // until the process ends, static destructors included.
        (void)std::cout.rdbuf(new pf_ZimplSeam_FdStreamBuf(fd));
        g_ForeignStdoutGuardInstalled = true;
    }

    void emitTiming(
        const char*                          role,
        pf_ZimplBackendKind                  backend,
        bool                                 cacheHit,
        const pf_ZimplCompileResult::Timing& timing)
    {
        std::ostringstream line;

        line.setf(std::ios::fixed, std::ios::floatfield);
        line.precision(3);

        line << "PF_ZIMPL timing"
             << " role=" << role
             << " backend=" << backendName(backend)
             << " cacheHit=" << (cacheHit ? 1 : 0)
             << " totalMs=" << timing.totalMs
             << " stageMs=" << timing.stageMs
             << " compileMs=" << timing.compileMs
             << " writeMs=" << timing.writeMs
             << "\n";

        std::cout << line.str();
        std::cout.flush();
    }

    std::string diagnosticsText(const pf_ZimplCompileResult& result)
    {
        std::string text;

        for (size_t i = 0; i < result.diagnostics.size(); ++i)
        {
            if (!text.empty())
                text += "\n";
            text += result.diagnostics[i];
        }
        return text;
    }

    std::vector<std::string> warningLines(const pf_ZimplCompileResult& result)
    {
        std::vector<std::string> lines;
        const std::string text   = diagnosticsText(result);
        const std::string marker = "--- Warning";

        size_t start = 0;
        while (start < text.size())
        {
            size_t end = text.find('\n', start);
            if (end == std::string::npos) end = text.size();

            std::string line = text.substr(start, end - start);
            if (!line.empty() && line[line.size() - 1] == '\r')
                line.erase(line.size() - 1);
            if (line.compare(0, marker.size(), marker) == 0)
                lines.push_back(line);

            start = end + 1;
        }
        return lines;
    }

    bool isSecondObjectiveWarning(const std::string& warningLine)
    {
        return warningLine.find("--- Warning 223:") != std::string::npos;
    }

    void addOrReplaceVirtualFile(
        std::vector<pf_ZimplVirtualFile>& files,
        const std::string&                logicalName,
        const std::string&                bytes)
    {
        for (size_t i = 0; i < files.size(); ++i)
        {
            if (files[i].logicalName == logicalName)
            {
                files[i].bytes = bytes;
                return;
            }
        }

        pf_ZimplVirtualFile file;
        file.logicalName = logicalName;
        file.bytes       = bytes;
        files.push_back(file);
    }

    //-----------------------------------------------------------------------
    // dumpRequest -- PF_ZIMPL_DUMP_DIR, AN ADAPTER.  See the
    // header for the contract.  The FIRST statement is the gate: unset
    // or empty and this function has done one getenv() and nothing else.
    //
    // Everything below is CONVERSION.  The format -- request.txt's lines, the
    // sources/ and data/ layout, the sanitized-name mapping and the
    // blocks.txt -- is pf_StagingDump::writeUnit()'s, so that pf_App
    // --dry-run --dump-staging, which holds a plan and no compile request,
    // writes the same bytes through the same code rather than through a second
    // reading of the same rules.
    //-----------------------------------------------------------------------
    void dumpRequest(
        const pf_ZimplCompileRequest& request,
        const char*                   role,
        const std::string&            serviceId,
        const std::string&            moduleId,
        unsigned long long            seq,
        const std::unordered_map<unsigned long long, int>& blocksByServiceId)
    {
        const char* const root = std::getenv(kDumpEnvVar);

        if (root == NULL || root[0] == '\0')
            return;

        std::ostringstream unitDir;
        unitDir << root << "/" << serviceId << "/m" << moduleId << "-c" << seq;

        std::vector<pf_StagingDump::File> sources;
        sources.reserve(request.sourceFiles.size());
        for (size_t i = 0; i < request.sourceFiles.size(); ++i)
        {
            pf_StagingDump::File file;
            file.logicalName = request.sourceFiles[i].logicalName;
            file.bytes       = request.sourceFiles[i].bytes;
            sources.push_back(file);
        }

        std::vector<pf_StagingDump::File> data;
        data.reserve(request.dataFiles.size());
        for (size_t i = 0; i < request.dataFiles.size(); ++i)
        {
            pf_StagingDump::File file;
            file.logicalName = request.dataFiles[i].logicalName;
            file.bytes       = request.dataFiles[i].bytes;
            data.push_back(file);
        }

        // m_AssociatedSubprobsBlocks is an unordered_map keyed by SERVICE id,
        // and blocks.txt is ordered by BLOCK, so the pairs are laid out by
        // block here.  The map's own numbering is dense from 0 -- the wire
        // listener increments once per assocSubprob_seq element -- but this
        // does not assume that: it sorts, so a sparse or repeated numbering
        // still comes out ascending rather than silently reordered.
        std::vector<pf_StagingDump::Block> blocks;
        blocks.reserve(blocksByServiceId.size());
        for (std::unordered_map<unsigned long long, int>::const_iterator it =
                 blocksByServiceId.begin();
             it != blocksByServiceId.end();
             ++it)
        {
            pf_StagingDump::Block block;
            block.serviceId = std::to_string(it->first);
            block.block     = it->second;
            blocks.push_back(block);
        }
        std::sort(
            blocks.begin(),
            blocks.end(),
            [](const pf_StagingDump::Block& lhs,
               const pf_StagingDump::Block& rhs)
            {
                if (lhs.block != rhs.block) return lhs.block < rhs.block;
                return lhs.serviceId < rhs.serviceId;
            });

        pf_StagingDump::writeUnit(
            unitDir.str(),
            role,
            request.entryFileName,
            (request.conNameFormat == pf_ZimplConNameForm::Full)
                ? pf_StagingDump::ConNameForm::Full
                : pf_StagingDump::ConNameForm::Default,
            request.generateTbl,
            (request.storageMode == pf_ZimplStorageMode::Hybrid)
                ? pf_StagingDump::StorageMode::Hybrid
                : pf_StagingDump::StorageMode::MemoryOnly,
            sources,
            data,
            blocks);
    }

    //-----------------------------------------------------------------------
    // MaterializeDir
    //-----------------------------------------------------------------------

    MaterializeDir::MaterializeDir()
    {
        if (!g_RegistryDestroyed)
            dirRegistry().add(this);
    }

    MaterializeDir::~MaterializeDir()
    {
        close();

        if (!g_RegistryDestroyed)
            dirRegistry().remove(this);
    }

    bool MaterializeDir::open(
        const std::string& serviceId,
        const std::string& campaign,
        std::string&       error,
        bool&              usedFallback)
    {
        // "REMOVED at the next setup for the same module": the previous
        // campaign's directory goes before the new one is created.
        close();

        usedFallback = false;
        error.clear();

        const char* const override = std::getenv(kMaterializeEnvVar);
        const bool overridden = (override != NULL && override[0] != '\0');

        // The account's own root (pf_ZimplShm.h) unless overridden; a root that is not this account's to use is an
        // error that takes the working-directory fallback below.
        std::string firstError;
        std::string root = overridden ? std::string(override) : (pf_ZimplAccountRoot() + "/run");
        const bool rootUsable = overridden || pf_ZimplPrivateDirectory(pf_ZimplAccountRoot(), firstError);

        // One directory per process under the service's: the files of two processes of one service -- two runs of
        // one document, on any wire -- are never the same files.
        const std::string leaf = "/" + serviceId + "/p" + std::to_string(static_cast<long>(::getpid())) + "/" + campaign;

        if (rootUsable)
            sweepGoneProcesses(root + "/" + serviceId);

        if (!rootUsable || !makeDirectoryPath(root + leaf, firstError))
        {
            // /dev/shm unavailable and no explicit override: the CLI-era
            // behaviour is the working directory.  An explicit override is
            // never second-guessed -- a caller that named a root and got an
            // error wants the error.
            if (overridden)
            {
                error = firstError;
                return false;
            }

            root = kCwdRoot;
            sweepGoneProcesses(root + "/" + serviceId);

            std::string secondError;
            if (!makeDirectoryPath(root + leaf, secondError))
            {
                error = firstError + "; working-directory fallback also failed: " +
                        secondError;
                return false;
            }
            usedFallback = true;
        }

        m_Path = root + leaf;
        m_Files.clear();
        return true;
    }

    bool MaterializeDir::write(
        const std::string& name,
        const std::string& bytes,
        std::string&       error)
    {
        error.clear();

        if (m_Path.empty())
        {
            error = "the materialization directory is not open";
            return false;
        }

        const std::string full = pathFor(name);

        FILE* const file = ::fopen(full.c_str(), "wb");
        if (file == NULL)
        {
            error = "fopen(\"" + full + "\") failed: " + std::strerror(errno);
            return false;
        }

        const size_t written =
            bytes.empty() ? 0U
                          : ::fwrite(bytes.data(), 1, bytes.size(), file);

        const bool complete = (written == bytes.size());
        const bool closed   = (::fclose(file) == 0);

        if (!complete || !closed)
        {
            error = "write of \"" + full + "\" did not complete";
            (void)::unlink(full.c_str());
            return false;
        }

        for (size_t i = 0; i < m_Files.size(); ++i)
        {
            if (m_Files[i] == name)
                return true;
        }
        m_Files.push_back(name);
        return true;
    }

    void MaterializeDir::close()
    {
        if (m_Path.empty())
            return;

        // R12: enumerated unlink of exactly what write() produced.  No glob,
        // no recursive delete.
        for (size_t i = 0; i < m_Files.size(); ++i)
            (void)::unlink(pathFor(m_Files[i]).c_str());

        (void)::rmdir(m_Path.c_str());

        // The process's and the service's directories are scaffolding this
        // object created, so they are reclaimed too -- but only by rmdir(),
        // which refuses a directory that is not empty. A second campaign of
        // this process, or another process of the same service, therefore
        // costs nothing here.
        const std::string::size_type processEnd = m_Path.rfind('/');
        if (processEnd != std::string::npos && processEnd > 0)
        {
            const std::string processDir = m_Path.substr(0, processEnd);
            if (::rmdir(processDir.c_str()) == 0)
            {
                const std::string::size_type serviceEnd = processDir.rfind('/');
                if (serviceEnd != std::string::npos && serviceEnd > 0)
                    (void)::rmdir(processDir.substr(0, serviceEnd).c_str());
            }
        }

        m_Files.clear();
        m_Path.clear();
    }

    bool MaterializeDir::isOpen() const
    {
        return !m_Path.empty();
    }

    const std::string& MaterializeDir::path() const
    {
        return m_Path;
    }

    std::string MaterializeDir::pathFor(const std::string& name) const
    {
        return m_Path + "/" + name;
    }
}
