//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ZimplPatch_Tests.cpp -- A DATA CHANGE WITHOUT A RECOMPILE, on small models.
//
//   pf_ZimplPatch_Tests roles        the text gives every parameter the role of each position that reads it
//   pf_ZimplPatch_Tests words <mmlscan.l>   the reading's reserved words are the words of Zimpl's scanner, no more
//                                    and no fewer; each second spelling the scanner gives a word, and a string
//                                    between single quotes, is read as its first: the roles are the same
//   pf_ZimplPatch_Tests classes      costs, bounds, sides and their combinations patch to the compile's bytes,
//                                    in both name forms
//   pf_ZimplPatch_Tests structure    a parameter read at a structural or coefficient position recompiles whatever
//                                    its new value; so does a text change outside a value position
//   pf_ZimplPatch_Tests declines     a value change the MPS writer would place differently recompiles, with its reason
//   pf_ZimplPatch_Tests record       the seam's record says how each revision's model is made
//
// Every patched or unchanged answer is compared with a compile of the same revision, MPS and name table, byte for
// byte.

#include "pf_ZimplCompiler.h"
#include "pf_ZimplModelText.h"
#include "pf_ZimplPatch.h"
#include "pf_ZimplSeam.h"

#include <cctype>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace
{
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    std::cout << (condition ? "  ok    " : "  FAIL  ") << what << "\n";
    if (!condition) g_Failures++;
}

// The model every case varies.  Its numbers come from data files, so a revision changes data, not text.
const char* const kModel =
    "set I := {1 .. 4};\n"
    "param c[I] := read \"c.dat\" as \"<1n> 2n\" comment \"#\";\n"
    "param lo[I] := read \"bnd.dat\" as \"<1n> 2n\" comment \"#\";\n"
    "param up[I] := read \"bnd.dat\" as \"<1n> 3n\" comment \"#\";\n"
    "param w[I] := read \"w.dat\" as \"<1n> 2n\" comment \"#\";\n"
    "param b := read \"s.dat\" as \"1n\" use 1 comment \"#\";\n"
    "param rlo := read \"s.dat\" as \"2n\" use 1 comment \"#\";\n"
    "param rhi := read \"s.dat\" as \"3n\" use 1 comment \"#\";\n"
    "param e := read \"s.dat\" as \"4n\" use 1 comment \"#\";\n"
    "param k0 := read \"s.dat\" as \"5n\" use 1 comment \"#\";\n"
    "param lim := read \"s.dat\" as \"6n\" use 1 comment \"#\";\n"
    "param cz := read \"s.dat\" as \"7n\" use 1 comment \"#\";\n"
    "param spare := read \"s.dat\" as \"8n\" use 1 comment \"#\";\n"
    "var x[<i> in I] real >= lo[i] <= up[i];\n"
    "var y real >= 0;\n"
    "var z real >= 0;\n"
    "minimize cost: sum <i> in I: c[i] * x[i] + 2 * y + cz * z + k0;\n"
    "subto cap: sum <i> in I: w[i] * x[i] <= b;\n"
    "subto rng: rlo <= x[1] + x[2] <= rhi;\n"
    "subto eq: x[3] - x[4] == e;\n"
    "subto part: forall <i> in I with i <= lim do x[i] + y >= 0;\n";

struct Values
{
    double c[4]  = {3, 0, 2, 1};
    double lo[4] = {0, 0, 1, 0};
    double up[4] = {10, 8, 6, 4};
    double w[4]  = {1, 2, 1, 3};
    double b = 9, rlo = 1, rhi = 7, e = 0, k0 = 5, lim = 3, cz = 0, spare = 0;
    std::string unread = "nothing reads this\n";
};

std::string num(double v)
{
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.17g", v);
    return buf;
}

