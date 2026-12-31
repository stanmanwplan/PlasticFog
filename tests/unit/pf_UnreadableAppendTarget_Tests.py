#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_UnreadableAppendTarget_Tests.py -- a results document that cannot be read as one, and a second submission's results
# or snapshot that cannot be written, are outputs not written: exit 14 in place of 0, each file named; a valid document
# gains its row and keeps exit 0. appendNodeResults, the exit rule and the second submission's writes are compiled from
# the product's sources.
#   pf_UnreadableAppendTarget_Tests.py <source root> <compiler>
import pathlib
import subprocess
import sys
import tempfile


def pf_Function(pf_Text, pf_Name, pf_Indent=""):
    pf_Start = pf_Text.index(pf_Name)
    pf_End = pf_Text.index("\n" + pf_Indent + "}", pf_Start) + len(pf_Indent) + 2
    return pf_Text[pf_Start:pf_End]


pf_Root = pathlib.Path(sys.argv[1]).resolve()
pf_Compiler = sys.argv[2]
pf_Flow = (pf_Root / "pf_Submit_Flow.cpp").read_text()
pf_Header = (pf_Root / "pf_Submit_Flow.h").read_text()
pf_Gateway = (pf_Root / "pf_Results_Gateway.cpp").read_text()
pf_Code = r'''
#include "pf_ProblemInput.h"
#include "pf_Results_Gateway.h"
#include <filesystem>
#include <fstream>
#include <iostream>
'''
pf_Code += "namespace pf_Submit_Flow {\n"
pf_ExitHeader = (pf_Root / "pf_SubmissionExit.h").read_text()
pf_Start = pf_ExitHeader.index("    enum ExitCode")
pf_End = pf_ExitHeader.index("\n    };", pf_Start) + len("\n    };")
pf_Code += pf_ExitHeader[pf_Start:pf_End] + "\n"
pf_Code += pf_Function(pf_Header, "    inline int exitWithOutputs(", "    ") + "\n"
pf_Code += pf_Function(pf_Header, "    inline std::string outputsNotWrittenLine(", "    ") + "\n}\n"
pf_Code += pf_Function(pf_Gateway, "std::vector<pf_ResultsEnvelope> pf_Results_CommandEnvelopes(") + "\n"
for pf_Name in (
    "pf_JsonValue envelopeDocument(",
    "std::vector<pf_ResultsEnvelope> collectedEnvelopes(",
    "bool appendNodeResults(",
    "std::string topologyFileFor(",
):
    pf_Code += pf_Function(pf_Flow, pf_Name) + "\n"
