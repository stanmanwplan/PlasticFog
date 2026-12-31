#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_RequiredSetupStopsAtTheFirstFailure_Tests.py -- a required transport setup step that fails stops its service at that step in every main: no later step uses a nil
# handle, and the teardown runs; each main's setup sites compiled with a failing stand-in at each site in turn.
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

pf_Sites = [['App.cpp', 'pfTopic_Commands_ptr', 'setTopic'],
 ['App.cpp', 'pfTopic_AppService_ReadCommands_ptr', 'setContentFilteredTopic'],
 ['App.cpp', 'pfPublisher_ptr', 'setPublisher'],
 ['App.cpp', 'pfCommands_Writer_ptr', 'setWriter'],
 ['App.cpp', 'pfSubscriber_ptr', 'setSubscriber'],
 ['App.cpp', 'pfTopic_Ovr_ptr', 'setTopic'],
 ['App.cpp', 'pfOverallProblem_Writer_ptr', 'setWriter'],
 ['App_OverallProblem_Service.cpp', 'pfTopic_Commands_ptr', 'setTopic'],
 ['App_OverallProblem_Service.cpp', 'topic_OverallProblem_ptr', 'setTopic'],
 ['App_OverallProblem_Service.cpp', 'topic_OverallProblem_Filtered_ptr', 'setContentFilteredTopic'],
 ['App_OverallProblem_Service.cpp', 'pfTopic_Rmp_ptr', 'setTopic'],
 ['App_OverallProblem_Service.cpp', 'pfTopic_Subprob_ptr', 'setTopic'],
 ['App_OverallProblem_Service.cpp', 'pfPublisher_ptr', 'setPublisher'],
 ['App_OverallProblem_Service.cpp', 'pfCommands_WriterRegister_ptr', 'setWriter'],
 ['App_OverallProblem_Service.cpp', 'rmpWriter_ptr', 'setWriter'],
 ['App_OverallProblem_Service.cpp', 'subprobWriter_ptr', 'setWriter'],
 ['App_OverallProblem_Service.cpp', 'subscriber_ptr', 'setSubscriber'],
 ['App_Register_Service.cpp', 'pfTopic_Commands_ptr', 'setTopic'],
 ['App_Register_Service.cpp', 'pfTopic_Commands_Filtered_ptr', 'setContentFilteredTopic'],
 ['App_Register_Service.cpp', 'pfPublisher_ptr', 'setPublisher'],
 ['App_Register_Service.cpp', 'pfCommands_Writer_ptr', 'setWriter'],
 ['App_Register_Service.cpp', 'pfSubscriber_ptr', 'setSubscriber'],
 ['App_Rmp_Service.cpp', 'topic_Commands_ptr', 'setTopic'],
 ['App_Rmp_Service.cpp', 'topic_CommandsFiltered_ptr', 'setContentFilteredTopic'],
 ['App_Rmp_Service.cpp', 'topic_Rmp_ptr', 'setTopic'],
 ['App_Rmp_Service.cpp', 'topic_RmpFiltered_ptr', 'setContentFilteredTopic'],
 ['App_Rmp_Service.cpp', 'topic_ReducedCosts_ptr', 'setTopic'],
 ['App_Rmp_Service.cpp', 'topic_SubprobSolution_ptr', 'setTopic'],
 ['App_Rmp_Service.cpp', 'topic_SubprobSolutionFiltered_ptr', 'setContentFilteredTopic'],
 ['App_Rmp_Service.cpp', 'publisher_ptr', 'setPublisher'],
 ['App_Rmp_Service.cpp', 'commandsWriter_ptr', 'setWriter'],
 ['App_Rmp_Service.cpp', 'reducedCostsWriter_ptr', 'setWriter'],
 ['App_Rmp_Service.cpp', 'topic_Results_ptr', 'setTopic'],
 ['App_Rmp_Service.cpp', 'resultsWriter_ptr', 'setWriter'],
 ['App_Rmp_Service.cpp', 'subscriber_ptr', 'setSubscriber'],
 ['App_Rmp_Service.cpp', 'subscriberSubprobSolution_ptr', 'setSubscriber'],
 ['App_Rmp_Service.cpp', 'topic_ResourceAllocation_ptr', 'setTopic'],
 ['App_Rmp_Service.cpp', 'resourceAllocationWriter_ptr', 'setWriter'],
 ['App_Rmp_Service.cpp', 'topic_ResourceResponse_ptr', 'setTopic'],
 ['App_Rmp_Service.cpp', 'topic_ResourceResponseFiltered_ptr', 'setContentFilteredTopic'],
 ['App_Subprob_Service.cpp', 'topic_Commands_ptr', 'setTopic'],
 ['App_Subprob_Service.cpp', 'topic_CommandsFiltered_ptr', 'setContentFilteredTopic'],
 ['App_Subprob_Service.cpp', 'topic_Subprob_ptr', 'setTopic'],
 ['App_Subprob_Service.cpp', 'topic_SubprobFiltered_ptr', 'setContentFilteredTopic'],
 ['App_Subprob_Service.cpp', 'topic_SubprobSolution_ptr', 'setTopic'],
 ['App_Subprob_Service.cpp', 'topic_ReducedCosts_ptr', 'setTopic'],
 ['App_Subprob_Service.cpp', 'topic_ReducedCostsFiltered_ptr', 'setContentFilteredTopic'],
 ['App_Subprob_Service.cpp', 'publisher_ptr', 'setPublisher'],
 ['App_Subprob_Service.cpp', 'commandsWriter_ptr', 'setWriter'],
 ['App_Subprob_Service.cpp', 'subprobSolutionWriter_ptr', 'setWriter'],
 ['App_Subprob_Service.cpp', 'subscriber_ptr', 'setSubscriber'],
 ['App_Subprob_Service.cpp', 'subscriberReducedCosts_ptr', 'setSubscriber'],
 ['App_Subprob_Service.cpp', 'topic_ResourceResponse_ptr', 'setTopic'],
 ['App_Subprob_Service.cpp', 'resourceResponseWriter_ptr', 'setWriter'],
 ['App_Subprob_Service.cpp', 'topic_ResourceAllocation_ptr', 'setTopic'],
 ['App_Subprob_Service.cpp', 'topic_ResourceAllocationFiltered_ptr', 'setContentFilteredTopic']]


