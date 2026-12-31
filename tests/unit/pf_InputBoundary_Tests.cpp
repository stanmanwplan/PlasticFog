//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// The product's file inputs refuse what is not a regular file within its limit before reading it: the JSON reader, the
// configuration file form and the pair pre-flight result file, one mode per process. A FIFO with no writer must be
// refused at once -- the registration's timeout fails a reader that waits on it -- and a name holding a NUL byte must
// not be read as the shorter name before the byte. The regular cases beside them read as before.
// The JSON oversize case compares only that the read fails, and its 65 spaces would fail as an empty document at
// any limit: it does not show the limit.
//   pf_InputBoundary_Tests <mode>

#include "pf_Config.h"
#include "pf_Json.h"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>

#include <sys/stat.h>
#include <unistd.h>

namespace
{
// the ceiling the transport page states for configuration and pre-flight files
const std::size_t configCeiling = 16U * 1024U * 1024U;

bool writeText(const std::string& path, const std::string& text)
{
    std::ofstream out(path, std::ios::binary);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();
    return static_cast<bool>(out);
}

// a configuration file of exactly `bytes` bytes: one key, then a comment filling the rest
bool writeConfigOfSize(const std::string& path, std::size_t bytes)
{
    const std::string key = "pf.hosting.model_wait_s=17\n#";
    if (bytes < key.size() + 1U) return false;
    return writeText(path, key + std::string(bytes - key.size() - 1U, 'x') + "\n");
}
}

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    const std::string mode = argv[1];
    char dirTemplate[] = "/tmp/pf_input_boundary_XXXXXX";
    if (::mkdtemp(dirTemplate) == nullptr) return 2;
    const std::string dir(dirTemplate);
    const std::string file = dir + "/input";
    int result = 2;

    if (mode.rfind("json_", 0) == 0)
    {
        pf_JsonParseOptions options;
        options.maxInputBytes = 64U;
        std::string path = file;
        bool made = true;
        if (mode == "json_fifo") made = ::mkfifo(file.c_str(), 0600) == 0;
        else made = writeText(file, mode == "json_oversize" ? std::string(65U, ' ') : std::string("{\"s\":1}"));
        if (mode == "json_nul") path += std::string(1U, '\0') + "suffix";
        if (mode == "json_directory") path = dir;
        if (made)
        {
            pf_JsonValue value(9);
            const bool read = static_cast<bool>(pf_Json::readFile(path, value, options));
            const bool wantRead = mode == "json_regular";
            const std::string want = wantRead ? "{\"s\":1}" : "9";
            std::cout << mode << ": read=" << read << " value=" << value.dump(-1) << "\n";
            result = (read == wantRead && value.dump(-1) == want) ? 0 : 1;
        }
    }
    else if (mode == "config_fifo" || mode == "config_oversize" || mode == "config_limit")
    {
        bool made = true;
        if (mode == "config_fifo") made = ::mkfifo(file.c_str(), 0600) == 0;
        else made = writeConfigOfSize(file, mode == "config_oversize" ? configCeiling + 1U : configCeiling);
        if (made)
        {
            pf_Config config;
            config.parse("@" + file);
            const bool unreadable = config.refusals().size() == 1U
                && config.refusals()[0] == "file=" + file + " why=unreadable";
            std::cout << mode << ": refusals=" << config.refusals().size() << " source=" << config.source()
                      << " model_wait_s=" << config.getLong("pf.hosting.model_wait_s") << "\n";
            if (mode == "config_limit")
                result = (config.refusals().empty() && config.getLong("pf.hosting.model_wait_s") == 17L) ? 0 : 1;
            else
                result = (unreadable && config.getLong("pf.hosting.model_wait_s") == 900L) ? 0 : 1;
        }
    }
    else if (mode == "preflight_fifo" || mode == "preflight_regular")
    {
        const bool made = mode == "preflight_fifo" ? ::mkfifo(file.c_str(), 0600) == 0
                                                   : writeText(file, "outcome complete\nchild 7 repaired\n");
        if (made)
        {
            const std::string named = pf_PairPreflightVerdictIn(file, 7ULL);
            const std::string other = pf_PairPreflightVerdictIn(file, 8ULL);
            std::cout << mode << ": child7=" << named << " child8=" << other << "\n";
            result = mode == "preflight_fifo" ? (named == "none" && other == "none" ? 0 : 1)
                                              : (named == "repaired" && other == "complete" ? 0 : 1);
        }
    }

    std::remove(file.c_str());
    ::rmdir(dir.c_str());
    return result;
}
