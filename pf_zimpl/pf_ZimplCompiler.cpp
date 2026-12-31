//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_ZimplCompiler -- staging, validation, digests, and the two backends.
//
//  The interesting decisions, all of them recorded in
//  docs/design/pf_zimpl_compiler.md:
//
//   * Staging, not mio_add_strg_file().  Survey S7 prices both and recommends
//     staging first: it keeps everything except the process boundary identical
//     while byte parity is being established, so a parity failure has one
//     candidate cause instead of two.  The in-memory seam is pinned in S7 and
//     is the next step, not this one.
//   * One mutex for both backends (D7), taken around staging, compile and
//     cleanup -- the chdir inside the bridge is process-global too.
//   * The digest is backend-independent and covers the pinned vendor commit,
//     so a vendor bump changes every digest.
//

#include "pf_ZimplCompiler.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>

#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "pf_Hash.h"
#include "pf_ZimplShm.h"

namespace
{

const size_t      PF_ZIMPL_MAX_NAME_LEN  = 200;
const char* const PF_ZIMPL_CLI           = "zimpl";
const char* const PF_ZIMPL_CLI_STDOUT    = "pf_zimpl_stdout.txt";
const char* const PF_ZIMPL_CLI_STDERR    = "pf_zimpl_stderr.txt";

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

/// zimpl.c's strip_extension(strip_path(name)) for a name already known to
/// carry no path separator: everything before the last '.', or the whole name.
std::string baseName(const std::string& entry)
{
    const std::string::size_type dot = entry.find_last_of('.');

    if (dot == std::string::npos || dot == 0)
        return entry;

    return entry.substr(0, dot);
}

bool isDirectory(const std::string& path)
{
    struct stat st;

    if (::stat(path.c_str(), &st) != 0)
        return false;

    return S_ISDIR(st.st_mode);
}

/// Remove a staging directory and everything in it.  One level is all the
/// design produces; the recursion is there so that a surprise cannot leave a
/// tmpfs directory behind.
void removeTree(const std::string& path)
{
    DIR* const dir = ::opendir(path.c_str());

    if (dir != NULL)
    {
        struct dirent* entry;

        while ((entry = ::readdir(dir)) != NULL)
        {
            const std::string name = entry->d_name;

            if (name == "." || name == "..")
                continue;

            const std::string child = path + "/" + name;

            if (isDirectory(child))
                removeTree(child);
            else
                (void)::unlink(child.c_str());
        }
        (void)::closedir(dir);
    }
    (void)::rmdir(path.c_str());
}

bool writeWholeFile(const std::string& path, const std::string& bytes, std::string& error)
{
    FILE* const fp = ::fopen(path.c_str(), "wb");

    if (fp == NULL)
    {
        error = "could not create " + path + ": " + std::strerror(errno);
        return false;
    }
    bool ok = true;

    if (!bytes.empty())
        ok = (::fwrite(bytes.data(), 1, bytes.size(), fp) == bytes.size());

    if (::fclose(fp) != 0)
        ok = false;

    if (!ok)
        error = "could not write " + path + ": " + std::strerror(errno);

    return ok;
}

bool readWholeFile(const std::string& path, std::string& bytes)
{
    FILE* const fp = ::fopen(path.c_str(), "rb");

    if (fp == NULL)
        return false;

    char   buf[8192];
    size_t n;

    bytes.clear();

    while ((n = ::fread(buf, 1, sizeof(buf), fp)) > 0)
        bytes.append(buf, n);

    const bool ok = (::ferror(fp) == 0);

    (void)::fclose(fp);

    return ok;
}

/// The one place a request's files are enumerated in a defined order: sources
/// then data, sorted by logical name.  Both the digest and the staging step use
/// it, so the two can never disagree about what a request contains.
std::vector<const pf_ZimplVirtualFile*> orderedFiles(const pf_ZimplCompileRequest& request)
{
    std::vector<const pf_ZimplVirtualFile*> files;

    files.reserve(request.sourceFiles.size() + request.dataFiles.size());

    for (size_t i = 0; i < request.sourceFiles.size(); ++i)
        files.push_back(&request.sourceFiles[i]);
    for (size_t i = 0; i < request.dataFiles.size(); ++i)
        files.push_back(&request.dataFiles[i]);

    std::sort(files.begin(), files.end(),
        [](const pf_ZimplVirtualFile* a, const pf_ZimplVirtualFile* b)
        {
            return a->logicalName < b->logicalName;
        });

    return files;
}

/// The CliProcess backend's define rule.  Deliberately stricter than what the
/// InProcess backend accepts, because these tokens are handed to /bin/sh:
/// name=value, with an identifier on the left and a conservative literal on
/// the right. Both backends require an identifier and a nonempty value.
/// The CLI additionally restricts the value's characters because its tokens
/// reach a shell; the in-process backend can install printable string values.
std::string validateDefineForShell(const std::string& define)
{
    const std::string::size_type eq = define.find('=');

    if (eq == std::string::npos || eq == 0 || eq + 1 == define.size())
        return "define must be name=value";

    if (define.size() > PF_ZIMPL_MAX_NAME_LEN * 2)
        return "define is too long";

    const std::string name  = define.substr(0, eq);
    const std::string value = define.substr(eq + 1);

    if (!(std::isalpha(static_cast<unsigned char>(name[0])) || name[0] == '_'))
        return "define name must start with a letter or underscore";

    for (size_t i = 0; i < name.size(); ++i)
    {
        const unsigned char c = static_cast<unsigned char>(name[i]);

        if (!std::isalnum(c) && c != '_')
            return "define name must be alphanumeric or underscore";
    }
    for (size_t i = 0; i < value.size(); ++i)
    {
        const unsigned char c = static_cast<unsigned char>(value[i]);

        if (!std::isalnum(c) && c != '_' && c != '.' && c != '+' && c != '-')
            return "define value contains a character that is not safe on a command line";
    }
    return std::string();
}

/// The InProcess backend requires an ASCII identifier and a nonempty value.
/// Values may contain printable punctuation because no shell receives them.
/// Tokens remain bounded and cannot contain control characters.
std::string validateDefineForBridge(const std::string& define)
{
    if (define.empty())
        return "define is empty";

    if (define.size() > PF_ZIMPL_MAX_NAME_LEN * 2)
        return "define is too long";

    const std::string::size_type pf_equals = define.find('=');
    if (pf_equals == std::string::npos || pf_equals == 0 || pf_equals + 1 == define.size())
        return "define must be name=value";

    const auto pf_isIdentifierStart = [](unsigned char pf_character)
    {
        return (pf_character >= 'A' && pf_character <= 'Z') ||
               (pf_character >= 'a' && pf_character <= 'z') || pf_character == '_';
    };
    for (size_t pf_index = 0; pf_index < pf_equals; ++pf_index)
    {
        const unsigned char pf_character = static_cast<unsigned char>(define[pf_index]);
        if (!pf_isIdentifierStart(pf_character) &&
            !(pf_index != 0 && pf_character >= '0' && pf_character <= '9'))
            return "define name must be an ASCII identifier";
    }

    for (size_t i = 0; i < define.size(); ++i)
    {
        const unsigned char c = static_cast<unsigned char>(define[i]);

        if (c < 0x20 || c == 0x7F)
            return "define contains a control character";
    }
    return std::string();
}

std::string decimal(unsigned long long value)
{
    std::ostringstream os;
    os << value;
    return os.str();
}

} // namespace