pf_ZimplCompileRequest request(const Values& v, bool fullNames, const std::string& model = kModel)
{
    pf_ZimplCompileRequest r;
    r.entryFileName = "m.zpl";
    r.conNameFormat = fullNames ? pf_ZimplConNameForm::Full : pf_ZimplConNameForm::Default;
    r.generateTbl = true;
    r.storageMode = pf_ZimplStorageMode::MemoryOnly;
    pf_ZimplVirtualFile m;
    m.logicalName = "m.zpl";
    m.bytes = model;
    r.sourceFiles.push_back(m);
    std::ostringstream c, bnd, w, s;
    for (int i = 0; i < 4; ++i)
    {
        c << (i + 1) << " " << num(v.c[i]) << "\n";
        bnd << (i + 1) << " " << num(v.lo[i]) << " " << num(v.up[i]) << "\n";
        w << (i + 1) << " " << num(v.w[i]) << "\n";
    }
    s << num(v.b) << " " << num(v.rlo) << " " << num(v.rhi) << " " << num(v.e) << " " << num(v.k0) << " "
      << num(v.lim) << " " << num(v.cz) << " " << num(v.spare) << "\n";
    const std::pair<const char*, std::string> files[] = {
        {"c.dat", c.str()}, {"bnd.dat", bnd.str()}, {"w.dat", w.str()}, {"s.dat", s.str()}, {"unread.dat", v.unread}};
    for (const auto& f : files)
    {
        pf_ZimplVirtualFile d;
        d.logicalName = f.first;
        d.bytes = f.second;
        r.dataFiles.push_back(d);
    }
    return r;
}

pf_ZimplCompileResult compile(const pf_ZimplCompileRequest& r, bool digests)
{
    std::unique_ptr<pf_ZimplCompiler> compiler = pf_ZimplCompiler::create(pf_ZimplBackendKind::InProcess);
    pf_ZimplCompileRequest q = r;
    if (digests) q.digestSymbols = pf_ZimplPatch::digestNames(r);
    return compiler->compile(q);
}

std::string bytes(const pf_ZimplCompileResult& r, pf_ZimplArtifact::Kind kind)
{
    const std::string* const s = r.artifact(kind);
    return s == NULL ? std::string() : *s;
}

// Patch `next` into the compile of `base`; when the patch answers, compare it with the compile of `next`.
pf_ZimplPatch::Result patchOf(const pf_ZimplCompileRequest& base, const pf_ZimplCompileRequest& next, bool& same)
{
    const pf_ZimplCompileResult held = compile(base, true);
    pf_ZimplPatch::Held h;
    h.request = base;
    h.mps = bytes(held, pf_ZimplArtifact::Kind::Mps);
    h.tbl = bytes(held, pf_ZimplArtifact::Kind::Tbl);
    h.symbolDigests = held.symbolDigests;
    const pf_ZimplPatch::Result r = pf_ZimplPatch::patch(h, next);
    same = false;
    if (r.outcome != pf_ZimplPatch::Outcome::Recompile)
    {
        const pf_ZimplCompileResult fresh = compile(next, false);
        same = fresh.ok && r.mps == bytes(fresh, pf_ZimplArtifact::Kind::Mps) &&
               r.tbl == bytes(fresh, pf_ZimplArtifact::Kind::Tbl);
    }
    return r;
}

const char* outcomeWord(pf_ZimplPatch::Outcome o)
{
    return o == pf_ZimplPatch::Outcome::Patched ? "patched" : o == pf_ZimplPatch::Outcome::Unchanged ? "unchanged"
                                                                                                    : "recompile";
}

void expectPatched(const std::string& what, const Values& base, const Values& next, const std::string& cls,
                   const std::string& model = kModel)
{
    for (int full = 0; full < 2; ++full)
    {
        bool same = false;
        const pf_ZimplPatch::Result r = patchOf(request(base, full != 0, model), request(next, full != 0, model), same);
        check(r.outcome == pf_ZimplPatch::Outcome::Patched && r.changeClass == cls && same,
              what + (full ? " (full names)" : " (default names)") + ": " + outcomeWord(r.outcome) + " " +
                  r.changeClass + (same ? ", the compile's bytes" : ", NOT the compile's bytes") +
                  (r.outcome == pf_ZimplPatch::Outcome::Recompile ? " -- " + r.reason : std::string()));
    }
}

