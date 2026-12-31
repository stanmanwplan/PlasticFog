//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_ZimplPatch -- see the header.

#include "pf_ZimplPatch.h"

#include "pf_Clock.h"
#include "pf_ZimplModelText.h"
#include "pf_ZimplShm.h"

#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string_view>
#include <unordered_map>

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

namespace pf_ZimplPatch
{
namespace
{
    using pf_ZimplModelText::Analysis;
    using pf_ZimplModelText::Statement;
    using pf_ZimplModelText::TextChange;

    // Zimpl's ConType and VarType values (ratlptypes.h).
    const int kConLhs   = 1;
    const int kConRhs   = 2;
    const int kConRange = 3;
    const int kConEqual = 4;
    const int kVarFixed = 4;

    double msSince(const pf_RawClock::time_point& from)
    {
        return std::chrono::duration<double, std::milli>(pf_RawClock::now() - from).count();
    }

    std::string classWords(unsigned roles)
    {
        std::string out;
        if (roles & pf_ZimplModelText::RoleCost) out += "costs";
        if (roles & pf_ZimplModelText::RoleBound) out += std::string(out.empty() ? "" : "+") + "bounds";
        if (roles & pf_ZimplModelText::RoleSide) out += std::string(out.empty() ? "" : "+") + "sides";
        return out.empty() ? "none" : out;
    }

    // Every file a compile stages, by logical name: the model's sources and its data, staged side by side, so an
    // include may name either.  False when a name is given twice (the compiler refuses such a request).
    bool modelFiles(const pf_ZimplCompileRequest& request, std::map<std::string, std::string>& files)
    {
        files.clear();
        for (const std::vector<pf_ZimplVirtualFile>* list : {&request.sourceFiles, &request.dataFiles})
            for (const pf_ZimplVirtualFile& f : *list)
                if (!files.emplace(f.logicalName, f.bytes).second) return false;
        return true;
    }

    // The same statements, in the same order, from the same files.
    bool sameStatements(const Analysis& a, const Analysis& b)
    {
        if (a.statements.size() != b.statements.size()) return false;
        for (size_t i = 0; i < a.statements.size(); ++i)
        {
            const Statement& x = a.statements[i];
            const Statement& y = b.statements[i];
            if (x.kind != y.kind || x.name != y.name || x.fileName != y.fileName || x.text != y.text) return false;
        }
        return true;
    }

    bool isDataStatement(const std::string& kind)
    {
        return kind == "set" || kind == "param" || kind == "defnumb" || kind == "defstrg" || kind == "defbool" ||
               kind == "defset";
    }

    pf_ZimplBridgeStatement bridgeStatement(const Statement& st)
    {
        pf_ZimplBridgeStatement b;
        b.type     = pf_ZimplModelText::statementType(st.kind);
        b.fileName = st.fileName;
        b.text     = st.text;
        return b;
    }

    std::string firstLine(const std::string& text)
    {
        const size_t start = text.find("***");
        const std::string from = start == std::string::npos ? text : text.substr(start);
        const size_t nl = from.find('\n');
        return nl == std::string::npos ? from : from.substr(0, nl);
    }

    // ----- a private staging directory for one evaluation --------------------------------------------------------
    class Staging
    {
    public:
        bool stage(const pf_ZimplCompileRequest& request, std::string& error)
        {
            std::string root = pf_ZimplAccountRoot();
            std::string why;
            if (!pf_ZimplPrivateDirectory(root, why))
            {
                const char* const tmp = ::getenv("TMPDIR");
                root = pf_ZimplAccountRoot((tmp != NULL && tmp[0] != '\0') ? tmp : "/tmp");
                if (!pf_ZimplPrivateDirectory(root, why))
                {
                    error = "no staging root: " + why;
                    return false;
                }
            }
            std::string pattern = root + "/patch-XXXXXX";
            std::vector<char> buf(pattern.begin(), pattern.end());
            buf.push_back('\0');
            if (::mkdtemp(buf.data()) == NULL)
            {
                error = "could not create a staging directory under " + root + ": " + std::strerror(errno);
                return false;
            }
            m_Path = buf.data();
            for (const std::vector<pf_ZimplVirtualFile>* files : {&request.sourceFiles, &request.dataFiles})
            {
                for (const pf_ZimplVirtualFile& f : *files)
                {
                    const std::string path = m_Path + "/" + f.logicalName;
                    FILE* const fp = ::fopen(path.c_str(), "wb");
                    bool ok = fp != NULL;
                    if (ok && !f.bytes.empty()) ok = ::fwrite(f.bytes.data(), 1, f.bytes.size(), fp) == f.bytes.size();
                    if (fp != NULL && ::fclose(fp) != 0) ok = false;
                    if (!ok)
                    {
                        error = "could not write " + path + ": " + std::strerror(errno);
                        return false;
                    }
                }
            }
            return true;
        }