// ---------------------------------------------------------------------------
// pf_ZimplCompiler -- the parts that are backend-independent
// ---------------------------------------------------------------------------

pf_ZimplCompiler::pf_ZimplCompiler()
{
}

pf_ZimplCompiler::~pf_ZimplCompiler()
{
}

const std::string* pf_ZimplCompileResult::artifact(pf_ZimplArtifact::Kind kind) const
{
    for (size_t i = 0; i < artifacts.size(); ++i)
    {
        if (artifacts[i].kind == kind)
            return &artifacts[i].bytes;
    }
    return NULL;
}

std::string pf_ZimplCompiler::validateLogicalName(const std::string& name)
{
    if (name.empty())
        return "logical name is empty";

    if (name.size() > PF_ZIMPL_MAX_NAME_LEN)
        return "logical name is longer than 200 characters";

    if (name == "." || name == "..")
        return "logical name is a directory reference";

    // A leading '-' would be read as an option by the CLI; a leading '#' is a
    // popen command pipe inside Zimpl's own mio_open() (survey S7).
    if (name[0] == '-')
        return "logical name starts with '-'";

    if (name[0] == '#')
        return "logical name starts with '#'";

    for (size_t i = 0; i < name.size(); ++i)
    {
        const unsigned char c = static_cast<unsigned char>(name[i]);

        const bool allowed =
            std::isalnum(c) != 0 || c == '.' || c == '_' || c == '-';

        if (!allowed)
        {
            if (c == '/' || c == '\\')
                return "logical name contains a path separator";

            return "logical name contains a character outside [A-Za-z0-9._-]";
        }
    }
    return std::string();
}