void expectRecompile(const std::string& what, const Values& base, const Values& next, const std::string& cls,
                     const std::string& reasonHas, const std::string& model = kModel,
                     const std::string& nextModel = std::string())
{
    bool same = false;
    const pf_ZimplPatch::Result r =
        patchOf(request(base, true, model), request(next, true, nextModel.empty() ? model : nextModel), same);
    check(r.outcome == pf_ZimplPatch::Outcome::Recompile && r.changeClass == cls &&
              r.reason.find(reasonHas) != std::string::npos,
          what + ": " + outcomeWord(r.outcome) + " " + r.changeClass + " -- " + r.reason);
}

// ----- roles ----------------------------------------------------------------------------------------------------
void caseRoles()
{
    std::map<std::string, std::string> files;
    files["m.zpl"] = kModel;
    const pf_ZimplModelText::Analysis a = pf_ZimplModelText::analyze("m.zpl", files);
    check(a.ok && a.refusal.empty(), "the model reads whole: " + a.error + a.refusal);
    auto role = [&](const std::string& name) {
        auto it = a.roles.find(name);
        return pf_ZimplModelText::roleWords(it == a.roles.end() ? 0u : it->second);
    };
    check(role("c") == "cost", "c, an objective coefficient: " + role("c"));
    check(role("k0") == "cost", "k0, the objective's constant: " + role("k0"));
    check(role("cz") == "cost", "cz, an objective coefficient: " + role("cz"));
    check(role("lo") == "bound" && role("up") == "bound", "lo and up, variable bounds: " + role("lo") + ", " + role("up"));
    check(role("b") == "side" && role("rlo") == "side" && role("rhi") == "side" && role("e") == "side",
          "b, rlo, rhi, e, constraint sides: " + role("b") + ", " + role("rlo") + ", " + role("rhi") + ", " + role("e"));
    check(role("w") == "coefficient", "w, a matrix coefficient: " + role("w"));
    check(role("lim") == "structural", "lim, read by a with filter: " + role("lim"));
    check(role("I") == "structural", "I, an index set: " + role("I"));
    check(role("spare") == "none", "spare, read by nothing: " + role("spare"));

    // The structural positions the rule names: a set definition, a with filter, an if, a forall range, a sum range,
    // a subto condition.
    files["m.zpl"] =
        "param n := 3;\nparam m := 2;\nparam p := 1;\nparam q := 4;\nparam r := 5;\nparam t := 6;\n"
        "set S := {1 .. n};\n"
        "var v[S] real >= 0;\n"
        "minimize o: sum <i> in {1 .. m}: v[i];\n"
        "subto a: forall <i> in S with i >= p do v[i] <= 10;\n"
        "subto b: forall <i> in {1 .. q} do if i <= 2 then v[1] else v[2] end >= 0;\n"
        "subto c: if r > 2 then v[1] >= 0 else v[2] >= 0 end;\n"
        "subto d: sum <i> in S with i < t: v[i] <= 3;\n";
    const pf_ZimplModelText::Analysis b = pf_ZimplModelText::analyze("m.zpl", files);
    check(b.ok && b.refusal.empty(), "the positions model reads whole: " + b.error + b.refusal);
    for (const char* name : {"n", "m", "p", "q", "r", "t"})
    {
        auto it = b.roles.find(name);
        const std::string words = pf_ZimplModelText::roleWords(it == b.roles.end() ? 0u : it->second);
        check(words == "structural", std::string(name) + " is structural: " + words);
    }

    files["m.zpl"] = "var x real >= 0;\nvar y binary;\nsubto s: vif y == 1 then x <= 3 end;\nminimize o: x;\n";
    const pf_ZimplModelText::Analysis c = pf_ZimplModelText::analyze("m.zpl", files);
    check(!c.refusal.empty(), "a vif is a construct the reading does not follow: " + c.refusal);
}

