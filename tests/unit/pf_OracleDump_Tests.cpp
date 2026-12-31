//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_OracleDump_Tests.cpp -- the oracle dump's sidecar (pf_OracleDump.h).
//   pf_OracleDump_Tests json_string    a path and column names holding a quote, a backslash, a newline and a tab come
//                                      back from the JSON parser as they went in
//   pf_OracleDump_Tests sidecar_write  a sidecar that cannot be opened or written is named so (not_opened, not_written)
//                                      and reported false; a written one is true, its bytes the text given
// Exit 0 when the mode's checks hold, 1 when one fails, 2 on a usage error.

#include "pf_OracleDump.h"
#include "pf_Json.h"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

namespace
{
int g_Failures = 0;

void check(bool ok, const std::string& what)
{
    std::cout << (ok ? "PASS  " : "FAIL  ") << what << "\n";
    if (!ok) g_Failures++;
}

int jsonString()
{
    const std::string path = "/tmp/dump \"one\"\\two/root_1038_fused.mps";
    const std::vector<std::string> names = {"x(\"a\",1)", "y\\b", "z\nline", "w\tcol", "plain"};
    std::string text = "{\"mps\": " + pf_OracleDumpJsonString(path) + ", \"col_names\": [";
    for (std::size_t j = 0U; j < names.size(); j++) text += (j == 0U ? "" : ",") + pf_OracleDumpJsonString(names[j]);
    text += "]}";
    pf_JsonValue parsed;
    const pf_Status status = pf_Json::parse(text, parsed);
    check(status.ok(), "the sidecar's text parses as JSON");
    if (!status.ok()) return 1;
    check(parsed.asObject().at("mps").asString() == path, "the MPS path reads back as written");
    const pf_JsonValue::Array& got = parsed.asObject().at("col_names").asArray();
    bool same = got.size() == names.size();
    for (std::size_t j = 0U; same && j < names.size(); j++) same = got[j].asString() == names[j];
    check(same, "every column name reads back as written");
    return g_Failures == 0 ? 0 : 1;
}

int sidecarWrite()
{
    std::string why;
    check(!pf_OracleDumpWriteSidecar("/nonexistent_dir_of_the_test/x.json", "{}", why) && why == "not_opened",
          "a sidecar whose directory does not exist is not_opened and false");
    if (::access("/dev/full", W_OK) == 0)
    {
        const std::string big(1 << 16, 'x');
        check(!pf_OracleDumpWriteSidecar("/dev/full", "{\"text\": \"" + big + "\"}", why) && why == "not_written",
              "a sidecar on a full device is not_written and false");
    }
    char name[] = "/tmp/pf_OracleDump_XXXXXX";
    const int fd = ::mkstemp(name);
    check(fd >= 0, "a temporary file for the written case");
    if (fd >= 0)
    {
        ::close(fd);
        const std::string text = "{\"service\": 1038}\n";
        const bool ok = pf_OracleDumpWriteSidecar(name, text, why);
        std::ifstream in(name, std::ios::binary);
        std::stringstream back;
        back << in.rdbuf();
        check(ok && why.empty() && back.str() == text, "a written sidecar is true and holds exactly the text given");
        std::remove(name);
    }
    return g_Failures == 0 ? 0 : 1;
}
} // namespace

int main(int argc, char** argv)
{
    const std::string mode = argc > 1 ? argv[1] : "";
    if (mode == "json_string") return jsonString();
    if (mode == "sidecar_write") return sidecarWrite();
    std::cerr << "usage: pf_OracleDump_Tests json_string|sidecar_write\n";
    return 2;
}
