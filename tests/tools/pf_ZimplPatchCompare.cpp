//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_ZimplPatchCompare -- a revision's patched model against the model a
//  compile of the same revision produces, node by node, byte for byte.
//
//  pf_ZimplPatchCompare apply <problem.json> <source-root> <before.json> <after.json> <update.json>...
//
//      The updates applied in order as `pf_App --update` applies each: the
//      document is submitted, its canonical form (what the topology snapshot
//      carries) is loaded into a second manager with external resources
//      resolved against <source-root>, and each update is applied to the
//      revision the one before it made.  Writes the canonical documents of the
//      revision the last update is applied to and of the revision it makes.
//      Exit 0 applied, with one line "APPLIED revision=<n>"; 3 the last update
//      refused, with one line "REFUSED <read|apply> \"<the report>\""; 2 usage,
//      an earlier update refused, or a file that cannot be read or written.
//
//  pf_ZimplPatchCompare compare <before-units> <after-units>...
//
//      Staging plans (`pf_App --dry-run --dump-staging`), one directory per
//      compile unit: the revision a node holds and one or more revisions of
//      it, each compared on its own.  A unit whose inputs did not change is the artifact
//      cache's (identical).  For every other unit: the before request is
//      compiled as a node compiles it (the in-process compiler, its values
//      digested) and the after request is patched into that model
//      (pf_ZimplPatch); where the patch answers, the after request is compiled
//      on its own, and the patch's MPS and name table must be the compile's,
//      byte for byte.  One line per unit:
//
//        UNIT <unit> outcome=<identical|patched|unchanged|recompiled|added|removed|failed> class=<c>
//             match=<yes|no|-> mps=<bytes> columns=<n> rows=<n> compileMs=<the after compile>
//             patchMs=<the patch> reason="<why>"
//
//      after a line "REVISION <after-units>", then "SUMMARY units=<n> identical=<n> patched=<n> unchanged=<n>
//      recompiled=<n> mismatched=<n> failed=<n>" for that revision.
//      Exit 0 when no unit mismatched and every compile succeeded, 1
//      otherwise, 2 on usage or a unit that cannot be read.  With
//      PF_PATCH_COMPARE_KEEP naming a directory, a mismatched unit's two
//      models are written there.
//
//  pf_ZimplPatchCompare probe <entry.zpl> <before-dir> <after-dir> [full]
//
//      One model and one revision of it, each a directory of the model's files
//      under their own names (the *.zpl files its sources, the others its
//      data); `full` asks for the constraint names of "-n cf".  The model of
//      <before-dir> is compiled as a node compiles its first model, the
//      revision of <after-dir> is patched into it, and the revision is compiled
//      on its own.  One line:
//
//        PROBE outcome=<patched|unchanged|recompiled|failed> class=<c> match=<yes|no|->
//              columns=<n> rows=<n> patchMs=<the patch> reason="<why>"
//
//      Exit 0 when the patch declined or its MPS and name table are the
//      compile's byte for byte, 1 on a mismatch or a compile that failed, 2 on
//      usage or a directory that cannot be read.

#include "pf_ProblemInput.h"
#include "pf_ProblemInput_Manager.h"
#include "pf_ZimplCompiler.h"
#include "pf_ZimplPatch.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <dirent.h>
#include <sys/stat.h>

namespace
{
    bool readFile(const std::string& path, std::string& bytes)
    {
        std::ifstream in(path, std::ios::binary);
        if (!in) return false;
        std::ostringstream s;
        s << in.rdbuf();
        bytes = s.str();
        return true;
    }