// ----- words ----------------------------------------------------------------------------------------------------
// The spellings of mmlscan.l's rules that are nothing but quoted spellings: `"mod"|"modulo"   { ... }` gives mod and
// modulo. The words among them are returned, the others (operators) put in `others`.
std::vector<std::string> scannerWords(const std::string& path, std::vector<std::string>& others)
{
    std::vector<std::string> words;
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line))
    {
        if (line.empty() || line[0] != '"') continue;
        std::vector<std::string> spellings;
        size_t at = 0;
        while (at < line.size() && line[at] == '"')
        {
            std::string spelling;
            size_t k = at + 1;
            for (; k < line.size() && line[k] != '"'; ++k)
            {
                if (line[k] == '\\' && k + 1 < line.size()) ++k;
                spelling.push_back(line[k]);
            }
            spellings.push_back(spelling);
            at = k + 1;
            if (at < line.size() && line[at] == '|') ++at;
            else break;
        }
        // a rule that goes on after its quoted part (a number that begins with a point) is not a spelling
        if (at < line.size() && !std::isspace(static_cast<unsigned char>(line[at]))) continue;
        for (const std::string& spelling : spellings)
        {
            bool word = !spelling.empty();
            for (char c : spelling) word = word && (std::isalnum(static_cast<unsigned char>(c)) || c == '_');
            (word ? words : others).push_back(spelling);
        }
    }
    return words;
}

std::string roleIn(const std::string& model, const std::string& name)
{
    std::map<std::string, std::string> files;
    files["m.zpl"] = model;
    const pf_ZimplModelText::Analysis a = pf_ZimplModelText::analyze("m.zpl", files);
    if (!a.ok || !a.refusal.empty()) return "unread (" + a.error + a.refusal + ")";
    auto it = a.roles.find(name);
    return pf_ZimplModelText::roleWords(it == a.roles.end() ? 0u : it->second);
}