def pf_Extract(pf_Text, pf_Variable, pf_Method):
    pf_Pattern = (r"(?m)^([ \t]*)(?:if \()?" + re.escape(pf_Variable)
                  + r"->" + re.escape(pf_Method) + r"\s*\(")
    pf_Matches = list(re.finditer(pf_Pattern, pf_Text))
    if len(pf_Matches) != 1:
        raise AssertionError(pf_Variable + " setup_matches=" + str(len(pf_Matches)))
    pf_Match = pf_Matches[0]
    pf_Open = pf_Text.index("(", pf_Text.index("->", pf_Match.start()))
    pf_Depth = 1
    pf_End = pf_Open + 1
    while pf_Depth:
        if pf_Text[pf_End] == "(":
            pf_Depth += 1
        elif pf_Text[pf_End] == ")":
            pf_Depth -= 1
        pf_End += 1
    pf_Arguments = pf_Text[pf_Open + 1:pf_End - 1]
    if pf_Text[pf_End:].lstrip().startswith(";"):
        pf_End = pf_Text.index(";", pf_End) + 1
    else:
        pf_Brace = pf_Text.index("{", pf_End)
        if pf_Text[pf_End:pf_Brace].strip() != "!= 0)":
            raise AssertionError(pf_Variable + " unexpected condition")
        pf_End = pf_Brace + 1
        pf_Depth = 1
        while pf_Depth:
            if pf_Text[pf_End] == "{":
                pf_Depth += 1
            elif pf_Text[pf_End] == "}":
                pf_Depth -= 1
            pf_End += 1
    return pf_Text[pf_Match.start():pf_End], pf_Arguments