    bool writeFile(const std::string& path, const std::string& bytes)
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << bytes;
        return static_cast<bool>(out);
    }

    std::vector<std::string> directories(const std::string& root)
    {
        std::vector<std::string> out;
        DIR* const dir = ::opendir(root.c_str());
        if (dir == NULL) return out;
        struct dirent* entry;
        while ((entry = ::readdir(dir)) != NULL)
        {
            const std::string name = entry->d_name;
            if (name == "." || name == "..") continue;
            struct stat st;
            if (::stat((root + "/" + name).c_str(), &st) == 0 && S_ISDIR(st.st_mode)) out.push_back(name);
        }
        (void)::closedir(dir);
        std::sort(out.begin(), out.end());
        return out;
    }

    // One unit of a staging plan (pf_StagingDump::writeUnit): request.txt, sources/, data/.
    bool readUnit(const std::string& dir, pf_ZimplCompileRequest& request, std::string& error)
    {
        std::string manifest;
        if (!readFile(dir + "/request.txt", manifest))
        {
            error = "no request.txt in " + dir;
            return false;
        }
        std::map<std::string, std::string> sanitized;   // "source <name>" -> file name
        std::vector<std::pair<std::string, std::string>> files;   // (kind, logical name)
        std::istringstream lines(manifest);
        std::string line;
        while (std::getline(lines, line))
        {
            const size_t eq = line.find('=');
            if (line.compare(0, 10, "sanitized ") == 0)
            {
                const size_t arrow = line.find(" -> ");
                if (arrow == std::string::npos) continue;
                sanitized[line.substr(10, arrow - 10)] = line.substr(arrow + 4);
            }
            else if (line.compare(0, 7, "source ") == 0 || line.compare(0, 5, "data ") == 0)
            {
                const size_t first = line.find(' ');
                const size_t last = line.rfind(' ');
                if (last == first) continue;
                files.push_back(std::make_pair(line.substr(0, first), line.substr(first + 1, last - first - 1)));
            }
            else if (eq != std::string::npos)
            {
                const std::string key = line.substr(0, eq), value = line.substr(eq + 1);
                if (key == "entryFileName") request.entryFileName = value;
                else if (key == "conNameFormat")
                    request.conNameFormat = value == "Full" ? pf_ZimplConNameForm::Full : pf_ZimplConNameForm::Default;
                else if (key == "generateTbl") request.generateTbl = value == "1";
                else if (key == "storageMode")
                    request.storageMode = value == "Hybrid" ? pf_ZimplStorageMode::Hybrid : pf_ZimplStorageMode::MemoryOnly;
            }
        }
        for (const auto& f : files)
        {
            auto s = sanitized.find(f.first + " " + f.second);
            const std::string name = s == sanitized.end() ? f.second : s->second;
            pf_ZimplVirtualFile v;
            v.logicalName = f.second;
            if (!readFile(dir + "/" + (f.first == "source" ? "sources/" : "data/") + name, v.bytes))
            {
                error = "cannot read " + f.first + " " + f.second + " in " + dir;
                return false;
            }
            (f.first == "source" ? request.sourceFiles : request.dataFiles).push_back(v);
        }
        if (request.entryFileName.empty())
        {
            error = "no entryFileName in " + dir + "/request.txt";
            return false;
        }
        return true;
    }

    std::string quoted(std::string s)
    {
        std::replace(s.begin(), s.end(), '"', '\'');
        std::replace(s.begin(), s.end(), '\n', ' ');
        return "\"" + s + "\"";
    }

    std::string firstDiagnostic(const pf_ZimplCompileResult& r)
    {
        for (const std::string& d : r.diagnostics)
            if (!d.empty()) return d.substr(0, d.find('\n'));
        return "no diagnostics";
    }

    // The held model of one unit, compiled once for every revision compared against it.
    struct HeldUnit
    {
        bool                  read = false;
        std::string           error;
        pf_ZimplCompileRequest request;
        pf_ZimplCompileResult result;
    };

    int compare(const std::string& beforeRoot, const std::vector<std::string>& afterRoots)
    {
        std::unique_ptr<pf_ZimplCompiler> compiler = pf_ZimplCompiler::create(pf_ZimplBackendKind::InProcess);
        const std::vector<std::string> before = directories(beforeRoot);
        std::map<std::string, HeldUnit> heldUnits;
        bool clean = true;
        for (const std::string& afterRoot : afterRoots)
        {
            const std::vector<std::string> after = directories(afterRoot);
            std::set<std::string> units(before.begin(), before.end());
            units.insert(after.begin(), after.end());
            size_t identical = 0, patched = 0, unchanged = 0, recompiled = 0, mismatched = 0, failed = 0;
            std::cout << "REVISION " << afterRoot << "\n";
            for (const std::string& unit : units)
            {
                const bool inBefore = std::find(before.begin(), before.end(), unit) != before.end();
                const bool inAfter = std::find(after.begin(), after.end(), unit) != after.end();
                if (!inBefore || !inAfter)
                {
                    std::cout << "UNIT " << unit << " outcome=" << (inAfter ? "added" : "removed")
                              << " class=structure match=- mps=0 columns=0 rows=0 compileMs=0 patchMs=0 reason=\"the node is "
                              << (inAfter ? "new in" : "gone from") << " the revision\"\n";
                    ++recompiled;
                    continue;
                }
                HeldUnit& hu = heldUnits[unit];
                if (!hu.read)
                {
                    hu.read = true;
                    if (!readUnit(beforeRoot + "/" + unit, hu.request, hu.error))
                    {
                        std::cerr << "pf_ZimplPatchCompare: " << hu.error << "\n";
                        return 2;
                    }
                }
                pf_ZimplCompileRequest b;
                std::string error;
                if (!readUnit(afterRoot + "/" + unit, b, error))
                {
                    std::cerr << "pf_ZimplPatchCompare: " << error << "\n";
                    return 2;
                }
                const pf_ZimplCompileRequest& a = hu.request;
                if (pf_ZimplCompiler::digest(a) == pf_ZimplCompiler::digest(b))
                {
                    // A node compiles identical inputs once: the artifact cache answers the revision.
                    std::cout << "UNIT " << unit << " outcome=identical class=none match=- mps=0 columns=0 rows=0"
                              << " compileMs=0 patchMs=0 reason=\"the revision's inputs are the held model's\"\n";
                    ++identical;
                    continue;
                }
                if (hu.result.artifacts.empty() && hu.result.diagnostics.empty())
                {
                    pf_ZimplCompileRequest held = a;
                    held.digestSymbols = pf_ZimplPatch::digestNames(a);
                    hu.result = compiler->compile(held);
                }
                const pf_ZimplCompileResult& first = hu.result;
                const std::string* const mpsA = first.artifact(pf_ZimplArtifact::Kind::Mps);
                const std::string* const tblA = first.artifact(pf_ZimplArtifact::Kind::Tbl);
                if (!first.ok || mpsA == NULL || (a.generateTbl && tblA == NULL))
                {
                    std::cout << "UNIT " << unit << " outcome=failed class=- match=- mps=0 columns=0 rows=0 compileMs=0"
                              << " patchMs=0 reason=" << quoted("before: " + firstDiagnostic(first)) << "\n";
                    ++failed;
                    continue;
                }
                pf_ZimplPatch::Held h;
                h.request = a;
                h.mps = *mpsA;
                h.tbl = tblA != NULL ? *tblA : std::string();
                h.symbolDigests = first.symbolDigests;
                const pf_ZimplPatch::Result r = pf_ZimplPatch::patch(h, b);
                if (r.outcome == pf_ZimplPatch::Outcome::Recompile)
                {
                    // Nothing to compare: the node compiles the revision.
                    std::cout << "UNIT " << unit << " outcome=recompiled class=" << r.changeClass
                              << " match=- mps=0 columns=0 rows=0 compileMs=0 patchMs=" << static_cast<long>(r.totalMs + 0.5)
                              << " reason=" << quoted(r.reason) << "\n";
                    ++recompiled;
                    continue;
                }
                const pf_ZimplCompileResult second = compiler->compile(b);
                const std::string* const mpsB = second.artifact(pf_ZimplArtifact::Kind::Mps);
                const std::string* const tblB = second.artifact(pf_ZimplArtifact::Kind::Tbl);
                if (!second.ok || mpsB == NULL || (b.generateTbl && tblB == NULL))
                {
                    std::cout << "UNIT " << unit << " outcome=failed class=- match=- mps=0 columns=0 rows=0 compileMs=0"
                              << " patchMs=0 reason=" << quoted("after: " + firstDiagnostic(second)) << "\n";
                    ++failed;
                    continue;
                }
                const bool same = r.mps == *mpsB && (tblB == NULL || r.tbl == *tblB);
                if (!same)
                {
                    ++mismatched;
                    const char* const keep = std::getenv("PF_PATCH_COMPARE_KEEP");
                    if (keep != NULL && keep[0] != '\0')
                    {
                        const std::string base = std::string(keep) + "/" + unit;
                        (void)writeFile(base + ".patched.mps", r.mps);
                        (void)writeFile(base + ".compiled.mps", *mpsB);
                        (void)writeFile(base + ".patched.tbl", r.tbl);
                        if (tblB != NULL) (void)writeFile(base + ".compiled.tbl", *tblB);
                    }
                }
                (r.outcome == pf_ZimplPatch::Outcome::Patched ? patched : unchanged) += 1;
                std::cout << "UNIT " << unit
                          << " outcome=" << (r.outcome == pf_ZimplPatch::Outcome::Patched ? "patched" : "unchanged")
                          << " class=" << r.changeClass << " match=" << (same ? "yes" : "no")
                          << " mps=" << mpsB->size() << " columns=" << r.columns << " rows=" << r.rows
                          << " compileMs=" << static_cast<long>(second.timing.totalMs + 0.5)
                          << " patchMs=" << static_cast<long>(r.totalMs + 0.5) << " reason=" << quoted(r.reason) << "\n";
            }
            std::cout << "SUMMARY units=" << units.size() << " identical=" << identical << " patched=" << patched
                      << " unchanged=" << unchanged << " recompiled=" << recompiled << " mismatched=" << mismatched
                      << " failed=" << failed << "\n";
            if (mismatched != 0 || failed != 0) clean = false;
        }
        return clean ? 0 : 1;
    }

    // A directory of a model's files under their own names: the *.zpl files its sources, the others its data.
    bool readModelDirectory(const std::string& dir, const std::string& entry, bool fullNames, pf_ZimplCompileRequest& request)
    {
        request.entryFileName = entry;
        request.conNameFormat = fullNames ? pf_ZimplConNameForm::Full : pf_ZimplConNameForm::Default;
        request.generateTbl = true;
        request.storageMode = pf_ZimplStorageMode::MemoryOnly;
        std::vector<std::string> names;
        DIR* const d = ::opendir(dir.c_str());
        if (d == NULL) return false;
        struct dirent* e;
        while ((e = ::readdir(d)) != NULL)
        {
            const std::string name = e->d_name;
            struct stat st;
            if (::stat((dir + "/" + name).c_str(), &st) == 0 && S_ISREG(st.st_mode)) names.push_back(name);
        }
        (void)::closedir(d);
        std::sort(names.begin(), names.end());
        bool sawEntry = false;
        for (const std::string& name : names)
        {
            pf_ZimplVirtualFile f;
            f.logicalName = name;
            if (!readFile(dir + "/" + name, f.bytes)) return false;
            sawEntry = sawEntry || name == entry;
            const bool source = name.size() > 4 && name.compare(name.size() - 4, 4, ".zpl") == 0;
            (source ? request.sourceFiles : request.dataFiles).push_back(f);
        }
        return sawEntry;
    }

    int probe(const std::string& entry, const std::string& beforeDir, const std::string& afterDir, bool fullNames)
    {
        pf_ZimplCompileRequest a, b;
        if (!readModelDirectory(beforeDir, entry, fullNames, a) || !readModelDirectory(afterDir, entry, fullNames, b))
        {
            std::cerr << "pf_ZimplPatchCompare: cannot read " << beforeDir << " or " << afterDir << ", or " << entry
                      << " is in neither\n";
            return 2;
        }
        std::unique_ptr<pf_ZimplCompiler> compiler = pf_ZimplCompiler::create(pf_ZimplBackendKind::InProcess);
        pf_ZimplCompileRequest held = a;
        held.digestSymbols = pf_ZimplPatch::digestNames(a);
        const pf_ZimplCompileResult first = compiler->compile(held);
        const std::string* const mpsA = first.artifact(pf_ZimplArtifact::Kind::Mps);
        const std::string* const tblA = first.artifact(pf_ZimplArtifact::Kind::Tbl);
        if (!first.ok || mpsA == NULL || tblA == NULL)
        {
            std::cout << "PROBE outcome=failed class=- match=- columns=0 rows=0 patchMs=0 reason="
                      << quoted("before: " + firstDiagnostic(first)) << "\n";
            return 1;
        }
        pf_ZimplPatch::Held h;
        h.request = a;
        h.mps = *mpsA;
        h.tbl = *tblA;
        h.symbolDigests = first.symbolDigests;
        const pf_ZimplPatch::Result r = pf_ZimplPatch::patch(h, b);
        const pf_ZimplCompileResult second = compiler->compile(b);
        const std::string* const mpsB = second.artifact(pf_ZimplArtifact::Kind::Mps);
        const std::string* const tblB = second.artifact(pf_ZimplArtifact::Kind::Tbl);
        if (!second.ok || mpsB == NULL || tblB == NULL)
        {
            std::cout << "PROBE outcome=failed class=- match=- columns=0 rows=0 patchMs=0 reason="
                      << quoted("after: " + firstDiagnostic(second)) << "\n";
            return 1;
        }
        if (r.outcome == pf_ZimplPatch::Outcome::Recompile)
        {
            std::cout << "PROBE outcome=recompiled class=" << r.changeClass << " match=- columns=0 rows=0 patchMs="
                      << r.totalMs << " reason=" << quoted(r.reason) << "\n";
            return 0;
        }
        const bool same = r.mps == *mpsB && r.tbl == *tblB;
        std::cout << "PROBE outcome=" << (r.outcome == pf_ZimplPatch::Outcome::Patched ? "patched" : "unchanged")
                  << " class=" << r.changeClass << " match=" << (same ? "yes" : "no") << " columns=" << r.columns
                  << " rows=" << r.rows << " patchMs=" << r.totalMs << " reason=" << quoted(r.reason) << "\n";
        return same ? 0 : 1;
    }

    int apply(const std::string& problemFile, const std::string& sourceRoot, const std::string& beforeOut,
              const std::string& afterOut, const std::vector<std::string>& updateFiles)
    {
        pf_ProblemInput_Options options;
        options.resolveExternalResources = true;
        options.sourceRoot = sourceRoot;

        pf_ProblemInput_Manager submitted;
        pf_ProblemInput_Commit first;
        pf_ProblemInput_Report firstReport;
        if (!submitted.submitFile(problemFile, first, firstReport, options))
        {
            std::cerr << "pf_ZimplPatchCompare: " << problemFile << " is not a valid document:\n" << firstReport.toText();
            return 2;
        }
        const pf_JsonValue canonical = first.snapshot->canonicalDocument;

        pf_ProblemInput_Manager manager;
        pf_ProblemInput_Commit loaded;
        pf_ProblemInput_Report loadReport;
        if (!manager.submitValue(canonical, loaded, loadReport, options))
        {
            std::cerr << "pf_ZimplPatchCompare: the canonical document could not be loaded again:\n" << loadReport.toText();
            return 2;
        }

        std::shared_ptr<const pf_ProblemDefinition> current = loaded.snapshot;
        pf_ProblemInput_Commit commit;
        for (size_t i = 0; i < updateFiles.size(); ++i)
        {
            const bool last = i + 1 == updateFiles.size();
            pf_ProblemUpdate update;
            pf_ProblemInput_Report updateReport;
            if (!pf_ProblemInput::readUpdateFile(updateFiles[i], update, updateReport))
            {
                if (!last)
                {
                    std::cerr << "pf_ZimplPatchCompare: " << updateFiles[i] << " is not valid:\n" << updateReport.toText();
                    return 2;
                }
                std::cout << "REFUSED read " << quoted(updateReport.toText()) << "\n";
                return 3;
            }
            pf_ProblemInput_Report applyReport;
            if (!manager.applyUpdate(update, commit, applyReport, options))
            {
                if (!last)
                {
                    std::cerr << "pf_ZimplPatchCompare: " << updateFiles[i] << " is refused:\n" << applyReport.toText();
                    return 2;
                }
                std::cout << "REFUSED apply " << quoted(applyReport.toText()) << "\n";
                return 3;
            }
            if (!last) current = commit.snapshot;
        }
        if (!writeFile(beforeOut, current->canonicalDocument.dump(2) + "\n") ||
            !writeFile(afterOut, commit.snapshot->canonicalDocument.dump(2) + "\n"))
        {
            std::cerr << "pf_ZimplPatchCompare: cannot write " << beforeOut << " or " << afterOut << "\n";
            return 2;
        }
        std::cout << "APPLIED revision=" << commit.newRevision << "\n";
        return 0;
    }
}

int main(int argc, char** argv)
{
    const std::string mode = argc > 1 ? argv[1] : "";
    if (mode == "compare" && argc >= 4) return compare(argv[2], std::vector<std::string>(argv + 3, argv + argc));
    if (mode == "apply" && argc >= 7)
        return apply(argv[2], argv[3], argv[4], argv[5], std::vector<std::string>(argv + 6, argv + argc));
    if (mode == "probe" && (argc == 5 || (argc == 6 && std::string(argv[5]) == "full")))
        return probe(argv[2], argv[3], argv[4], argc == 6);
    std::cerr << "usage: pf_ZimplPatchCompare compare <before-units> <after-units>...\n"
              << "       pf_ZimplPatchCompare apply <problem.json> <source-root> <before.json> <after.json> <update.json>...\n"
              << "       pf_ZimplPatchCompare probe <entry.zpl> <before-dir> <after-dir> [full]\n";
    return 2;
}