void caseWords(const std::string& scanner)
{
    std::vector<std::string> others;
    const std::vector<std::string> words = scannerWords(scanner, others);
    check(words.size() >= 90U, "the scanner's rules give its words (" + std::to_string(words.size()) + " read from " + scanner + ")");
    // the spellings that are not words, all of them: a scanner with one more gives the reading a spelling to learn
    std::string spellings;
    for (const std::string& o : others) spellings += (spellings.empty() ? "" : " ") + o;
    check(spellings == "** ^ := == <= >= < > != ! | : .. \\", "the scanner's other spellings are the ones the reading knows: " + spellings);
    const std::set<std::string>& reserved = pf_ZimplModelText::reservedWords();
    std::string unknown, surplus;
    for (const std::string& w : words)
        if (reserved.count(w) == 0) unknown += (unknown.empty() ? "" : " ") + w;
    const std::set<std::string> scanned(words.begin(), words.end());
    for (const std::string& w : reserved)
        if (scanned.count(w) == 0) surplus += (surplus.empty() ? "" : " ") + w;
    check(unknown.empty(), "every word of the scanner is a reserved word of the reading: " + (unknown.empty() ? std::string("all") : unknown));
    check(surplus.empty(), "and the reading reserves no other word: " + (surplus.empty() ? std::string("none") : surplus));
    check(reserved.count("x") == 0 && reserved.count("demand") == 0, "a name is not a reserved word");

    const std::string head = "set I := {1 .. 3};\nparam a := 7;\nparam g[I] := <1> 1, <2> 1, <3> 1;\nparam d[I] := <1> 4, <2> 5, <3> 6;\n"
                             "var x[I] real >= 0 <= 10;\nvar y real >= 0;\nminimize cost: sum <i> in I: x[i] + 2 * y;\n";
    // mod and modulo: a parameter in a product with a variable, before a signed factor
    check(roleIn(head + "subto need: forall <i> in I do a mod +5 * x[i] + y >= d[i];\n", "a") == "coefficient",
          "a in `a mod +5 * x[i]` is a coefficient: " + roleIn(head + "subto need: forall <i> in I do a mod +5 * x[i] + y >= d[i];\n", "a"));
    check(roleIn(head + "subto need: forall <i> in I do a modulo +5 * x[i] + y >= d[i];\n", "a") == "coefficient",
          "a in `a modulo +5 * x[i]` is a coefficient: " + roleIn(head + "subto need: forall <i> in I do a modulo +5 * x[i] + y >= d[i];\n", "a"));
    check(roleIn(head + "subto need: forall <i> in I do x[i] + y >= d[i] modulo -4;\n", "d") == "side",
          "d in `d[i] modulo -4`, where no variable stands, is a side: " + roleIn(head + "subto need: forall <i> in I do x[i] + y >= d[i] modulo -4;\n", "d"));
    // with and |, do and : -- a filter and the end of a range
    for (const char* range : {"sum <j> in I with g[j] > 0 do x[j]", "sum <j> in I | g[j] > 0 : x[j]", "sum <j> in I with g[j] > 0 : x[j]",
                              "sum <j> in I | g[j] > 0 do x[j]"})
    {
        const std::string model = head + "subto need: forall <i> in I do (" + range + ") + y >= d[i];\n";
        check(roleIn(model, "g") == "structural" && roleIn(model, "d") == "side",
              std::string("the filter of `") + range + "` is structural and the side a side: " + roleIn(model, "g") + ", " + roleIn(model, "d"));
    }
    // without and \ -- a set expression in a range
    for (const char* range : {"forall <i> in I without {a} do", "forall <i> in I \\ {a} do"})
    {
        const std::string model = head + "subto need: " + range + " x[i] + y >= d[i];\n";
        check(roleIn(model, "a") == "structural" && roleIn(model, "d") == "side",
              std::string("a in `") + range + "` is structural: " + roleIn(model, "a") + ", " + roleIn(model, "d"));
    }
    // ** and ^ -- a power of numbers at a side
    for (const char* power : {"2 ** a", "2 ^ a"})
    {
        const std::string model = head + "subto need: forall <i> in I do x[i] + y >= d[i] + " + power + ";\n";
        check(roleIn(model, "a") == "side", std::string("a in `") + power + "` at a side is a side: " + roleIn(model, "a"));
    }
    // a string between single quotes is one token, whatever it holds: a bracket, an operator, a comparison
    const std::string strings = "set S := {'p]', 'q+r', \"s<=t\"};\nset I := {1 .. 3};\nparam d[I] := <1> 4, <2> 5, <3> 6;\nparam e := 2;\n"
                                "var x[S * I] real >= 0 <= 10;\nvar y real >= 0;\nminimize cost: sum <s,i> in S * I: x[s,i] + 2 * y;\n";
    for (const char* index : {"'p]'", "'q+r'", "\"s<=t\""})
    {
        const std::string model = strings + "subto need: forall <i> in I do x[" + index + ", i] + y >= d[i] + e;\n";
        check(roleIn(model, "d") == "side" && roleIn(model, "e") == "side",
              std::string("beside x[") + index + ", i] the sides are sides: " + roleIn(model, "d") + ", " + roleIn(model, "e"));
    }
}