        const std::string& path() const { return m_Path; }

        ~Staging()
        {
            if (m_Path.empty()) return;
            DIR* const dir = ::opendir(m_Path.c_str());
            if (dir != NULL)
            {
                struct dirent* entry;
                while ((entry = ::readdir(dir)) != NULL)
                {
                    const std::string name = entry->d_name;
                    if (name != "." && name != "..") (void)::unlink((m_Path + "/" + name).c_str());
                }
                (void)::closedir(dir);
            }
            (void)::rmdir(m_Path.c_str());
        }

    private:
        std::string m_Path;
    };

    bool evaluate(const pf_ZimplCompileRequest& request, const std::vector<pf_ZimplBridgeStatement>& firstStage,
                  const std::vector<std::string>& names, const pf_ZimplBridgeDecision& decide,
                  const std::vector<pf_ZimplBridgeStatement>* header, pf_ZimplBridgeEvaluation& out)
    {
        std::lock_guard<std::mutex> guard(pf_ZimplBridge_mutex());
        Staging staging;
        std::string error;
        if (!staging.stage(request, error))
        {
            out = pf_ZimplBridgeEvaluation();
            out.diagnostics = "*** pf_ZimplPatch: " + error + "\n";
            return false;
        }
        pf_ZimplBridgeInput in;
        in.stagingDir    = staging.path();
        in.entryFileName = request.entryFileName;
        in.defines       = request.defines;
        in.conNameForm   = request.conNameFormat;
        in.generateTbl   = request.generateTbl;
        return pf_ZimplBridge_evaluate(in, firstStage, names, decide, header, out);
    }

    // ----- the MPS and name table as lines ----------------------------------------------------------------------
    struct Lines
    {
        explicit Lines(const std::string& text) : m_Text(text)
        {
            size_t at = 0;
            while (at < text.size())
            {
                size_t nl = text.find('\n', at);
                const size_t end = (nl == std::string::npos) ? text.size() : nl + 1;
                m_Starts.push_back(at);
                m_Ends.push_back(end);
                at = end;
            }
        }
        size_t size() const { return m_Starts.size(); }
        std::string_view operator[](size_t i) const
        {
            return std::string_view(m_Text).substr(m_Starts[i], m_Ends[i] - m_Starts[i]);
        }

    private:
        const std::string&  m_Text;
        std::vector<size_t> m_Starts;
        std::vector<size_t> m_Ends;
    };

    std::string trimRight(std::string_view s)
    {
        size_t n = s.size();
        while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\n' || s[n - 1] == '\r')) --n;
        return std::string(s.substr(0, n));
    }

    // ratmpswrite.c write_data, both forms.
    std::string dataLine(char i1, char i2, const std::string& name1, const std::string& name2, const double* value)
    {
        char buf[160];
        if (value != NULL)
            std::snprintf(buf, sizeof(buf), " %c%c %-8.8s  %-8.8s  %12g\n", std::toupper(i1), std::toupper(i2),
                          name1.c_str(), name2.c_str(), *value);
        else
            std::snprintf(buf, sizeof(buf), " %c%c %-8.8s  %-8.8s\n", std::toupper(i1), std::toupper(i2), name1.c_str(),
                          name2.c_str());
        return buf;
    }