std::string pf_ZimplCompiler::digest(const pf_ZimplCompileRequest& request)
{
    // A canonical serialisation: every field length-prefixed or newline-framed
    // so that no two different requests can produce the same byte stream.
    std::string canonical;

    canonical += "pf_zimpl_request/1\n";
    canonical += "zimpl=";
    canonical += pf_ZimplBridge_zimplCommit;
    canonical += "\nbridge=";
    canonical += pf_ZimplBridge_revision;
    canonical += "\nentry=";
    canonical += request.entryFileName;
    canonical += "\nconname=";
    canonical += (request.conNameFormat == pf_ZimplConNameForm::Full) ? "full" : "default";
    canonical += "\ntbl=";
    canonical += request.generateTbl ? "1" : "0";
    canonical += "\nstorage=";
    canonical += (request.storageMode == pf_ZimplStorageMode::Hybrid) ? "hybrid" : "memory";
    canonical += "\ndefines=";
    canonical += decimal(request.defines.size());
    canonical += "\n";

    for (size_t i = 0; i < request.defines.size(); ++i)
    {
        canonical += "D";
        canonical += decimal(request.defines[i].size());
        canonical += ":";
        canonical += request.defines[i];
        canonical += "\n";
    }

    const std::vector<const pf_ZimplVirtualFile*> files = orderedFiles(request);

    canonical += "files=";
    canonical += decimal(files.size());
    canonical += "\n";

    for (size_t i = 0; i < files.size(); ++i)
    {
        canonical += "F";
        canonical += decimal(files[i]->logicalName.size());
        canonical += ":";
        canonical += files[i]->logicalName;
        canonical += ":";
        canonical += decimal(files[i]->bytes.size());
        canonical += ":";
        canonical += files[i]->bytes;
        canonical += "\n";
    }

    return pf_Hash::sha256(canonical);
}

// ---------------------------------------------------------------------------
// Shared backend machinery
// ---------------------------------------------------------------------------

namespace
{

/// Everything a compile needs on disk, and the promise to take it away again.
class pf_ZimplStaging
{
public:
    pf_ZimplStaging()
    {
    }

    ~pf_ZimplStaging()
    {
        release();
    }

