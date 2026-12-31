//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// pf_ReadBoundedInputFile, directly, on small local fixtures under a limit of 64 bytes: a regular file is read whole
// (an empty one and one of exactly the limit included); a directory, a dangling link, a FIFO with no writer and a name
// holding a NUL byte are refused as not regular; a file one byte over the limit is refused as too large; a refusal
// leaves the output empty.

#include "pf_BoundedInputFile.h"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>

#include <sys/stat.h>
#include <unistd.h>

namespace
{
bool writeText(const std::string& path, const std::string& text)
{
    std::ofstream out(path, std::ios::binary);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();
    return static_cast<bool>(out);
}

bool check(const std::string& name, const std::string& path, pf_InputFileOutcome want, const std::string& wantText)
{
    std::string text = "sentinel";
    const pf_InputFileOutcome got = pf_ReadBoundedInputFile(path, 64U, text);
    const bool ok = got == want && text == wantText;
    std::cout << name << ": outcome=" << static_cast<int>(got) << " bytes=" << text.size() << " match=" << ok << "\n";
    return ok;
}
}

int main()
{
    char dirTemplate[] = "/tmp/pf_bounded_input_XXXXXX";
    if (::mkdtemp(dirTemplate) == nullptr) return 2;
    const std::string dir(dirTemplate);
    const std::string small = dir + "/small", empty = dir + "/empty", limit = dir + "/limit", over = dir + "/over";
    const std::string dangling = dir + "/dangling", fifo = dir + "/fifo";
    if (!writeText(small, "alpha\n") || !writeText(empty, "") || !writeText(limit, std::string(64U, 'x'))
        || !writeText(over, std::string(65U, 'x')) || ::symlink((dir + "/missing").c_str(), dangling.c_str()) != 0
        || ::mkfifo(fifo.c_str(), 0600) != 0)
        return 2;
    bool ok = check("small", small, pf_InputFileOutcome::Read, "alpha\n");
    ok = check("empty", empty, pf_InputFileOutcome::Read, "") && ok;
    ok = check("limit", limit, pf_InputFileOutcome::Read, std::string(64U, 'x')) && ok;
    ok = check("over", over, pf_InputFileOutcome::TooLarge, "") && ok;
    ok = check("directory", dir, pf_InputFileOutcome::NotRegular, "") && ok;
    ok = check("dangling", dangling, pf_InputFileOutcome::OpenFailed, "") && ok;
    ok = check("fifo", fifo, pf_InputFileOutcome::NotRegular, "") && ok;
    ok = check("nul", small + std::string(1U, '\0') + "suffix", pf_InputFileOutcome::NotRegular, "") && ok;
    for (const std::string& path : {small, empty, limit, over, dangling, fifo}) std::remove(path.c_str());
    ::rmdir(dir.c_str());
    return ok ? 0 : 1;
}