    // A data line's fields (ratmpswrite.c's columns): indicators at 1-2, the first name at 4-11, the second at 14-21.
    std::string field1(std::string_view line) { return line.size() > 4 ? trimRight(line.substr(4, 8)) : std::string(); }
    std::string field2(std::string_view line) { return line.size() > 14 ? trimRight(line.substr(14, 8)) : std::string(); }

    struct TblEntry
    {
        size_t      line = 0;
        std::string shortName;
        size_t      prefixLength = 0;   ///< through the closing quote of the full name
        std::string value;              ///< what follows the full name, without its tab and newline
    };

    // The name table (ratlpstore.c lps_transtable): "<head>\t<v|c|o> <number>\t<short>\t\"<full>\"[\t<value>]".
    bool parseTblLine(std::string_view line, char& kind, std::string& full, TblEntry& e)
    {
        const size_t t1 = line.find('\t');
        if (t1 == std::string_view::npos || t1 + 1 >= line.size()) return false;
        kind = line[t1 + 1];
        const size_t t2 = line.find('\t', t1 + 1);
        if (t2 == std::string_view::npos) return false;
        const size_t t3 = line.find('\t', t2 + 1);
        if (t3 == std::string_view::npos || t3 + 1 >= line.size() || line[t3 + 1] != '"') return false;
        const size_t close = line.rfind('"');
        if (close == std::string_view::npos || close <= t3 + 1) return false;
        e.shortName    = trimRight(line.substr(t2 + 1, t3 - t2 - 1));
        full           = std::string(line.substr(t3 + 2, close - t3 - 2));
        e.prefixLength = close + 1;
        std::string_view rest = line.substr(close + 1);
        if (!rest.empty() && rest[0] == '\t') e.value = trimRight(rest.substr(1));
        return true;
    }