    /// Create the private directory and write the request's files into it.
    bool stage(const pf_ZimplCompileRequest& request,
               const std::string&            requestDigest,
               std::vector<std::string>&     diagnostics)
    {
        // The account's own root (pf_ZimplShm.h): /dev/shm/pf_zimpl-<uid>, else the account's own directory under
        // $TMPDIR (or /tmp), where shared memory is absent or its root is not this account's to use.
        std::string root = pf_ZimplAccountRoot();
        std::string why;

        if (!isDirectory("/dev/shm") || !pf_ZimplPrivateDirectory(root, why))
        {
            const char* const tmp = ::getenv("TMPDIR");
            const std::string fallback = pf_ZimplAccountRoot((tmp != NULL && tmp[0] != '\0') ? tmp : "/tmp");

            diagnostics.push_back(
                "pf_ZimplCompiler: " + (why.empty() ? std::string("/dev/shm is not available") : why) +
                "; staging under " + fallback + " instead (slower, and the products touch a real filesystem)");

            std::string fallbackWhy;
            if (!pf_ZimplPrivateDirectory(fallback, fallbackWhy))
            {
                diagnostics.push_back("pf_ZimplCompiler: could not use the staging root " + fallback + ": " + fallbackWhy);
                return false;
            }
            root = fallback;
        }

        // Content-addressed, so a leftover directory is recognisable.  A
        // collision can only come from another process -- this one holds the
        // compile mutex -- so the fallback disambiguates by pid rather than
        // trampling somebody else's compile.
        const std::string preferred = root + "/" + requestDigest;

        if (::mkdir(preferred.c_str(), 0700) == 0)
        {
            m_Path = preferred;
        }
        else
        {
            const int firstErrno = errno;

            for (int attempt = 0; attempt < 64 && m_Path.empty(); ++attempt)
            {
                const std::string candidate = preferred + "-" +
                    decimal(static_cast<unsigned long long>(::getpid())) + "-" +
                    decimal(static_cast<unsigned long long>(attempt));

                if (::mkdir(candidate.c_str(), 0700) == 0)
                    m_Path = candidate;
            }
            if (m_Path.empty())
            {
                diagnostics.push_back(
                    "pf_ZimplCompiler: could not create a staging directory under " + root +
                    ": " + std::strerror(firstErrno));
                return false;
            }
        }

        const std::vector<const pf_ZimplVirtualFile*> files = orderedFiles(request);

        for (size_t i = 0; i < files.size(); ++i)
        {
            std::string error;

            if (!writeWholeFile(m_Path + "/" + files[i]->logicalName, files[i]->bytes, error))
            {
                diagnostics.push_back("pf_ZimplCompiler: " + error);
                return false;
            }
        }
        return true;
    }

    const std::string& path() const { return m_Path; }

    /// Hand the directory to the caller (Hybrid, on success only).
    void keep() { m_Keep = true; }

    void release()
    {
        if (!m_Path.empty() && !m_Keep)
            removeTree(m_Path);

        m_Path.clear();
    }

private:
    pf_ZimplStaging(const pf_ZimplStaging&) = delete;
    pf_ZimplStaging& operator=(const pf_ZimplStaging&) = delete;