pf_Start = pf_Flow.index("                            const pf_Status writtenB = pf_Json::writeFile(bOut, documentB);")
pf_End = pf_Flow.index("                            if (gotB)", pf_Start)
pf_SecondWrite = pf_Flow[pf_Start:pf_End]
pf_Code += r'''
int pf_SecondOutput(const std::string& bOut, std::size_t& pf_Missing)
{
    std::vector<std::string> notWritten;
    const pf_JsonValue documentB = pf_JsonValue::object();
    pf_ProblemDefinition problemB;
    const std::string correlationIdB = "b@r2.hash-1.token";
    const std::map<std::string, std::vector<std::uint64_t>> resolvedPlacements;
    const pf_CampaignResults resultsB;
    const bool gotB = true;
    const std::uint64_t overallProblemServiceId = 1U;
    const long waitSeconds = 1;
    enum class SnapshotPhase { Final };
    const auto writeTopologySnapshot = [](const std::string& pf_Base, auto&&...) -> bool
    {
        return static_cast<bool>(pf_Json::writeFile(topologyFileFor(pf_Base), pf_JsonValue::object()));
    };
'''
pf_Code += pf_SecondWrite
pf_Code += r'''
    pf_Missing = notWritten.size();
    return pf_Submit_Flow::exitWithOutputs(pf_Submit_Flow::exit_Ok, notWritten.empty());
}

int main(int pf_Argc, char** pf_Argv)
{
    if (pf_Argc != 2) return 2;
    const std::string pf_RootPath = pf_Argv[1];
    pf_ProblemCommand pf_Command;
    pf_Command.commandId = "request-one";
    pf_CampaignResults pf_Campaign;
    pf_Campaign.haveFinal = true;
    pf_Campaign.overall.status = pf_SolveStatus::Optimal;
    bool pf_Ok = true;
    for (const std::string& pf_Name : {"missing.json", "invalid.json", "array.json"})
    {
        const std::string pf_Path = pf_RootPath + "/" + pf_Name;
        if (pf_Name == "invalid.json") { std::ofstream pf_File(pf_Path); pf_File << "{"; }
        if (pf_Name == "array.json") { std::ofstream pf_File(pf_Path); pf_File << "[]"; }
        const bool pf_Appended = appendNodeResults(pf_Path, pf_Command, pf_Campaign);
        const int pf_Exit = pf_Submit_Flow::exitWithOutputs(pf_Submit_Flow::exit_Ok, pf_Appended);
        std::cout << pf_Name << " exit=" << pf_Exit << " expected=14\n";
        pf_Ok = pf_Exit == 14 && pf_Ok;
    }
    const std::string pf_ValidPath = pf_RootPath + "/valid.json";
    pf_JsonValue pf_Document = pf_JsonValue::object();
    pf_Document["schemaVersion"] = "pf.results_document.v1";
    if (!pf_Json::writeFile(pf_ValidPath, pf_Document)) return 2;
    const bool pf_Appended = appendNodeResults(pf_ValidPath, pf_Command, pf_Campaign);
    pf_Ok = pf_Appended && pf_Submit_Flow::exitWithOutputs(0, pf_Appended) == 0 && pf_Ok;
    pf_Ok = static_cast<bool>(pf_Json::readFile(pf_ValidPath, pf_Document)) && pf_Ok;
    const pf_JsonValue* pf_Rows = pf_Document.find("nodeResults");
    pf_Ok = pf_Rows != nullptr && pf_Rows->isArray() && pf_Rows->asArray().size() == 1U && pf_Ok;
    for (const int pf_Exit : {3, 7, 9, 10, 12})
        pf_Ok = pf_Submit_Flow::exitWithOutputs(pf_Exit, false) == pf_Exit && pf_Ok;
    const std::vector<std::string> pf_Unwritten = {"one.json", "two.json"};
    pf_Ok = pf_Submit_Flow::outputsNotWrittenLine(pf_Unwritten, 14)
        == "ERROR: not written: 'one.json', 'two.json'; exit 14\n" && pf_Ok;

    for (const std::string& pf_Name : {"b-clean.json", "absent/b.json", "b-snapshot.json"})
    {
        const std::string pf_Path = pf_RootPath + "/" + pf_Name;
        if (pf_Name == "b-snapshot.json") std::filesystem::create_directory(topologyFileFor(pf_Path));
        std::size_t pf_Missing = 0U;
        const int pf_Exit = pf_SecondOutput(pf_Path, pf_Missing);
        const int pf_Wanted = pf_Name == "b-clean.json" ? 0 : 14;
        const std::size_t pf_WantedMissing = pf_Name == "b-clean.json" ? 0U : pf_Name == "absent/b.json" ? 2U : 1U;
        std::cout << pf_Name << " exit=" << pf_Exit << " missing=" << pf_Missing
                  << " expected=" << pf_Wanted << "/" << pf_WantedMissing << "\n";
        pf_Ok = pf_Exit == pf_Wanted && pf_Missing == pf_WantedMissing && pf_Ok;
    }
    return pf_Ok ? 0 : 1;
}
'''
with tempfile.TemporaryDirectory(prefix="pf-output-") as pf_Directory:
    pf_Source = pathlib.Path(pf_Directory) / "pf_Output.cpp"
    pf_Binary = pathlib.Path(pf_Directory) / "pf_Output"
    pf_Source.write_text(pf_Code)
    subprocess.run([
        pf_Compiler, "-std=c++17", "-pthread", "-I", str(pf_Root), str(pf_Source),
        str(pf_Root / "pf_Results_Types.cpp"), str(pf_Root / "pf_Json.cpp"),
        str(pf_Root / "pf_Hash.cpp"), "-o", str(pf_Binary),
    ], check=True)
    sys.exit(subprocess.run([str(pf_Binary), pf_Directory], check=False).returncode)