    // A row of the statement `name` in the model's name form (conname.c): "<name>_<n>" by default, "<name>_" or
    // "<name>_;<locals>" in the full form.
    bool rowOfStatement(const std::string& row, const std::string& name, bool fullNames)
    {
        if (row.size() <= name.size() || row.compare(0, name.size(), name) != 0 || row[name.size()] != '_') return false;
        const size_t rest = name.size() + 1;
        if (fullNames) return row.size() == rest || row[rest] == ';';
        if (row.size() == rest) return false;
        for (size_t i = rest; i < row.size(); ++i)
            if (!std::isdigit(static_cast<unsigned char>(row[i]))) return false;
        return true;
    }
}

std::vector<std::string> digestNames(const pf_ZimplCompileRequest& request)
{
    std::map<std::string, std::string> files;
    if (!modelFiles(request, files)) return std::vector<std::string>();
    const Analysis a = pf_ZimplModelText::analyze(request.entryFileName, files);
    std::vector<std::string> names;
    if (!a.ok || !a.refusal.empty()) return names;
    names.insert(names.end(), a.parameters.begin(), a.parameters.end());
    names.insert(names.end(), a.sets.begin(), a.sets.end());
    return names;
}

Splice splice(const std::string& mps, const std::string& tbl, const pf_ZimplBridgeEvaluation& values, unsigned roles,
              const std::vector<std::string>& rowStatements, bool fullNames, const std::string* header)
{
    Splice sp;
    auto refuse = [&](const std::string& why) {
        sp.ok = false;
        sp.reason = why;
        return sp;
    };
    const bool costs  = (roles & pf_ZimplModelText::RoleCost) != 0;
    const bool bounds = (roles & pf_ZimplModelText::RoleBound) != 0;
    const bool sides  = (roles & pf_ZimplModelText::RoleSide) != 0;

    // ----- the name table --------------------------------------------------------------------------------------
    const Lines tl(tbl);
    std::unordered_map<std::string, TblEntry> vars, cons;
    std::vector<std::string> conOrder;
    std::unordered_map<std::string, std::string> conFull;   // short -> full
    for (size_t i = 0; i < tl.size(); ++i)
    {
        char kind = 0;
        std::string full;
        TblEntry e;
        if (!parseTblLine(tl[i], kind, full, e)) return refuse("a name-table line it cannot read");
        e.line = i;
        if (kind == 'v') vars[full] = e;
        else if (kind == 'c')
        {
            conOrder.push_back(e.shortName);
            conFull[e.shortName] = full;
            cons[full] = e;
        }
    }

    // ----- the MPS's sections ----------------------------------------------------------------------------------
    const Lines ml(mps);
    size_t nameAt = ml.size(), rowsAt = ml.size(), colsAt = ml.size(), rhsAt = ml.size(), rngAt = ml.size(),
           bndAt = ml.size(), sosAt = ml.size(), endAt = ml.size();
    for (size_t i = 0; i < ml.size(); ++i)
    {
        const std::string_view l = ml[i];
        if (l.empty() || !std::isupper(static_cast<unsigned char>(l[0]))) continue;
        const std::string w = trimRight(l.substr(0, l.find_first_of(" \n")));
        if (w == "NAME" && nameAt == ml.size()) nameAt = i;
        else if (w == "ROWS") rowsAt = i;
        else if (w == "COLUMNS") colsAt = i;
        else if (w == "RHS") rhsAt = i;
        else if (w == "RANGES") rngAt = i;
        else if (w == "BOUNDS") bndAt = i;
        else if (w == "SOS") sosAt = i;
        else if (w == "ENDATA") endAt = i;
    }
    if (nameAt >= rowsAt || rowsAt >= colsAt || colsAt >= rhsAt || rhsAt >= bndAt || bndAt > endAt || endAt == ml.size())
        return refuse("an MPS whose sections it cannot find");
    const size_t rhsEnd = (rngAt < bndAt) ? rngAt : bndAt;
    const size_t bndEnd = (sosAt < endAt) ? sosAt : endAt;

    std::unordered_map<std::string, char> rowType;           // short -> E, G, L
    for (size_t i = rowsAt + 2; i < colsAt; ++i) rowType[field1(ml[i])] = ml[i].size() > 1 ? ml[i][1] : '?';

    struct Block
    {
        size_t first = 0, last = 0;
        bool   objective = false, entries = false;
    };
    std::unordered_map<std::string, Block> blocks;           // var short -> its COLUMNS lines
    for (size_t i = colsAt + 1; i < rhsAt; ++i)
    {
        const std::string_view l = ml[i];
        if (l.size() > 21 && l.compare(14, 8, "'MARKER'") == 0) continue;
        const std::string v = field1(l);
        auto it = blocks.find(v);
        if (it == blocks.end())
        {
            Block b;
            b.first = b.last = i;
            b.objective = field2(l) == "OBJECTIV";
            b.entries = !b.objective;
            blocks[v] = b;
        }
        else
        {
            if (it->second.last + 1 != i) return refuse("a column whose entries are not together");
            it->second.last = i;
            it->second.entries = true;
        }
    }
    std::unordered_map<std::string, size_t> rhsLine, rngLine;   // con short -> line
    for (size_t i = rhsAt + 1; i < rhsEnd; ++i) rhsLine[field2(ml[i])] = i;
    if (rngAt < bndAt)
        for (size_t i = rngAt + 1; i < bndAt; ++i) rngLine[field2(ml[i])] = i;
    std::unordered_map<std::string, std::pair<size_t, size_t>> bndGroup;   // var short -> [first, last]
    for (size_t i = bndAt + 1; i < bndEnd; ++i)
    {
        const std::string v = field2(ml[i]);
        auto it = bndGroup.find(v);
        if (it == bndGroup.end()) bndGroup[v] = std::make_pair(i, i);
        else if (it->second.second + 1 == i) it->second.second = i;
        else return refuse("a column whose bounds are not together");
    }

    std::map<size_t, std::string> replaceMps, insertMps, replaceTbl;   // line -> text ("" removes)
    std::set<std::string> touchedColumns, touchedRows;

    // ----- columns: costs and bounds ----------------------------------------------------------------------------
    if (costs || bounds)
    {
        std::set<std::string> seen;
        for (const pf_ZimplBridgeColumn& c : values.columns)
        {
            seen.insert(c.name);
            auto vt = vars.find(c.name);
            if (vt == vars.end())
            {
                if (costs && !c.cost.zero) return refuse("column " + c.name + " would enter the model with a cost");
                if (bounds && c.varType == kVarFixed) return refuse("column " + c.name + " would enter the name table fixed");
                continue;
            }
            const std::string& s = vt->second.shortName;
            auto bt = blocks.find(s);
            const bool held_objective = bt != blocks.end() && bt->second.objective;
            const bool entries = bt != blocks.end() && bt->second.entries;
            bool costVisible = held_objective;
            if (costs)
            {
                costVisible = !c.cost.zero;
                if (!c.cost.zero)
                {
                    const std::string line = dataLine(' ', ' ', s, "OBJECTIV", &c.cost.value);
                    if (held_objective)
                    {
                        if (ml[bt->second.first] != line)
                        {
                            replaceMps[bt->second.first] = line;
                            touchedColumns.insert(c.name);
                        }
                    }
                    else if (entries)
                    {
                        insertMps[bt->second.first] = line;
                        touchedColumns.insert(c.name);
                    }
                    else
                        return refuse("column " + c.name + " would gain a cost as its only entry");
                }
                else if (held_objective)
                {
                    if (!entries) return refuse("column " + c.name + " would lose its cost, its only entry");
                    replaceMps[bt->second.first] = "";
                    touchedColumns.insert(c.name);
                }
            }
            if (bounds)
            {
                auto gt = bndGroup.find(s);
                if (gt != bndGroup.end())
                {
                    std::string text;
                    if (c.varType == kVarFixed)
                        text = dataLine('F', 'X', "BOUND", s, &c.lower.value);
                    else
                    {
                        const bool lower = c.varType == 1 || c.varType == 3;   // VAR_LOWER, VAR_BOXED
                        const bool upper = c.varType == 2 || c.varType == 3;   // VAR_UPPER, VAR_BOXED
                        text = lower ? dataLine('L', 'O', "BOUND", s, &c.lower.value) : dataLine('M', 'I', "BOUND", s, NULL);
                        text += upper ? dataLine('U', 'P', "BOUND", s, &c.upper.value) : dataLine('P', 'L', "BOUND", s, NULL);
                    }
                    std::string held;
                    for (size_t i = gt->second.first; i <= gt->second.second; ++i) held += std::string(ml[i]);
                    if (held != text)
                    {
                        replaceMps[gt->second.first] = text;
                        for (size_t i = gt->second.first + 1; i <= gt->second.second; ++i) replaceMps[i] = "";
                        touchedColumns.insert(c.name);
                    }
                }
                else if (entries || costVisible)
                    return refuse("column " + c.name + " has entries but no bounds in the held model");
                // the name table: an FX column (equal bounds) carries its value (%.16e of its lower bound)
                const TblEntry& e = vt->second;
                const std::string prefix = std::string(tl[e.line].substr(0, e.prefixLength));
                std::string line;
                if (c.varType == kVarFixed)
                {
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "\t%.16e\n", c.lower.value);
                    line = prefix + buf;
                }
                else
                {
                    if (!e.value.empty() && !entries && !costVisible)
                        return refuse("column " + c.name + " would leave the name table");
                    line = prefix + "\n";
                }
                if (std::string(tl[e.line]) != line)
                {
                    replaceTbl[e.line] = line;
                    touchedColumns.insert(c.name);
                }
            }
        }
        if (costs)
        {
            // every held cost must belong to a column the evaluation holds
            for (const auto& v : vars)
            {
                auto bt = blocks.find(v.second.shortName);
                if (bt != blocks.end() && bt->second.objective && seen.count(v.first) == 0)
                    return refuse("column " + v.first + " holds a cost the revision's objective does not reach");
            }
        }
    }

