//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_ZimplParityTool -- run one pf_ZimplCompiler backend the way zimpl(1)
//  would have been run, so that tests/tools/zimpl_parity.sh can compare the
//  result against the committed CLI goldens.
//
//  Usage, from inside a staged case directory:
//
//     pf_ZimplParityTool [--backend cli|inprocess] <entry> -t mps [-n cf]
//                        [-D name=value]...
//
//  The command line is deliberately zimpl(1)'s, because the harness builds it
//  from the same case.env that drives the CLI.  Everything in the working
//  directory except the harness's own bookkeeping becomes a virtual file of
//  the request; the compiler stages that set into its private directory, so
//  the tool never compiles in place.
//
//  Stream discipline, which is itself under test:
//
//    inprocess  writes NOTHING to stdout, ever.  Diagnostics go to stderr and
//               the products are written into the working directory.
//    cli        replays the child's captured stdout and stderr onto its own,
//               byte for byte, and exits with the child's status, so that the
//               golden stdout/stderr/exit_status still describe the run.
//

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include "pf_ZimplCompiler.h"

namespace
{

const char* const PF_TOOL_SKIP[] =
{
    "stdout.txt", "stderr.txt", "exit_status.txt", NULL
};

bool endsWith(const std::string& s, const char* suffix)
{
    const size_t n = std::strlen(suffix);

    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

bool skipInput(const std::string& name)
{
    for (int i = 0; PF_TOOL_SKIP[i] != NULL; ++i)
    {
        if (name == PF_TOOL_SKIP[i])
            return true;
    }
    // Products, not inputs: a re-run in the same directory must not feed the
    // previous run's output back in.
    return endsWith(name, ".mps") || endsWith(name, ".tbl");
}

bool readWholeFile(const std::string& path, std::string& bytes)
{
    FILE* const fp = std::fopen(path.c_str(), "rb");

    if (fp == NULL)
        return false;

    char   buf[8192];
    size_t n;

    bytes.clear();

    while ((n = std::fread(buf, 1, sizeof(buf), fp)) > 0)
        bytes.append(buf, n);

    const bool ok = (std::ferror(fp) == 0);

    (void)std::fclose(fp);

    return ok;
}

bool writeWholeFile(const std::string& path, const std::string& bytes)
{
    FILE* const fp = std::fopen(path.c_str(), "wb");

    if (fp == NULL)
        return false;

    bool ok = true;

    if (!bytes.empty())
        ok = (std::fwrite(bytes.data(), 1, bytes.size(), fp) == bytes.size());

    if (std::fclose(fp) != 0)
        ok = false;

    return ok;
}

void writeStream(FILE* fp, const std::string& bytes)
{
    if (!bytes.empty())
        (void)std::fwrite(bytes.data(), 1, bytes.size(), fp);

    (void)std::fflush(fp);
}

int usage()
{
    std::fprintf(stderr,
        "usage: pf_ZimplParityTool [--backend cli|inprocess] <entry> "
        "[-t mps] [-n cm|cn|cf] [-D name=value]...\n");
    return 2;
}

} // namespace

int main(int argc, char* argv[])
{
    pf_ZimplBackendKind backend = pf_ZimplBackendKind::InProcess;

    pf_ZimplCompileRequest request;

    request.context.serviceId = "pf_ZimplParityTool";
    request.context.revision  = pf_ZimplBridge_revision;

    std::string entry;

    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];

        if (arg == "--backend")
        {
            if (++i >= argc)
                return usage();

            const std::string value = argv[i];

            if (value == "cli")
                backend = pf_ZimplBackendKind::CliProcess;
            else if (value == "inprocess")
                backend = pf_ZimplBackendKind::InProcess;
            else
                return usage();
        }
        else if (arg == "-t")
        {
            if (++i >= argc)
                return usage();

            if (std::string(argv[i]) != "mps")
            {
                std::fprintf(stderr,
                    "pf_ZimplParityTool: only -t mps is representable in v1\n");
                return 2;
            }
        }
        else if (arg == "-n")
        {
            if (++i >= argc)
                return usage();

            const std::string form = argv[i];

            if (form == "cf")
                request.conNameFormat = pf_ZimplConNameForm::Full;
            else if (form == "cn")
                request.conNameFormat = pf_ZimplConNameForm::Default;
            else
            {
                std::fprintf(stderr,
                    "pf_ZimplParityTool: only -n cf and -n cn are representable in v1\n");
                return 2;
            }
        }
        else if (arg == "-D")
        {
            if (++i >= argc)
                return usage();

            request.defines.push_back(argv[i]);
        }
        else if (!arg.empty() && arg[0] == '-')
        {
            std::fprintf(stderr, "pf_ZimplParityTool: unsupported option %s\n", arg.c_str());
            return 2;
        }
        else if (entry.empty())
        {
            entry = arg;
        }
        else
        {
            std::fprintf(stderr,
                "pf_ZimplParityTool: only one entry file is representable in v1\n");
            return 2;
        }
    }

    if (entry.empty())
        return usage();

    request.entryFileName = entry;

    // Everything in the working directory is an input.
    DIR* const dir = ::opendir(".");

    if (dir == NULL)
    {
        std::fprintf(stderr, "pf_ZimplParityTool: cannot read the working directory\n");
        return 2;
    }

    struct dirent* dirEntry;

    while ((dirEntry = ::readdir(dir)) != NULL)
    {
        const std::string name = dirEntry->d_name;

        if (name == "." || name == ".." || skipInput(name))
            continue;

        struct stat st;

        if (::stat(name.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
            continue;

        pf_ZimplVirtualFile file;

        file.logicalName = name;

        if (!readWholeFile(name, file.bytes))
        {
            std::fprintf(stderr, "pf_ZimplParityTool: cannot read %s\n", name.c_str());
            (void)::closedir(dir);
            return 2;
        }

        if (endsWith(name, ".zpl"))
            request.sourceFiles.push_back(file);
        else
            request.dataFiles.push_back(file);
    }
    (void)::closedir(dir);

    const std::unique_ptr<pf_ZimplCompiler> compiler = pf_ZimplCompiler::create(backend);

    const pf_ZimplCompileResult result = compiler->compile(request);

    // Products first: the harness compares files, and it compares them whether
    // or not the compile is reported as successful.
    for (size_t i = 0; i < result.artifacts.size(); ++i)
    {
        const pf_ZimplArtifact& artifact = result.artifacts[i];

        if (artifact.kind != pf_ZimplArtifact::Kind::Mps &&
            artifact.kind != pf_ZimplArtifact::Kind::Tbl)
        {
            continue;
        }
        if (!writeWholeFile(artifact.logicalName, artifact.bytes))
        {
            std::fprintf(stderr, "pf_ZimplParityTool: cannot write %s\n",
                artifact.logicalName.c_str());
            return 2;
        }
    }

    if (backend == pf_ZimplBackendKind::CliProcess)
    {
        const std::string* childOut = result.artifact(pf_ZimplArtifact::Kind::StdoutText);
        const std::string* childErr = result.artifact(pf_ZimplArtifact::Kind::StderrText);

        if (childOut != NULL)
            writeStream(stdout, *childOut);

        if (childErr != NULL)
            writeStream(stderr, *childErr);

        return result.exitStatus < 0 ? 2 : result.exitStatus;
    }

    // In-process: stdout stays untouched.
    for (size_t i = 0; i < result.diagnostics.size(); ++i)
        writeStream(stderr, result.diagnostics[i]);

    return result.ok ? 0 : 1;
}