    std::string m_Path;
    bool        m_Keep = false;
};

/// The request checks both backends share.
bool validateRequest(const pf_ZimplCompileRequest& request,
                     bool                          forShell,
                     std::vector<std::string>&     diagnostics)
{
    bool ok = true;

    const std::string entryProblem = pf_ZimplCompiler::validateLogicalName(request.entryFileName);

    if (!entryProblem.empty())
    {
        diagnostics.push_back("pf_ZimplCompiler: entryFileName rejected: " + entryProblem);
        ok = false;
    }

    const std::vector<const pf_ZimplVirtualFile*> files = orderedFiles(request);

    bool sawEntry = false;

    for (size_t i = 0; i < files.size(); ++i)
    {
        const std::string problem = pf_ZimplCompiler::validateLogicalName(files[i]->logicalName);

        if (!problem.empty())
        {
            diagnostics.push_back(
                "pf_ZimplCompiler: input \"" + files[i]->logicalName + "\" rejected: " + problem);
            ok = false;
            continue;
        }
        // THE COMPILER'S OWN FILE NAMES: the CLI backend captures the child's
        // two streams under PF_ZIMPL_CLI_STDOUT and PF_ZIMPL_CLI_STDERR in the
        // staging directory, and the in-process backend its own under the .tmp
        // names (pf_ZimplBridge.cpp). An input of one of them would be
        // overwritten by the capture before the compiler read it, so neither
        // backend takes one.
        if (files[i]->logicalName == PF_ZIMPL_CLI_STDOUT || files[i]->logicalName == PF_ZIMPL_CLI_STDERR
            || files[i]->logicalName == "pf_zimpl_stdout.tmp" || files[i]->logicalName == "pf_zimpl_stderr.tmp")
        {
            diagnostics.push_back(
                "pf_ZimplCompiler: input \"" + files[i]->logicalName +
                "\" rejected: the compiler captures its own output under that name");
            ok = false;
            continue;
        }
        if (i > 0 && files[i]->logicalName == files[i - 1]->logicalName)
        {
            diagnostics.push_back(
                "pf_ZimplCompiler: duplicate input name \"" + files[i]->logicalName + "\"");
            ok = false;
        }
        if (files[i]->logicalName == request.entryFileName)
            sawEntry = true;
    }

    if (!sawEntry)
    {
        diagnostics.push_back(
            "pf_ZimplCompiler: the entry file \"" + request.entryFileName +
            "\" is not among the request's files");
        ok = false;
    }

    for (size_t i = 0; i < request.defines.size(); ++i)
    {
        const std::string problem = forShell
            ? validateDefineForShell(request.defines[i])
            : validateDefineForBridge(request.defines[i]);

        if (!problem.empty())
        {
            diagnostics.push_back(
                "pf_ZimplCompiler: define \"" + request.defines[i] + "\" rejected: " + problem);
            ok = false;
        }
    }
    return ok;
}

double msSince(const std::chrono::steady_clock::time_point& from)
{
    return std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - from).count();
}

// ---------------------------------------------------------------------------
// InProcess
// ---------------------------------------------------------------------------
class pf_ZimplCompilerInProcess : public pf_ZimplCompiler
{
public:
    pf_ZimplBackendKind kind() const override
    {
        return pf_ZimplBackendKind::InProcess;
    }

    pf_ZimplCompileResult compile(const pf_ZimplCompileRequest& request) override
    {
        pf_ZimplCompileResult result;

        result.backendUsed   = pf_ZimplBackendKind::InProcess;
        result.requestDigest = pf_ZimplCompiler::digest(request);

        const std::chrono::steady_clock::time_point tStart =
            std::chrono::steady_clock::now();

        if (!validateRequest(request, false, result.diagnostics))
        {
            result.exitStatus = EXIT_FAILURE;
            result.timing.totalMs = msSince(tStart);
            return result;
        }

        std::lock_guard<std::mutex> guard(pf_ZimplBridge_mutex());

        pf_ZimplStaging staging;

        if (!staging.stage(request, result.requestDigest, result.diagnostics))
        {
            result.exitStatus = EXIT_FAILURE;
            result.timing.totalMs = msSince(tStart);
            return result;
        }
        result.timing.stageMs = msSince(tStart);

        pf_ZimplBridgeInput in;

        in.stagingDir    = staging.path();
        in.entryFileName = request.entryFileName;
        in.defines       = request.defines;
        in.conNameForm   = request.conNameFormat;
        in.generateTbl   = request.generateTbl;
        in.digestSymbols = request.digestSymbols;

        pf_ZimplBridgeOutput out;

        (void)pf_ZimplBridge_compile(in, out);

        result.symbolDigests = out.symbolDigests;

        result.ok               = out.ok;
        result.timing.compileMs = out.compileMs;
        result.timing.writeMs   = out.writeMs;
        result.exitStatus       = out.ok ? 0 : (out.failureCode != 0 ? out.failureCode : EXIT_FAILURE);

        if (!out.diagnostics.empty())
            result.diagnostics.push_back(out.diagnostics);

        if (result.ok)
        {
            const std::string base = baseName(request.entryFileName);

            pf_ZimplArtifact mps;
            mps.kind        = pf_ZimplArtifact::Kind::Mps;
            mps.logicalName = base + ".mps";
            mps.bytes       = out.mps;
            result.artifacts.push_back(mps);

            if (request.generateTbl)
            {
                pf_ZimplArtifact tbl;
                tbl.kind        = pf_ZimplArtifact::Kind::Tbl;
                tbl.logicalName = base + ".tbl";
                tbl.bytes       = out.tbl;
                result.artifacts.push_back(tbl);
            }

            if (request.storageMode == pf_ZimplStorageMode::Hybrid)
            {
                bool wrote = true;

                for (size_t i = 0; i < result.artifacts.size(); ++i)
                {
                    std::string error;

                    if (!writeWholeFile(staging.path() + "/" + result.artifacts[i].logicalName,
                                        result.artifacts[i].bytes, error))
                    {
                        result.diagnostics.push_back("pf_ZimplCompiler: " + error);
                        wrote = false;
                    }
                }
                if (wrote)
                {
                    result.stagingPath = staging.path();
                    staging.keep();
                }
            }
        }
        result.timing.totalMs = msSince(tStart);

        return result;
    }
};