    // ----- rows: the sides of the constraints the evaluation ran ---------------------------------------------------
    std::unordered_map<std::string, std::string> newRhs;   // con short -> its RHS line, "" for none
    if (sides)
    {
        std::map<std::string, size_t> derivedCount, heldCount;
        for (const pf_ZimplBridgeRow& r : values.rows)
        {
            auto ct = cons.find(r.name);
            if (ct == cons.end()) return refuse("row " + r.name + " would enter the model");
            if (r.special) return refuse("row " + r.name + " is not linear");
            const std::string& s = ct->second.shortName;
            char letter = 0;
            if (r.conType == kConEqual || r.conType == kConRange) letter = 'E';
            else if (r.conType == kConLhs) letter = 'G';
            else if (r.conType == kConRhs) letter = 'L';
            else return refuse("row " + r.name + " has no side");
            auto rt = rowType.find(s);
            if (r.size > 0 ? (rt == rowType.end() || rt->second != letter) : rt != rowType.end())
                return refuse("row " + r.name + " would change its type");
            if ((r.conType == kConRange) != (rngLine.count(s) != 0)) return refuse("row " + r.name + " would change its range");
            char scale[64];
            std::snprintf(scale, sizeof(scale), "%.16e", r.scale.value);
            if (ct->second.value != scale) return refuse("row " + r.name + " would change its scale");
            const pf_ZimplBridgeNumber& side = (r.conType == kConEqual || r.conType == kConRhs) ? r.rhs : r.lhs;
            const std::string line = side.zero ? std::string() : dataLine(' ', ' ', "RHS", s, &side.value);
            newRhs[s] = line;
            auto ht = rhsLine.find(s);
            if ((ht == rhsLine.end() ? std::string() : std::string(ml[ht->second])) != line) touchedRows.insert(r.name);
            if (r.conType == kConRange)
            {
                if (r.range.zero) return refuse("row " + r.name + " would have an empty range");
                const std::string rl = dataLine(' ', ' ', "RNG", s, &r.range.value);
                const size_t at = rngLine[s];
                if (std::string(ml[at]) != rl)
                {
                    replaceMps[at] = rl;
                    touchedRows.insert(r.name);
                }
            }
            for (const std::string& st : rowStatements)
                if (rowOfStatement(r.name, st, fullNames)) ++derivedCount[st];
        }
        // the evaluation's rows are exactly the held rows of the constraints it ran
        for (const auto& c : cons)
            for (const std::string& st : rowStatements)
                if (rowOfStatement(c.first, st, fullNames)) ++heldCount[st];
        for (const std::string& st : rowStatements)
            if (derivedCount[st] != heldCount[st])
                return refuse("constraint " + st + " would hold " + std::to_string(derivedCount[st]) + " rows where the model holds " +
                              std::to_string(heldCount[st]));
    }

