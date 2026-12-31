//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// Unit tests for the in-process Zimpl compiler.
//
// The parity harness (tests/tools/zimpl_parity.sh) proves the bytes.  What it
// cannot prove is everything that only exists because the compile happens
// INSIDE a long-lived process, which is precisely where the survey said the
// risk lies:
//
//   * the error path really is a caught longjmp and not an exit()
//     (survey S2, decision D2) -- so a failed compile is followed by a
//     successful one, in the same process, immediately;
//   * repeat compiles do not grow without bound, which is the S2 leak
//     inventory and the conname reset made measurable;
//   * conname_format() really is set on every compile, so an RMP compiled with
//     "-n cf" does not silently change the next subproblem (S8);
//   * the chdir is restored on both paths (S7);
//   * nothing reaches the process's stdout (S5, and the open question Z0 left);
//   * the digest identifies a request, and the name/define rules keep a
//     request away from a shell.
//
// The fixtures are the committed parity goldens: this test and the harness
// assert against the same bytes.

#include "pf_ZimplCompiler.h"
#include "pf_ZimplBridgeGlue.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <iostream>
#include <limits.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace
{

int g_Checks = 0;

void check(bool condition, const char* what)
{
    g_Checks++;
    if (!condition)
    {
        std::cerr << "FAIL: " << what << "\n";
        std::abort();
    }
}

const char* const kFixtures = PF_ZIMPL_FIXTURE_DIR;

std::string readFile(const std::string& path)
{
    std::string bytes;

    FILE* const fp = std::fopen(path.c_str(), "rb");

    if (fp == NULL)
        return bytes;

    char   buf[8192];
    size_t n;

    while ((n = std::fread(buf, 1, sizeof(buf), fp)) > 0)
        bytes.append(buf, n);

    (void)std::fclose(fp);

    return bytes;
}

bool endsWith(const std::string& s, const char* suffix)
{
    const size_t n = std::strlen(suffix);

    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

/// Build a request from a committed fixture case, exactly as case.env drives
/// the CLI.
pf_ZimplCompileRequest makeRequest(const std::string& caseName,
                                   const std::string& entry,
                                   pf_ZimplConNameForm form)
{
    pf_ZimplCompileRequest request;

    request.entryFileName = entry;
    request.conNameFormat = form;
    request.context.problemId = "pf002";
    request.context.serviceId = "pf_ZimplCompiler_Tests";
    request.context.requestId = caseName;

    const std::string inputs = std::string(kFixtures) + "/" + caseName + "/inputs";

    DIR* const dir = ::opendir(inputs.c_str());

    check(dir != NULL, "the fixture inputs directory can be opened");

    struct dirent* entryPtr;

    while ((entryPtr = ::readdir(dir)) != NULL)
    {
        const std::string name = entryPtr->d_name;

        if (name == "." || name == "..")
            continue;

        pf_ZimplVirtualFile file;

        file.logicalName = name;
        file.bytes       = readFile(inputs + "/" + name);

        if (endsWith(name, ".zpl"))
            request.sourceFiles.push_back(file);
        else
            request.dataFiles.push_back(file);
    }
    (void)::closedir(dir);

    return request;
}

std::string goldenBytes(const std::string& caseName, const std::string& fileName)
{
    return readFile(std::string(kFixtures) + "/" + caseName + "/golden/" + fileName);
}

std::string cwd()
{
    char buf[PATH_MAX];

    if (::getcwd(buf, sizeof(buf)) == NULL)
        return std::string();

    return std::string(buf);
}

/// Peak resident set size in kB, from /proc/self/status.  VmHWM never falls,
/// so a plateau is the only shape a bounded-leak claim can have.
long vmHwmKb()
{
    FILE* const fp = std::fopen("/proc/self/status", "r");

    if (fp == NULL)
        return -1;

    char line[256];
    long value = -1;

    while (std::fgets(line, sizeof(line), fp) != NULL)
    {
        if (std::strncmp(line, "VmHWM:", 6) == 0)
        {
            value = std::strtol(line + 6, NULL, 10);
            break;
        }
    }
    (void)std::fclose(fp);

    return value;
}

// ---------------------------------------------------------------------------

void testGoldenParityInProcess()
{
    const std::unique_ptr<pf_ZimplCompiler> compiler =
        pf_ZimplCompiler::create(pf_ZimplBackendKind::InProcess);

    const pf_ZimplCompileRequest rmp =
        makeRequest("rmp_pf002", "Pf.zpl", pf_ZimplConNameForm::Full);

    const pf_ZimplCompileResult rmpResult = compiler->compile(rmp);

    check(rmpResult.ok, "the RMP fixture compiles in process");
    check(rmpResult.backendUsed == pf_ZimplBackendKind::InProcess,
        "the in-process backend reports itself");
    check(rmpResult.artifact(pf_ZimplArtifact::Kind::Mps) != NULL,
        "the RMP compile produces an .mps");
    check(*rmpResult.artifact(pf_ZimplArtifact::Kind::Mps) ==
              goldenBytes("rmp_pf002", "Pf.mps"),
        "the in-process RMP .mps is byte-identical to the CLI golden");
    check(*rmpResult.artifact(pf_ZimplArtifact::Kind::Tbl) ==
              goldenBytes("rmp_pf002", "Pf.tbl"),
        "the in-process RMP .tbl is byte-identical to the CLI golden");

    const pf_ZimplCompileRequest sub =
        makeRequest("sub_pf002", "10058.zpl", pf_ZimplConNameForm::Default);

    const pf_ZimplCompileResult subResult = compiler->compile(sub);

    check(subResult.ok, "the subproblem fixture compiles in process");
    check(*subResult.artifact(pf_ZimplArtifact::Kind::Mps) ==
              goldenBytes("sub_pf002", "10058.mps"),
        "the in-process subproblem .mps is byte-identical to the CLI golden");
    check(*subResult.artifact(pf_ZimplArtifact::Kind::Tbl) ==
              goldenBytes("sub_pf002", "10058.tbl"),
        "the in-process subproblem .tbl is byte-identical to the CLI golden");
}

void testErrorRecovery()
{
    const std::unique_ptr<pf_ZimplCompiler> compiler =
        pf_ZimplCompiler::create(pf_ZimplBackendKind::InProcess);

    const pf_ZimplCompileRequest bad =
        makeRequest("err_syntax", "bad.zpl", pf_ZimplConNameForm::Default);

    const pf_ZimplCompileResult badResult = compiler->compile(bad);

    check(!badResult.ok, "a syntax error is reported as a failed compile");
    check(badResult.artifacts.empty(),
        "a failed in-process compile produces no artifacts at all");
    check(!badResult.diagnostics.empty(),
        "a failed in-process compile produces diagnostics");
    check(badResult.exitStatus != 0, "a failed compile reports a non-zero status");

    // The longjmp contract: the process is not merely alive, it is sound.
    const pf_ZimplCompileRequest rmp =
        makeRequest("rmp_pf002", "Pf.zpl", pf_ZimplConNameForm::Full);

    const pf_ZimplCompileResult rmpResult = compiler->compile(rmp);

    check(rmpResult.ok, "a good compile immediately after a failed one succeeds");
    check(*rmpResult.artifact(pf_ZimplArtifact::Kind::Mps) ==
              goldenBytes("rmp_pf002", "Pf.mps"),
        "the compile after a failure is still byte-identical to the golden");
}

void testRepeatCompiles()
{
    const std::unique_ptr<pf_ZimplCompiler> compiler =
        pf_ZimplCompiler::create(pf_ZimplBackendKind::InProcess);

    const pf_ZimplCompileRequest good =
        makeRequest("rmp_pf002", "Pf.zpl", pf_ZimplConNameForm::Full);
    const pf_ZimplCompileRequest bad =
        makeRequest("err_syntax", "bad.zpl", pf_ZimplConNameForm::Default);

    const std::string goodMps = goldenBytes("rmp_pf002", "Pf.mps");
    const std::string goodTbl = goldenBytes("rmp_pf002", "Pf.tbl");

    const int kIterations = 200;
    const int kSampleEvery = 10;

    std::vector<long>          series;
    std::vector<unsigned long> zimplHeld;
    long                       baseline = -1;

    for (int i = 1; i <= kIterations; ++i)
    {
        const bool wantGood = (i % 2) == 1;

        const pf_ZimplCompileResult result = compiler->compile(wantGood ? good : bad);

        if (wantGood)
        {
            check(result.ok, "the good compile in the repeat loop succeeds");
            check(*result.artifact(pf_ZimplArtifact::Kind::Mps) == goodMps,
                "every good compile in the repeat loop yields the golden .mps");
            check(*result.artifact(pf_ZimplArtifact::Kind::Tbl) == goodTbl,
                "every good compile in the repeat loop yields the golden .tbl");
        }
        else
        {
            check(!result.ok, "the bad compile in the repeat loop fails");
            check(result.artifacts.empty(),
                "every failed compile in the repeat loop produces no artifacts");
        }

        if ((i % kSampleEvery) == 0)
        {
            const long hwm = vmHwmKb();

            series.push_back(hwm);
            zimplHeld.push_back(pf_ZimplGlue_memUsed());

            if (i == 20)
                baseline = hwm;
        }
    }

    std::cout << "  VmHWM kB after 10,20,...," << kIterations << " compiles:";
    for (size_t i = 0; i < series.size(); ++i)
        std::cout << " " << series[i];
    std::cout << "\n";

    // What Zimpl's own accounting still holds between compiles. Everything a
    // successful compile allocates is released by the teardown, so this series
    // measures the S2 leak inventory directly: the conname pair a longjmp out
    // of a subto orphans, and the frames local_exit() drops.
    std::cout << "  mshell bytes held after the same compiles:";
    for (size_t i = 0; i < zimplHeld.size(); ++i)
        std::cout << " " << zimplHeld[i];
    std::cout << "\n";

    check(baseline > 0, "VmHWM is readable from /proc/self/status");
    check(!series.empty(), "the VmHWM series was sampled");

    const long finalHwm = series.back();

    // VmHWM is a high-water mark, so this is a plateau assertion: after the
    // arenas have grown once, 180 further compiles must not move it by more
    // than a quarter.
    check(finalHwm <= (baseline * 5) / 4,
        "peak RSS plateaus across 200 alternating compiles");

    // The Zimpl-accounted residue is what the survey predicted it would be:
    // small, bounded per failed compile, and not growing with the successful
    // ones. A megabyte is three orders of magnitude above the measured value
    // and two below anything that would matter to a service.
    check(!zimplHeld.empty() && zimplHeld.back() < 1024UL * 1024UL,
        "Zimpl's own accounting holds a bounded amount between compiles");
}

void testConNameIsolation()
{
    // The S8 leak made testable: cform is a process-global that no *_exit
    // resets, so a subproblem compiled after an RMP would inherit "-n cf" if
    // the bridge did not set the format explicitly every time.
    const std::unique_ptr<pf_ZimplCompiler> compiler =
        pf_ZimplCompiler::create(pf_ZimplBackendKind::InProcess);

    const pf_ZimplCompileResult rmpResult =
        compiler->compile(makeRequest("rmp_pf002", "Pf.zpl", pf_ZimplConNameForm::Full));

    check(rmpResult.ok, "the RMP compiles with the full constraint-name form");

    const pf_ZimplCompileResult subResult =
        compiler->compile(makeRequest("sub_pf002", "10058.zpl", pf_ZimplConNameForm::Default));

    check(subResult.ok, "the subproblem compiles after the RMP");
    check(*subResult.artifact(pf_ZimplArtifact::Kind::Mps) ==
              goldenBytes("sub_pf002", "10058.mps"),
        "a Default compile after a Full compile still yields the Default golden .mps");
    check(*subResult.artifact(pf_ZimplArtifact::Kind::Tbl) ==
              goldenBytes("sub_pf002", "10058.tbl"),
        "a Default compile after a Full compile still yields the Default golden .tbl");
}

void testCwdRestoration()
{
    const std::unique_ptr<pf_ZimplCompiler> compiler =
        pf_ZimplCompiler::create(pf_ZimplBackendKind::InProcess);

    const std::string before = cwd();

    check(!before.empty(), "the working directory is readable");

    (void)compiler->compile(makeRequest("rmp_pf002", "Pf.zpl", pf_ZimplConNameForm::Full));

    check(cwd() == before, "the working directory is restored after a successful compile");

    (void)compiler->compile(makeRequest("err_syntax", "bad.zpl", pf_ZimplConNameForm::Default));

    check(cwd() == before, "the working directory is restored after a failed compile");
}

void testStdoutSilence()
{
    // Zimpl's banner and its statistics both go to stdout, and the library
    // default verbosity is the only thing keeping them there.  A service that
    // compiles in process must not print.
    const std::unique_ptr<pf_ZimplCompiler> compiler =
        pf_ZimplCompiler::create(pf_ZimplBackendKind::InProcess);

    std::fflush(stdout);

    char templ[] = "/tmp/pf_zimpl_stdout_XXXXXX";
    const int tmpFd = ::mkstemp(templ);

    check(tmpFd >= 0, "a scratch file for the stdout capture can be created");
    (void)::unlink(templ);

    const int savedFd = ::dup(STDOUT_FILENO);
    check(savedFd >= 0, "stdout can be duplicated");

    check(::dup2(tmpFd, STDOUT_FILENO) >= 0, "stdout can be redirected");

    const pf_ZimplCompileResult result =
        compiler->compile(makeRequest("rmp_pf002", "Pf.zpl", pf_ZimplConNameForm::Full));

    std::fflush(stdout);
    (void)::dup2(savedFd, STDOUT_FILENO);
    (void)::close(savedFd);

    const off_t written = ::lseek(tmpFd, 0, SEEK_END);
    (void)::close(tmpFd);

    check(result.ok, "the compile under the stdout capture succeeded");
    check(written == 0, "an in-process compile writes zero bytes to stdout");
}

void testDigestStability()
{
    pf_ZimplCompileRequest a =
        makeRequest("rmp_pf002", "Pf.zpl", pf_ZimplConNameForm::Full);
    pf_ZimplCompileRequest b =
        makeRequest("rmp_pf002", "Pf.zpl", pf_ZimplConNameForm::Full);

    const std::string digestA = pf_ZimplCompiler::digest(a);

    check(digestA.size() == 64, "the digest is a SHA-256 in hex");
    check(digestA == pf_ZimplCompiler::digest(b),
        "two identical requests have the same digest");

    // The digest must not depend on the order the caller happened to collect
    // the files in.
    pf_ZimplCompileRequest reordered = a;
    std::reverse(reordered.dataFiles.begin(), reordered.dataFiles.end());
    check(digestA == pf_ZimplCompiler::digest(reordered),
        "the digest does not depend on the order of the input files");

    // ... but it must depend on everything else.
    pf_ZimplCompileRequest oneByte = a;
    check(!oneByte.dataFiles.empty(), "the fixture carries data files");
    oneByte.dataFiles[0].bytes += " ";
    check(digestA != pf_ZimplCompiler::digest(oneByte),
        "one byte of one input changes the digest");

    pf_ZimplCompileRequest renamed = a;
    renamed.dataFiles[0].logicalName += "x";
    check(digestA != pf_ZimplCompiler::digest(renamed),
        "renaming an input changes the digest");

    pf_ZimplCompileRequest otherForm = a;
    otherForm.conNameFormat = pf_ZimplConNameForm::Default;
    check(digestA != pf_ZimplCompiler::digest(otherForm),
        "the constraint-name format changes the digest");

    pf_ZimplCompileRequest noTbl = a;
    noTbl.generateTbl = false;
    check(digestA != pf_ZimplCompiler::digest(noTbl),
        "asking for no translation table changes the digest");

    pf_ZimplCompileRequest defined = a;
    defined.defines.push_back("N=3");
    check(digestA != pf_ZimplCompiler::digest(defined),
        "adding a define changes the digest");

    pf_ZimplCompileRequest context = a;
    context.context.requestId = "a-different-request";
    check(digestA == pf_ZimplCompiler::digest(context),
        "the request id is provenance, not identity");

    // The two backends agree about what a request IS.
    const std::unique_ptr<pf_ZimplCompiler> inproc =
        pf_ZimplCompiler::create(pf_ZimplBackendKind::InProcess);
    const std::unique_ptr<pf_ZimplCompiler> cli =
        pf_ZimplCompiler::create(pf_ZimplBackendKind::CliProcess);

    check(inproc->compile(a).requestDigest == cli->compile(a).requestDigest,
        "both backends report the same digest for the same request");
}

void testNameAndDefineRules()
{
    check(!pf_ZimplCompiler::validateLogicalName("/etc/passwd").empty(),
        "an absolute path is rejected as a logical name");
    check(!pf_ZimplCompiler::validateLogicalName("../Pf.zpl").empty(),
        "a parent-directory reference is rejected");
    check(!pf_ZimplCompiler::validateLogicalName("sub/Pf.zpl").empty(),
        "a nested path is rejected");
    check(!pf_ZimplCompiler::validateLogicalName("#cat /etc/passwd").empty(),
        "a '#'-leading name -- Zimpl's own popen pipe -- is rejected");
    check(!pf_ZimplCompiler::validateLogicalName("-t").empty(),
        "a '-'-leading name is rejected");
    check(!pf_ZimplCompiler::validateLogicalName("a;rm -rf b").empty(),
        "a name with shell punctuation is rejected");
    check(!pf_ZimplCompiler::validateLogicalName(std::string(201, 'a')).empty(),
        "an over-long name is rejected");
    check(pf_ZimplCompiler::validateLogicalName("Pf.zpl").empty(),
        "an ordinary model name is accepted");
    check(pf_ZimplCompiler::validateLogicalName("add_rem_segments.data").empty(),
        "an ordinary data name is accepted");

    // A rejected name never reaches either backend.
    for (int backend = 0; backend < 2; ++backend)
    {
        const std::unique_ptr<pf_ZimplCompiler> compiler = pf_ZimplCompiler::create(
            backend == 0 ? pf_ZimplBackendKind::InProcess : pf_ZimplBackendKind::CliProcess);

        pf_ZimplCompileRequest request =
            makeRequest("rmp_pf002", "Pf.zpl", pf_ZimplConNameForm::Full);

        pf_ZimplVirtualFile hostile;
        hostile.logicalName = "../escape.data";
        hostile.bytes       = "1\n";
        request.dataFiles.push_back(hostile);

        const pf_ZimplCompileResult result = compiler->compile(request);

        check(!result.ok, "a request carrying a path-escaping name is refused");
        check(result.artifacts.empty(), "a refused request produces no artifacts");
        check(!result.diagnostics.empty(), "a refused request explains itself");
    }

    // The documented asymmetry.  A define carrying shell punctuation cannot be
    // handed to /bin/sh, so the CLI backend refuses the request outright; the
    // in-process backend never touches a shell, so the same define is passed
    // to zpl_add_parameter(), which warns about it and ignores it -- the
    // compile succeeds and its output is unchanged.
    pf_ZimplCompileRequest hostileDefine =
        makeRequest("rmp_pf002", "Pf.zpl", pf_ZimplConNameForm::Full);
    hostileDefine.defines.push_back("EVIL=$(touch /tmp/pf_zimpl_pwned)");

    const std::unique_ptr<pf_ZimplCompiler> cli =
        pf_ZimplCompiler::create(pf_ZimplBackendKind::CliProcess);

    const pf_ZimplCompileResult cliResult = cli->compile(hostileDefine);

    check(!cliResult.ok, "the CLI backend refuses a define with shell punctuation");
    check(::access("/tmp/pf_zimpl_pwned", F_OK) != 0,
        "the refused define did not reach a shell");

    const std::unique_ptr<pf_ZimplCompiler> inproc =
        pf_ZimplCompiler::create(pf_ZimplBackendKind::InProcess);

    const pf_ZimplCompileResult inprocResult = inproc->compile(hostileDefine);

    check(inprocResult.ok, "the in-process backend compiles inertly with the same define");
    check(*inprocResult.artifact(pf_ZimplArtifact::Kind::Mps) ==
              goldenBytes("rmp_pf002", "Pf.mps"),
        "an ignored define changes no output byte");
    check(::access("/tmp/pf_zimpl_pwned", F_OK) != 0,
        "the in-process define did not reach a shell either");
}

void testCliBackendParity()
{
    // Not a substitute for the harness, which compares what a real process
    // left on a real filesystem.  This is the facade's own claim: the two
    // backends return the same bytes through the same API.
    const std::unique_ptr<pf_ZimplCompiler> cli =
        pf_ZimplCompiler::create(pf_ZimplBackendKind::CliProcess);

    const pf_ZimplCompileResult result =
        cli->compile(makeRequest("rmp_pf002", "Pf.zpl", pf_ZimplConNameForm::Full));

    check(result.ok, "the CLI backend compiles the RMP fixture");
    check(*result.artifact(pf_ZimplArtifact::Kind::Mps) == goldenBytes("rmp_pf002", "Pf.mps"),
        "the CLI backend's .mps is the golden");
    check(*result.artifact(pf_ZimplArtifact::Kind::Tbl) == goldenBytes("rmp_pf002", "Pf.tbl"),
        "the CLI backend's .tbl is the golden");
    check(result.artifact(pf_ZimplArtifact::Kind::StdoutText) != NULL,
        "the CLI backend reports the child's stdout");
}

void testHybridStorage()
{
    const std::unique_ptr<pf_ZimplCompiler> compiler =
        pf_ZimplCompiler::create(pf_ZimplBackendKind::InProcess);

    pf_ZimplCompileRequest request =
        makeRequest("rmp_pf002", "Pf.zpl", pf_ZimplConNameForm::Full);
    request.storageMode = pf_ZimplStorageMode::Hybrid;

    const pf_ZimplCompileResult result = compiler->compile(request);

    check(result.ok, "a Hybrid compile succeeds");
    check(!result.stagingPath.empty(), "a Hybrid compile reports its staging directory");
    check(readFile(result.stagingPath + "/Pf.mps") == goldenBytes("rmp_pf002", "Pf.mps"),
        "a Hybrid compile leaves the .mps on disk");
    check(readFile(result.stagingPath + "/Pf.tbl") == goldenBytes("rmp_pf002", "Pf.tbl"),
        "a Hybrid compile leaves the .tbl on disk");

    // The caller owns it, so the caller removes it.
    (void)::unlink((result.stagingPath + "/Pf.mps").c_str());
    (void)::unlink((result.stagingPath + "/Pf.tbl").c_str());

    DIR* const dir = ::opendir(result.stagingPath.c_str());
    if (dir != NULL)
    {
        struct dirent* entry;

        while ((entry = ::readdir(dir)) != NULL)
        {
            const std::string name = entry->d_name;

            if (name != "." && name != "..")
                (void)::unlink((result.stagingPath + "/" + name).c_str());
        }
        (void)::closedir(dir);
    }
    (void)::rmdir(result.stagingPath.c_str());

    // MemoryOnly leaves nothing behind, on either path.
    pf_ZimplCompileRequest memoryOnly =
        makeRequest("rmp_pf002", "Pf.zpl", pf_ZimplConNameForm::Full);

    const pf_ZimplCompileResult memResult = compiler->compile(memoryOnly);

    check(memResult.ok, "a MemoryOnly compile succeeds");
    check(memResult.stagingPath.empty(), "a MemoryOnly compile reports no staging path");
    check(::access(("/dev/shm/pf_zimpl-" + std::to_string(static_cast<unsigned long>(::geteuid())) + "/"
                    + memResult.requestDigest).c_str(), F_OK) != 0,
        "a MemoryOnly compile removes its staging directory");
}

} // namespace

int main()
{
    testGoldenParityInProcess();
    testErrorRecovery();
    testConNameIsolation();
    testCwdRestoration();
    testStdoutSilence();
    testDigestStability();
    testNameAndDefineRules();
    testCliBackendParity();
    testHybridStorage();
    testRepeatCompiles();

    std::cout << "pf_ZimplCompiler tests passed (" << g_Checks << " checks)\n";
    return 0;
}
