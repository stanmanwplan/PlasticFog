//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// Rules of the deep review, each a named test:
//
//   master_rows   the coupling manifest gives a row whose name begins with rmp
//                 to the master, as the runtime files it, whatever child id the
//                 name carries
//   every_key     a manifest symbol keeps every coupling key the node's
//                 boundaries give it, not the last boundary's
//   ranged_floor  the theta floor a model puts on a column counts a ranged
//                 one-term row's lower end, as the runtime master reads it

#include "pf_DeepCheck.h"
#include "pf_ProblemInput.h"

#include <iostream>
#include <string>
#include <vector>

namespace pf_DeepCheck
{
    double columnFloor(const std::string& mps, const std::string& column);
}

namespace
{

int g_checks = 0;
int g_failures = 0;

void check(bool condition, const std::string& name)
{
    ++g_checks;
    if (condition)
    {
        std::cout << "ok    " << name << "\n";
    }
    else
    {
        ++g_failures;
        std::cout << "FAIL  " << name << "\n";
    }
}

void caseMasterRows()
{
    const std::vector<std::string> ids = {"10038", "10048"};
    check(pf_DeepCheck::manifestOwnerOf("c", "rmp_link$10038", ids) == 0ULL,
          "a master linking row that carries a child's id is the master's");
    check(pf_DeepCheck::manifestOwnerOf("c", "sub_cap$10048", ids) == 10048ULL,
          "control: a child's row is that child's");
    check(pf_DeepCheck::manifestOwnerOf("v", "x$10038", ids) == 10038ULL,
          "control: a column is owned by the child id it carries");
}

pf_CouplingDeclaration declaration(const std::string& key, const std::string& parent, const std::string& child)
{
    pf_CouplingDeclaration d;
    d.kind = pf_CouplingKind::Variable;
    d.couplingKey = key;
    d.parentSymbol = parent;
    d.childSymbol = child;
    return d;
}

void caseEveryKey()
{
    pf_ProblemDefinition problem;
    pf_ProblemBoundarySpec a;
    a.id = "plant_to_a";
    a.parentNodeId = "plant";
    a.childNodeId = "line_a";
    a.couplingDeclarations.push_back(declaration("cap_a", "y", "ya"));
    pf_ProblemBoundarySpec b;
    b.id = "plant_to_b";
    b.parentNodeId = "plant";
    b.childNodeId = "line_b";
    b.couplingDeclarations.push_back(declaration("cap_b", "y", "yb"));
    b.couplingDeclarations.push_back(declaration("flow_b", "z", "zb"));
    problem.boundaries.emplace(a.id, a);
    problem.boundaries.emplace(b.id, b);

    const std::map<std::string, std::vector<std::string> > keys = pf_DeepCheck::couplingKeysOfNode(problem, "plant");
    const std::map<std::string, std::vector<std::string> >::const_iterator y = keys.find("y");
    check(y != keys.end() && y->second == std::vector<std::string>({"cap_a", "cap_b"}),
          "the parent's y keeps the key of each boundary that declares it");
    check(keys.count("z") == 1U && keys.at("z") == std::vector<std::string>({"flow_b"}),
          "control: a symbol one boundary declares keeps its one key");
    const std::map<std::string, std::vector<std::string> > child = pf_DeepCheck::couplingKeysOfNode(problem, "line_b");
    check(child.count("yb") == 1U && child.count("y") == 0U, "control: a child reads its own side's symbols");
}

// one objective column theta, one one-term row on it with a range of 2
std::string rangedModel(const std::string& rowSense, const std::string& coefficient, const std::string& rhs,
                        const std::string& range)
{
    return std::string("NAME          ranged\n")
        + "ROWS\n"
        + " N  obj\n"
        + " " + rowSense + "  floor\n"
        + "COLUMNS\n"
        + "    theta     obj       1   floor     " + coefficient + "\n"
        + "RHS\n"
        + "    RHS       floor     " + rhs + "\n"
        + "RANGES\n"
        + "    RNG       floor     " + range + "\n"
        + "ENDATA\n";
}

void caseRangedFloor()
{
    check(pf_DeepCheck::columnFloor(rangedModel("L", "1", "12", "2"), "theta") == 10.0,
          "theta <= 12 with a range of 2 puts theta at or above 10");
    check(pf_DeepCheck::columnFloor(rangedModel("G", "-1", "-12", "2"), "theta") == 10.0,
          "-theta >= -12 with a range of 2 puts theta at or above 10");
    check(pf_DeepCheck::columnFloor(rangedModel("E", "1", "12", "-2"), "theta") == 10.0,
          "theta = 12 with a range of -2 puts theta at or above 10");
    check(pf_DeepCheck::columnFloor(rangedModel("G", "1", "3", "4"), "theta") == 3.0,
          "control: theta >= 3 with a range of 4 puts theta at or above 3");
}

} // namespace

int main(int argc, char* argv[])
{
    const std::string which = (argc > 1) ? argv[1] : "all";
    bool known = false;
    if (which == "all" || which == "master_rows") { caseMasterRows(); known = true; }
    if (which == "all" || which == "every_key") { caseEveryKey(); known = true; }
    if (which == "all" || which == "ranged_floor") { caseRangedFloor(); known = true; }
    if (!known)
    {
        std::cout << "unknown case '" << which << "'\n";
        return 2;
    }
    std::cout << g_checks << " checks, " << g_failures << " failed\n";
    return g_failures == 0 ? 0 : 1;
}