// ----- classes --------------------------------------------------------------------------------------------------
void caseClasses()
{
    const Values base;
    Values v;

    v = base;
    v.c[0] = 4;   // a cost changed
    v.c[1] = 6;   // a zero cost becomes one: the column has entries, its OBJECTIV line enters
    v.c[3] = 0;   // a cost becomes zero: its OBJECTIV line leaves
    v.k0 = 7;     // the objective's constant
    expectPatched("costs", base, v, "costs");

    v = base;
    v.lo[2] = 2;
    v.up[3] = 2.5;
    v.up[0] = 0;  // lower = upper: an FX column, its value carried in the name table
    expectPatched("bounds", base, v, "bounds");

    v = base;
    v.b = 11;
    v.rhi = 8;    // a range's upper side: its RANGES entry
    v.rlo = 0;    // a range's lower side to zero: its RHS entry leaves
    v.e = 2;      // an equality's zero side becomes one: its RHS entry enters
    expectPatched("sides", base, v, "sides");

    v = base;
    v.c[0] = 4;
    v.lo[2] = 2;
    v.b = 11;
    expectPatched("costs, bounds and sides together", base, v, "costs+bounds+sides");

    v = base;
    v.up[3] = 3;
    v.e = 1;
    expectPatched("bounds and sides together", base, v, "bounds+sides");

    // A number written in the text at a cost position: the text changes, its program header is written again.
    std::string text = kModel;
    const std::string from = "2 * y";
    text.replace(text.find(from), from.size(), "5 * y");
    bool same = false;
    const pf_ZimplPatch::Result r = patchOf(request(base, true), request(base, true, text), same);
    check(r.outcome == pf_ZimplPatch::Outcome::Patched && r.changeClass == "costs" && same,
          std::string("a cost written in the text: ") + outcomeWord(r.outcome) + " " + r.changeClass +
              (same ? ", the compile's bytes" : ", NOT the compile's bytes") + " -- " + r.reason);

    // Values the model does not read: the held model is the revision's.
    v = base;
    v.unread = "something else\n";
    v.spare = 42;
    same = false;
    const pf_ZimplPatch::Result u = patchOf(request(base, true), request(v, true), same);
    check(u.outcome == pf_ZimplPatch::Outcome::Unchanged && same,
          std::string("a file nothing reads and a parameter nothing reads: ") + outcomeWord(u.outcome) + " " +
              u.changeClass + (same ? ", the compile's bytes" : ", NOT the compile's bytes"));

    // A maximizing objective: its costs are written negated.
    std::string maxText = kModel;
    maxText.replace(maxText.find("minimize cost"), 13, "maximize cost");
    maxText.replace(maxText.find("subto cap"), 0, "subto top: sum <i> in I: x[i] <= 30;\n");
    v = base;
    v.c[0] = 4;
    v.c[1] = 1;
    expectPatched("costs of a maximizing objective", base, v, "costs", maxText);
}

// ----- structure ------------------------------------------------------------------------------------------------
void caseStructure()
{
    const Values base;
    Values v;

    v = base;
    v.lim = 3.5;   // the same rows: 1, 2 and 3 are still <= lim; it is structural whatever its value
    expectRecompile("lim, read by a with filter, to a value that keeps the rows", base, v, "structure",
                    "lim changed and is read at a structural position");

    v = base;
    v.lim = 2;
    expectRecompile("lim to a value that drops a row", base, v, "structure", "lim changed");

    v = base;
    v.w[0] = 2;
    expectRecompile("w, a matrix coefficient", base, v, "structure", "w changed and is read at a coefficient position");

    std::string text = kModel;
    const std::string from = "with i <= lim";
    text.replace(text.find(from), from.size(), "with i < lim");
    expectRecompile("the text of a with filter", base, base, "structure", "", kModel, text);

    std::string extra = kModel;
    extra += "subto more: x[1] <= 5;\n";
    expectRecompile("a constraint added to the text", base, base, "structure", "", kModel, extra);
}

// ----- declines -------------------------------------------------------------------------------------------------
void caseDeclines()
{
    const Values base;
    Values v;

    v = base;
    v.rlo = 7;   // = rhi: the range becomes an equality, and its RANGES entry would leave
    expectRecompile("a range whose sides meet", base, v, "sides", "would change its range");

    v = base;
    v.cz = 1;    // z has no entry: a cost would be its only line
    expectRecompile("a cost on a column with no entry", base, v, "costs", "would enter the model with a cost");

    v = base;
    v.k0 = 0;    // the objective's constant leaves with its column
    expectRecompile("the objective's constant to zero", base, v, "costs", "holds a cost the revision's objective does not reach");
}