def pf_Main():
    pf_Root = Path(sys.argv[1])
    pf_Cxx = sys.argv[2]
    pf_Functions = []
    pf_Enums = set()
    for pf_Number, (pf_File, pf_Variable, pf_Method) in enumerate(pf_Sites):
        pf_Block, pf_Arguments = pf_Extract((pf_Root / pf_File).read_text(), pf_Variable, pf_Method)
        pf_Pointers = set(re.findall(r"\b\w+_ptr\b", pf_Block))
        pf_Strings = set(re.findall(r"\b(?:contentFilteredExpression|cftName)\w*\b", pf_Arguments))
        pf_Enums.update(re.findall(r"pf_Topic::pfTopicType::(\w+)", pf_Arguments))
        pf_Scalars = set()
        for pf_Argument in pf_Arguments.split(","):
            pf_Argument = pf_Argument.strip()
            if re.fullmatch(r"[A-Za-z_]\w*", pf_Argument):
                if pf_Argument not in pf_Pointers and pf_Argument not in pf_Strings:
                    pf_Scalars.add(pf_Argument)
        pf_Declaration = "int pf_Case" + str(pf_Number) + "() {\n"
        for pf_Pointer in sorted(pf_Pointers):
            pf_Declaration += ("pf_Entity pf_Instance_" + pf_Pointer + ";\n"
                               + "pf_Entity* " + pf_Pointer + " = &pf_Instance_" + pf_Pointer + ";\n")
        for pf_String in sorted(pf_Strings):
            pf_Declaration += "std::string " + pf_String + ";\n"
        for pf_Scalar in sorted(pf_Scalars):
            pf_Declaration += "int " + pf_Scalar + " = 0;\n"
        # the teardowns take the code their main ends with; the stand-ins count the call whatever its code
        pf_Declaration += ("const auto teardownAndRelease = [](auto...) { ++pf_Teardowns; };\n"
                           "const auto teardownSetup = [](auto...) { ++pf_Teardowns; };\n")
        pf_Declaration += pf_Block + "\n" + pf_Variable + "->pf_Use();\nreturn 0;\n}\n"
        pf_Functions.append(pf_Declaration)
    pf_Source = '''#include <iostream>
#include <string>
bool pf_Fail = false;
unsigned pf_Setups = 0, pf_Teardowns = 0, pf_InvalidUses = 0;
struct pf_Entity {
    bool pf_Ready = true;
    enum class pfTopicType { ENUMS };
    int pf_Create() { ++pf_Setups; pf_Ready = !pf_Fail; return pf_Fail ? 1 : 0; }
    void pf_Use() { if (!pf_Ready) ++pf_InvalidUses; }
    template<class... pf_Args> int setTopic(pf_Args&&...) { return pf_Create(); }
    template<class... pf_Args> int setContentFilteredTopic(pf_Args&&...) { return pf_Create(); }
    template<class... pf_Args> int setPublisher(pf_Args&&...) { return pf_Create(); }
    template<class... pf_Args> int setSubscriber(pf_Args&&...) { return pf_Create(); }
    template<class... pf_Args> int setWriter(pf_Args&&...) { return pf_Create(); }
};
using pf_Topic = pf_Entity;
'''.replace("ENUMS", ",".join(sorted(pf_Enums)))
    pf_Source += "\n".join(pf_Functions)
    pf_Source += "int main() {\nunsigned pf_Unexpected = 0;\n"
    for pf_Number, (pf_File, pf_Variable, pf_Method) in enumerate(pf_Sites):
        pf_Label = pf_File + ":" + pf_Variable + "->" + pf_Method
        pf_Source += '''
for (int pf_Failure = 0; pf_Failure <= 1; ++pf_Failure) {
    pf_Fail = pf_Failure != 0;
    pf_Setups = pf_Teardowns = pf_InvalidUses = 0;
    const int pf_Exit = FUNCTION();
    if (pf_Exit != pf_Failure || pf_Setups != 1U
        || pf_Teardowns != static_cast<unsigned>(pf_Failure) || pf_InvalidUses != 0U) {
        ++pf_Unexpected;
        std::cout << LABEL << " failure=" << pf_Failure
                  << " exit=" << pf_Exit << " teardown=" << pf_Teardowns
                  << " invalid_use=" << pf_InvalidUses << "\\n";
    }
}
'''.replace("FUNCTION", "pf_Case" + str(pf_Number)).replace("LABEL", json.dumps(pf_Label))
    pf_Source += ('std::cout << "setup_sites=' + str(len(pf_Sites))
                  + ' unexpected=" << pf_Unexpected << " expected=0\\n";\n'
                  'return pf_Unexpected == 0U ? 0 : 1;\n}\n')
    with tempfile.TemporaryDirectory(prefix="pf_setup_callers_") as pf_Tmp:
        pf_Dir = Path(pf_Tmp)
        pf_Input = pf_Dir / "pf_SetupCallers.cpp"
        pf_Binary = pf_Dir / "pf_SetupCallers"
        pf_Input.write_text(pf_Source)
        subprocess.run([pf_Cxx, "-std=c++17", str(pf_Input), "-o", str(pf_Binary)], check=True)
        return subprocess.run([str(pf_Binary)], check=False).returncode


if __name__ == "__main__":
    sys.exit(pf_Main())
