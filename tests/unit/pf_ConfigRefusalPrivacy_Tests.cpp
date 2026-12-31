//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// A configuration refusal names a known key and its reason, never the refused text: a malformed item by its size
// (item_bytes=), a refused value by its size (value_bytes=), an unknown key by name only where it reads as a key (pf.,
// at most 128 bytes, letters, digits, _ and .) and as <invalid> otherwise, with its size (key_bytes=); an item read
// from a file also by its line (line=). One mode per process.
//   private    three items carrying a marker: three refusals, none holding it; the refused value leaves the default 900
//   long       131072 bytes with no '=': one refusal of 36 bytes ("item_bytes=131072 why=no_equals_sign")
//   neighbor   a known key set to 17 beside an unknown pf. key: one refusal naming that key; the value is 17
//   file_line  a file whose second line carries a marker with no '=': "item_bytes=23 line=2 why=no_equals_sign"
//   pf_ConfigRefusalPrivacy_Tests <mode>

#include "pf_Config.h"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>

#include <unistd.h>

namespace
{
bool holdsMarker(const pf_Config& config)
{
    for (const std::string& refusal : config.refusals())
        if (refusal.find("PRIVATE_") != std::string::npos) return true;
    return false;
}
}

int main(int argc, char** argv)
{
    const std::string mode = argc == 2 ? argv[1] : "";
    pf_Config config;
    if (mode == "private")
    {
        config.parse("PRIVATE_MODEL_CONTENT_DO_NOT_LOG");
        config.parse("pf.hosting.model_wait_s=PRIVATE_OPERATOR_DATA_DO_NOT_LOG");
        config.parse("{\"model\":\"PRIVATE_MODEL_KEY_DO_NOT_LOG\"}=unrelated");
        std::cout << "refusals=" << config.refusals().size() << " value=" << config.getLong("pf.hosting.model_wait_s")
                  << " leaked=" << holdsMarker(config) << "\n";
        return config.refusals().size() == 3U && config.getLong("pf.hosting.model_wait_s") == 900L
            && !holdsMarker(config) ? 0 : 1;
    }
    if (mode == "long")
    {
        config.parse(std::string(131072U, 'P'));
        const std::size_t bytes = config.refusals().empty() ? 0U : config.refusals()[0].size();
        std::cout << "refusals=" << config.refusals().size() << " record_bytes=" << bytes << "\n";
        return config.refusals().size() == 1U && bytes == 36U ? 0 : 1;
    }
    if (mode == "neighbor")
    {
        config.parse("pf.hosting.model_wait_s=17;pf.hosting.unsupported=1");
        const bool named = config.refusals().size() == 1U
            && config.refusals()[0].find("key=pf.hosting.unsupported ") == 0U;
        std::cout << "refusals=" << config.refusals().size() << " value=" << config.getLong("pf.hosting.model_wait_s")
                  << " named=" << named << "\n";
        return named && config.getLong("pf.hosting.model_wait_s") == 17L ? 0 : 1;
    }
    if (mode == "file_line")
    {
        const std::string path = "/tmp/pf_ConfigRefusalPrivacy." + std::to_string(::getpid()) + ".cfg";
        {
            std::ofstream file(path);
            file << "# keys\nPRIVATE_LINE_DO_NOT_LOG\npf.hosting.model_wait_s=17\n";
        }
        config.parse("@" + path);
        std::remove(path.c_str());
        const bool exact = config.refusals().size() == 1U
            && config.refusals()[0] == "item_bytes=23 line=2 why=no_equals_sign";
        std::cout << "refusals=" << config.refusals().size() << " value=" << config.getLong("pf.hosting.model_wait_s")
                  << " record=" << (config.refusals().empty() ? std::string("-") : config.refusals()[0]) << "\n";
        return exact && config.getLong("pf.hosting.model_wait_s") == 17L ? 0 : 1;
    }
    return 2;
}