// ----- the seam's record ----------------------------------------------------------------------------------------
void caseRecord()
{
    const Values base;
    Values costs = base;
    costs.c[0] = 4;
    Values coeff = base;
    coeff.w[1] = 5;
    const std::string site = "test-site";
    bool hit = false;
    pf_ZimplSeam::RevisionRecord rec;

    const pf_ZimplCompileResult first = pf_ZimplSeam::compileRevision(request(base, true), pf_ZimplBackendKind::InProcess, site, hit, rec);
    check(first.ok && rec.outcome == "recompiled" && rec.changeClass == "first",
          "the first model: " + rec.outcome + " " + rec.changeClass);
    pf_ZimplSeam::emitRevision("subprob", "1", rec);

    (void)pf_ZimplSeam::compileRevision(request(base, true), pf_ZimplBackendKind::InProcess, site, hit, rec);
    check(hit && rec.outcome == "unchanged" && rec.changeClass == "none",
          "the same revision again: " + rec.outcome + " " + rec.changeClass);

    const pf_ZimplCompileResult patched =
        pf_ZimplSeam::compileRevision(request(costs, true), pf_ZimplBackendKind::InProcess, site, hit, rec);
    const pf_ZimplCompileResult fresh = compile(request(costs, true), false);
    check(rec.outcome == "patched" && rec.changeClass == "costs" && rec.columns == 1 &&
              bytes(patched, pf_ZimplArtifact::Kind::Mps) == bytes(fresh, pf_ZimplArtifact::Kind::Mps) &&
              bytes(patched, pf_ZimplArtifact::Kind::Tbl) == bytes(fresh, pf_ZimplArtifact::Kind::Tbl),
          "a cost changed: " + rec.outcome + " " + rec.changeClass + ", the compile's bytes");
    pf_ZimplSeam::emitRevision("subprob", "2", rec);

    (void)pf_ZimplSeam::compileRevision(request(base, true), pf_ZimplBackendKind::InProcess, site, hit, rec);
    check(hit && rec.outcome == "cached", "back to the first revision, which the cache holds: " + rec.outcome);

    (void)pf_ZimplSeam::compileRevision(request(coeff, true), pf_ZimplBackendKind::InProcess, site, hit, rec);
    check(rec.outcome == "recompiled" && rec.changeClass == "structure",
          "a coefficient changed: " + rec.outcome + " " + rec.changeClass + " -- " + rec.reason);
    pf_ZimplSeam::emitRevision("subprob", "3", rec);

    (void)pf_ZimplSeam::compileRevision(request(costs, false), pf_ZimplBackendKind::CliProcess, "cli-site", hit, rec);
    (void)pf_ZimplSeam::compileRevision(request(base, false), pf_ZimplBackendKind::CliProcess, "cli-site", hit, rec);
    check(rec.outcome == "recompiled" && rec.changeClass == "unknown",
          "the command-line compiler compiles every revision: " + rec.outcome + " " + rec.changeClass);
}
}

int main(int argc, char** argv)
{
    const std::string which = (argc > 1) ? argv[1] : "";
    if (which == "roles") caseRoles();
    else if (which == "classes") caseClasses();
    else if (which == "structure") caseStructure();
    else if (which == "declines") caseDeclines();
    else if (which == "record") caseRecord();
    else if (which == "words" && argc > 2) caseWords(argv[2]);
    else
    {
        std::cout << "usage: pf_ZimplPatch_Tests roles|classes|structure|declines|record|words <mmlscan.l>\n";
        return 2;
    }
    std::cout << (g_Failures == 0 ? "PASS" : "FAIL") << " (" << g_Failures << " failure(s))\n";
    return g_Failures == 0 ? 0 : 1;
}