// ---------------------------------------------------------------------------
// CliProcess
// ---------------------------------------------------------------------------
class pf_ZimplCompilerCliProcess : public pf_ZimplCompiler
{
public:
    pf_ZimplBackendKind kind() const override
    {
        return pf_ZimplBackendKind::CliProcess;
    }

    pf_ZimplCompileResult compile(const pf_ZimplCompileRequest& request) override
    {
        pf_ZimplCompileResult result;

        result.backendUsed   = pf_ZimplBackendKind::CliProcess;
        result.requestDigest = pf_ZimplCompiler::digest(request);

        const std::chrono::steady_clock::time_point tStart =
            std::chrono::steady_clock::now();

        if (!validateRequest(request, true, result.diagnostics))
        {
            result.exitStatus = EXIT_FAILURE;
            result.timing.totalMs = msSince(tStart);
            return result;
        }

        std::lock_guard<std::mutex> guard(pf_ZimplBridge_mutex());

        pf_ZimplStaging staging;

        if (!staging.stage(request, result.requestDigest, result.diagnostics))
        {
            result.exitStatus = EXIT_FAILURE;
            result.timing.totalMs = msSince(tStart);
            return result;
        }
        result.timing.stageMs = msSince(tStart);

        // Exactly the command the services run today, plus the redirections
        // that keep the child's two streams apart -- the existing exec()
        // wrapper folds stderr into stdout, which would make the CLI backend
        // unable to reproduce its own goldens.
        std::string command = "cd '" + staging.path() + "' && " + PF_ZIMPL_CLI + " " +
                              request.entryFileName + " -t mps";

        if (request.conNameFormat == pf_ZimplConNameForm::Full)
            command += " -n cf";

        for (size_t i = 0; i < request.defines.size(); ++i)
            command += " -D " + request.defines[i];

        command += " >";
        command += PF_ZIMPL_CLI_STDOUT;
        command += " 2>";
        command += PF_ZIMPL_CLI_STDERR;

        const std::chrono::steady_clock::time_point tCompile =
            std::chrono::steady_clock::now();

        FILE* const pipe = ::popen(command.c_str(), "r");

        if (pipe == NULL)
        {
            result.diagnostics.push_back(
                "pf_ZimplCompiler: popen() failed for \"" + command + "\": " +
                std::strerror(errno));
            result.exitStatus     = -1;
            result.timing.totalMs = msSince(tStart);
            return result;
        }

        // Nothing comes back on the pipe -- both streams are redirected into
        // the staging directory -- but it is drained anyway so that pclose()
        // reports the child's status rather than a broken pipe.
        char buf[256];
        while (::fgets(buf, sizeof(buf), pipe) != NULL)
            ;

        const int closeStatus = ::pclose(pipe);

        result.timing.compileMs = msSince(tCompile);

        if (closeStatus != -1 && WIFEXITED(closeStatus))
            result.exitStatus = WEXITSTATUS(closeStatus);
        else
            result.exitStatus = -1;

        // The child's streams, always: reproducing what the process did is
        // this backend's entire contract.
        std::string childStdout;
        std::string childStderr;

        (void)readWholeFile(staging.path() + "/" + PF_ZIMPL_CLI_STDOUT, childStdout);
        (void)readWholeFile(staging.path() + "/" + PF_ZIMPL_CLI_STDERR, childStderr);

        pf_ZimplArtifact outText;
        outText.kind        = pf_ZimplArtifact::Kind::StdoutText;
        outText.logicalName = PF_ZIMPL_CLI_STDOUT;
        outText.bytes       = childStdout;
        result.artifacts.push_back(outText);

        pf_ZimplArtifact errText;
        errText.kind        = pf_ZimplArtifact::Kind::StderrText;
        errText.logicalName = PF_ZIMPL_CLI_STDERR;
        errText.bytes       = childStderr;
        result.artifacts.push_back(errText);

        if (!childStderr.empty())
            result.diagnostics.push_back(childStderr);

        const std::string base    = baseName(request.entryFileName);
        const std::string mpsName = base + ".mps";
        const std::string tblName = base + ".tbl";

        std::string mpsBytes;
        std::string tblBytes;

        const std::chrono::steady_clock::time_point tRead =
            std::chrono::steady_clock::now();

        const bool haveMps = readWholeFile(staging.path() + "/" + mpsName, mpsBytes);
        // The CLI writes the .tbl unconditionally for -t mps (survey S9);
        // generateTbl=false means "do not return it", not "do not produce it".
        const bool haveTbl = readWholeFile(staging.path() + "/" + tblName, tblBytes);

        result.timing.writeMs = msSince(tRead);

        result.ok = (result.exitStatus == 0) && haveMps && (!request.generateTbl || haveTbl);

        if (result.ok)
        {
            pf_ZimplArtifact mps;
            mps.kind        = pf_ZimplArtifact::Kind::Mps;
            mps.logicalName = mpsName;
            mps.bytes       = mpsBytes;
            result.artifacts.push_back(mps);

            if (request.generateTbl)
            {
                pf_ZimplArtifact tbl;
                tbl.kind        = pf_ZimplArtifact::Kind::Tbl;
                tbl.logicalName = tblName;
                tbl.bytes       = tblBytes;
                result.artifacts.push_back(tbl);
            }

            if (request.storageMode == pf_ZimplStorageMode::Hybrid)
            {
                result.stagingPath = staging.path();
                staging.keep();
            }
        }
        else
        {
            result.diagnostics.push_back(
                "pf_ZimplCompiler: CLI compile of \"" + request.entryFileName +
                "\" failed (exit " + decimal(static_cast<unsigned long long>(
                    result.exitStatus < 0 ? 255 : result.exitStatus)) + ")");
        }
        result.timing.totalMs = msSince(tStart);

        return result;
    }
};

} // namespace

std::unique_ptr<pf_ZimplCompiler> pf_ZimplCompiler::create(pf_ZimplBackendKind backend)
{
    if (backend == pf_ZimplBackendKind::CliProcess)
        return std::unique_ptr<pf_ZimplCompiler>(new pf_ZimplCompilerCliProcess());

    return std::unique_ptr<pf_ZimplCompiler>(new pf_ZimplCompilerInProcess());
}
