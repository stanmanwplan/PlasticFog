//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// An objective keyword inside a longer identifier.
//
// pf_ModelObjectiveMentionsEpigraph() finds the objective statements by
// searching for the keywords `minimize` and `maximize` and tests BOTH
// boundaries of each occurrence, as containsWholeToken() beside it does.
// Zimpl's own lexer tokenises `maximized_load` as a NAME: the identifier rule
// [A-Za-z_][A-Za-z0-9_]* is a longer match than the keyword rule "maximize",
// and flex takes the longest match. A left boundary alone would let an
// ordinary variable whose name merely BEGINS with a keyword open a false
// objective statement running to the next ';', and an epigraph token inside it
// would read as the objective mentioning the epigraph -- a wrong refusal of an
// executable resource boundary (recourseCostIsPromoted() in
// pf_ProblemGraph_Builder.cpp).
//
// WHAT THIS FILE CHECKS: a keyword occurrence that is part of a longer
// identifier, through `maximize` and through `minimize`, is not an objective
// statement; a real promotion is still detected and pure feasibility recourse
// still accepted (the controls). Every check passes on today's code.

#include "pf_ResourceDrive.h"

#include <iostream>
#include <string>

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    g_Checks++;
    if (!condition)
    {
        g_Failures++;
        std::cout << "FAIL  " << what << "\n";
    }
    else
    {
        std::cout << "ok    " << what << "\n";
    }
}

void report(const std::string& source, bool answer)
{
    std::cout << "      pf_ModelObjectiveMentionsEpigraph(...) -> "
              << (answer ? "true" : "false") << "\n        source: ";
    for (std::size_t i = 0U; i < source.size(); ++i)
    {
        std::cout << (source[i] == '\n' ? ' ' : source[i]);
    }
    std::cout << "\n";
}

//---------------------------------------------------------------------------
// `maximized_load` is a NAME, not the keyword `maximize`. The
// objective here is `minimize cost: ...` and it does not name pf_theta; the
// epigraph appears only in a constraint row.
//---------------------------------------------------------------------------
void testIdentifierBeginningWithMaximizeIsNotAnObjective()
{
    const std::string source =
        "minimize cost: sum <i> in I: c[i]*x[i];\n"
        "subto cap: maximized_load + pf_theta <= 10;\n";

    const bool answer = pf_ModelObjectiveMentionsEpigraph(source, "pf_theta");
    report(source, answer);

    check(!answer,
          "an identifier that merely BEGINS with \"maximize\" does not "
          "open an objective statement, so this model's objective does not "
          "mention pf_theta");
}

//---------------------------------------------------------------------------
// The same case through `minimize`, so a scan that bounded only one of the
// two keywords is caught.
//---------------------------------------------------------------------------
void testIdentifierBeginningWithMinimizeIsNotAnObjective()
{
    const std::string source =
        "maximize profit: sum <i> in I: p[i]*x[i];\n"
        "subto floor: minimize_slack + pf_theta >= 1;\n";

    const bool answer = pf_ModelObjectiveMentionsEpigraph(source, "pf_theta");
    report(source, answer);

    check(!answer,
          "an identifier that merely BEGINS with \"minimize\" does not "
          "open an objective statement either");
}

//---------------------------------------------------------------------------
// The controls. A repair that answered "false" unconditionally would pass the
// two cases above; these pin the behaviour the function exists for.
//---------------------------------------------------------------------------
void testARealPromotionIsStillDetected()
{
    const std::string promoted =
        "minimize cost: sum <i> in I: c[i]*x[i] + pf_theta;\n"
        "subto cap: sum <i> in I: x[i] <= 10;\n";
    const bool answer = pf_ModelObjectiveMentionsEpigraph(promoted, "pf_theta");
    report(promoted, answer);
    check(answer,
          "control: an objective that genuinely carries the epigraph IS detected");
}

void testPureFeasibilityRecourseIsStillAccepted()
{
    const std::string pure =
        "minimize cost: sum <i> in I: c[i]*x[i];\n"
        "subto link: sum <i> in I: x[i] + pf_theta >= 1;\n";
    const bool answer = pf_ModelObjectiveMentionsEpigraph(pure, "pf_theta");
    report(pure, answer);
    check(!answer,
          "control: an epigraph named only in a constraint is not a promotion");
}

} // namespace

int main()
{
    std::cout << "bh2u_ResourceDrive_Red test: the objective scanner tests both "
                 "keyword boundaries\n";

    testIdentifierBeginningWithMaximizeIsNotAnObjective();
    testIdentifierBeginningWithMinimizeIsNotAnObjective();
    testARealPromotionIsStillDetected();
    testPureFeasibilityRecourseIsStillAccepted();

    std::cout << g_Checks << " checks, " << g_Failures << " failures\n";
    if (g_Failures != 0)
    {
        std::cout << "bh2u_ResourceDrive_Red: RED (the finding reproduces)\n";
        return 1;
    }
    std::cout << "bh2u_ResourceDrive_Red: GREEN (the finding does not reproduce)\n";
    return 0;
}