    // ----- the patched texts --------------------------------------------------------------------------------------
    std::string out;
    out.reserve(mps.size() + 4096);
    if (header != NULL)
        out += *header;
    else
        for (size_t i = 0; i < nameAt; ++i) out += std::string(ml[i]);
    for (size_t i = nameAt; i < ml.size(); ++i)
    {
        // where the sides are written, the held RHS lines are not copied: the section is written whole after its header
        if (sides && i > rhsAt && i < rhsEnd) continue;
        auto ins = insertMps.find(i);
        if (ins != insertMps.end()) out += ins->second;
        auto rep = replaceMps.find(i);
        if (rep != replaceMps.end()) out += rep->second;
        else out += std::string(ml[i]);
        if (sides && i == rhsAt)
        {
            // the RHS section in the writer's order, every row's line where it writes one: a section that held no
            // line takes its first lines here, right after its header, where the writer prints them
            for (const std::string& s : conOrder)
            {
                auto nt = newRhs.find(s);
                if (nt != newRhs.end()) out += nt->second;
                else
                {
                    auto ht = rhsLine.find(s);
                    if (ht != rhsLine.end()) out += std::string(ml[ht->second]);
                }
            }
        }
    }
    std::string outTbl;
    if (replaceTbl.empty())
        outTbl = tbl;
    else
    {
        outTbl.reserve(tbl.size() + 1024);
        for (size_t i = 0; i < tl.size(); ++i)
        {
            auto rep = replaceTbl.find(i);
            outTbl += rep != replaceTbl.end() ? rep->second : std::string(tl[i]);
        }
    }
    sp.ok      = true;
    sp.mps     = std::move(out);
    sp.tbl     = std::move(outTbl);
    sp.columns = touchedColumns.size();
    sp.rows    = touchedRows.size();
    return sp;
}

