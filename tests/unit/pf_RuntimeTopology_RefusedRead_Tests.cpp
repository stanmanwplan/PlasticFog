//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_RuntimeTopology_RefusedRead_Tests.cpp -- a snapshot read that fails is not permission to overwrite the snapshot: it stays as it is.
#include "pf_RuntimeTopology.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <unistd.h>

namespace
{
void pf_require(bool pf_ok, const char* pf_name)
{
    if (!pf_ok)
    {
        std::cerr << pf_name << "=failed\n";
        std::exit(1);
    }
}

std::string pf_bytes(const std::string& pf_path)
{
    std::ifstream pf_input(pf_path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(pf_input), std::istreambuf_iterator<char>());
}
}

int main()
{
    char pf_directory[] = "/tmp/pf-topology-preserve-XXXXXX";
    pf_require(::mkdtemp(pf_directory) != nullptr, "temp_directory");
    const std::string pf_path = std::string(pf_directory) + "/snapshot.json";
    pf_RuntimeTopologySummary pf_summary;
    pf_summary.problemId = "p";
    pf_summary.revision = 1U;
    pf_summary.correlationId = "campaign";
    std::uint64_t pf_standing = 0U;
    bool pf_all = true;
    const std::string pf_inputs[] = {
        "{\"schemaVersion\":\"pf.runtime_topology.v2\",\"problemId\":\"p\",\"revision\":2,\"nodes\":{}}\n",
        "{\"schemaVersion\":\"pf.runtime_topology.v1\""
    };
    for (std::size_t pf_index = 0U; pf_index < 2U; ++pf_index)
    {
        {
            std::ofstream pf_output(pf_path, std::ios::binary | std::ios::trunc);
            pf_output << pf_inputs[pf_index];
        }
        const bool pf_written = static_cast<bool>(pf_RuntimeTopology::writeFileUnlessNewer(
            pf_path, pf_summary, pf_standing));
        const bool pf_unchanged = pf_bytes(pf_path) == pf_inputs[pf_index];
        std::cout << "case=" << pf_index << " success=" << pf_written << " unchanged=" << pf_unchanged << '\n';
        pf_all = pf_all && !pf_written && pf_unchanged;
    }
    ::unlink(pf_path.c_str());
    const bool pf_created = static_cast<bool>(pf_RuntimeTopology::writeFileUnlessNewer(
        pf_path, pf_summary, pf_standing));
    pf_RuntimeTopologySummary pf_read;
    pf_ProblemInput_Report pf_report;
    const bool pf_readable = static_cast<bool>(pf_RuntimeTopology::readFile(pf_path, pf_read, pf_report));
    std::cout << "absent_success=" << pf_created << " readable=" << pf_readable
              << " revision=" << pf_read.revision << '\n';
    ::unlink(pf_path.c_str());
    ::unlink((pf_path + ".lock").c_str());
    ::rmdir(pf_directory);
    return pf_all && pf_created && pf_readable && pf_read.revision == 1U ? 0 : 1;
}