Result patch(const Held& held, const pf_ZimplCompileRequest& next)
{
    const pf_RawClock::time_point t0 = pf_RawClock::now();
    Result r;
    auto recompile = [&](const std::string& changeClass, const std::string& why) {
        r.outcome     = Outcome::Recompile;
        r.changeClass = changeClass;
        r.reason      = why;
        r.mps.clear();
        r.tbl.clear();
        r.totalMs = msSince(t0);
        return r;
    };

    // ----- what is not data ---------------------------------------------------------------------------------------
    if (held.mps.empty() || held.tbl.empty()) return recompile("structure", "the node holds no model to patch");
    if (next.entryFileName != held.request.entryFileName) return recompile("structure", "the entry file differs");
    if (next.defines != held.request.defines) return recompile("structure", "a define changed");
    if (next.conNameFormat != held.request.conNameFormat || next.generateTbl != held.request.generateTbl ||
        next.storageMode != held.request.storageMode)
        return recompile("structure", "the compile options differ");
    if (!next.generateTbl) return recompile("structure", "the compile writes no name table to patch by");
    if (next.storageMode != pf_ZimplStorageMode::MemoryOnly)
        return recompile("structure", "a compile that keeps its staging directory is compiled");
    std::map<std::string, std::string> filesBefore, filesAfter;
    if (!modelFiles(held.request, filesBefore) || !modelFiles(next, filesAfter))
        return recompile("structure", "a file name is given twice");
    if (filesBefore == filesAfter)
    {
        r.outcome       = Outcome::Unchanged;
        r.changeClass   = "none";
        r.reason        = "the revision's sources and data are the held model's";
        r.mps           = held.mps;
        r.tbl           = held.tbl;
        r.symbolDigests = held.symbolDigests;
        r.totalMs       = msSince(t0);
        return r;
    }

    // ----- the text, before any value -----------------------------------------------------------------------------
    // A data file no statement reads, or reads the same values from, changes nothing: the values are compared below.
    const Analysis after = pf_ZimplModelText::analyze(next.entryFileName, filesAfter);
    if (!after.ok) return recompile("structure", after.error);
    if (!after.refusal.empty()) return recompile("structure", after.refusal);
    const Analysis before = pf_ZimplModelText::analyze(held.request.entryFileName, filesBefore);
    if (!before.ok) return recompile("structure", "the held model's text: " + before.error);
    const bool textSame = sameStatements(before, after);
    TextChange text;
    if (!textSame)
    {
        text = pf_ZimplModelText::compare(before, after);
        if (!text.structural.empty()) return recompile("structure", text.structural);
    }
    std::vector<std::string> names(after.parameters.begin(), after.parameters.end());
    names.insert(names.end(), after.sets.begin(), after.sets.end());

    // ----- the held revision's values -----------------------------------------------------------------------------
    std::map<std::string, std::string> heldDigests = held.symbolDigests;
    bool known = true;
    for (const std::string& n : names)
        if (heldDigests.count(n) == 0) known = false;
    if (!known)
    {
        std::vector<pf_ZimplBridgeStatement> heldData;
        for (const Statement& st : before.statements)
            if (isDataStatement(st.kind)) heldData.push_back(bridgeStatement(st));
        pf_ZimplBridgeEvaluation ev;
        if (!evaluate(held.request, heldData, names, pf_ZimplBridgeDecision(), NULL, ev))
            return recompile("unknown", "the held revision's values could not be read: " + firstLine(ev.diagnostics));
        heldDigests = ev.symbolDigests;
        r.evaluateMs += ev.totalMs;
    }

    // ----- the revision's values, and the statements a value change reaches ---------------------------------------
    std::vector<pf_ZimplBridgeStatement> dataStage;
    for (const Statement& st : after.statements)
        if (isDataStatement(st.kind)) dataStage.push_back(bridgeStatement(st));

    unsigned roles = text.roles;
    std::string structural;
    std::vector<std::string> changed;
    std::vector<std::string> rowStatements;
    const pf_ZimplBridgeDecision decide = [&](const std::map<std::string, std::string>& digests,
                                              std::vector<pf_ZimplBridgeStatement>& second) -> bool {
        for (const std::string& n : names)
        {
            auto a = digests.find(n);
            auto b = heldDigests.find(n);
            if (a == digests.end() || b == heldDigests.end() || a->second != b->second) changed.push_back(n);
        }
        std::set<size_t> pick = text.statements;
        for (const std::string& n : changed)
        {
            auto rt = after.roles.find(n);
            const unsigned rr = rt == after.roles.end() ? 0u : rt->second;
            if ((rr & ~pf_ZimplModelText::kValueRoles) != 0)
            {
                structural = n + " changed and is read at a " +
                             pf_ZimplModelText::roleWords(rr & ~pf_ZimplModelText::kValueRoles) + " position";
                return false;
            }
            roles |= rr;
            auto rd = after.readers.find(n);
            if (rd != after.readers.end()) pick.insert(rd->second.begin(), rd->second.end());
        }
        if (roles == 0) return false;
        for (size_t i = 0; i < after.statements.size(); ++i)
        {
            const std::string& k = after.statements[i].kind;
            if ((roles & pf_ZimplModelText::RoleCost) && (k == "minimize" || k == "maximize")) pick.insert(i);
        }
        std::set<std::string> varsNeeded;
        for (size_t i : pick) varsNeeded.insert(after.statements[i].varsRead.begin(), after.statements[i].varsRead.end());
        for (size_t i = 0; i < after.statements.size(); ++i)
        {
            const Statement& st = after.statements[i];
            if (st.kind == "var" && (varsNeeded.count(st.name) || pick.count(i))) second.push_back(bridgeStatement(st));
        }
        for (size_t i : pick)
        {
            const Statement& st = after.statements[i];
            if (st.kind == "var") continue;
            second.push_back(bridgeStatement(st));
            if (st.kind == "subto") rowStatements.push_back(st.name);
        }
        return true;
    };

    std::vector<pf_ZimplBridgeStatement> headerStatements;
    if (!textSame)
        for (const Statement& st : after.statements) headerStatements.push_back(bridgeStatement(st));

    pf_ZimplBridgeEvaluation ev;
    const bool evaluated = evaluate(next, dataStage, names, decide, textSame ? NULL : &headerStatements, ev);
    r.evaluateMs += ev.totalMs;
    r.diagnostics   = ev.diagnostics;
    r.symbolDigests = ev.symbolDigests;
    if (!structural.empty()) return recompile("structure", structural);
    if (!evaluated) return recompile("unknown", "the revision's values could not be read: " + firstLine(ev.diagnostics));
    if (ev.special) return recompile("structure", "the model holds a nonlinear objective term or an SOS");

    if (roles == 0 && textSame)
    {
        r.outcome     = Outcome::Unchanged;
        r.changeClass = "none";
        r.reason      = "no value the model reads changed";
        r.mps         = held.mps;
        r.tbl         = held.tbl;
        r.totalMs     = msSince(t0);
        return r;
    }

    const pf_RawClock::time_point ts = pf_RawClock::now();
    const Splice sp = splice(held.mps, held.tbl, ev, roles, rowStatements,
                             next.conNameFormat == pf_ZimplConNameForm::Full, textSame ? NULL : &ev.programText);
    r.spliceMs = msSince(ts);
    if (!sp.ok) return recompile(classWords(roles), "the patch cannot place it: " + sp.reason);

    r.outcome     = (sp.mps == held.mps && sp.tbl == held.tbl) ? Outcome::Unchanged : Outcome::Patched;
    r.changeClass = classWords(roles);
    std::string what;
    for (size_t i = 0; i < changed.size() && i < 6; ++i) what += (i ? "," : "") + changed[i];
    if (changed.size() > 6) what += ",...";
    if (!text.statements.empty()) what += std::string(what.empty() ? "" : ",") + "numbers in the model's text";
    r.reason  = what.empty() ? std::string("the model's text") : what;
    r.mps     = sp.mps;
    r.tbl     = sp.tbl;
    r.columns = sp.columns;
    r.rows    = sp.rows;
    r.totalMs = msSince(t0);
    return r;
}
}
