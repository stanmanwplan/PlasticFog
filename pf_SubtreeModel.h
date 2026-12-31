//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_SubtreeModel.h -- MODEL GATHERING, behind
// pf.oracle.subtree_model=copy|gather (default gather; `copy` is the LOCAL copies,
// byte for byte). The key is read
// ONCE per process into a function-local static; under `copy` no code path
// below is entered and no record below is written.
//
// THE PROBLEM IT ANSWERS. A coordinator's fused
// LP is its own rows plus each child block's LOCAL copy -- the document's
// stand-in for the child's subtree. A leaf's copy is true (the leaf compiles
// exactly those rows); a mid's is whatever the writer put there: in f4 seven
// implied rows (a relaxation: two WRONG RESULTS), in f5 the child's
// whole subtree (true). Without the gather a coordinator is placed over mids
// only when each child CONFIRMS its slice. The gather instead: each
// mid ships its ASSEMBLED model -- its own rows composed with its children's
// models, recursively from the leaves -- to its parent once per submission,
// and the parent's fused LP uses the gathered model in place of the copy. The
// fused LP of a node is then the true LP of its subtree whatever the document's
// copies say; confirmation (PF_ORACLE_CONFIRM) becomes a CHECK.
//
// THE FORM a gathered model takes is the form a local copy takes: rows with
// bounds over NAMED columns with bounds (and the objective coefficients the
// child's compiled model carries -- zero on every column but the root's in
// every PlasticFog document, since a master prices a column's cost over its
// own column space; recorded, not used by the parent, whose fused LP keeps
// its own objective and 0 on a child's private column). Rows and columns in
// canonical order: the child's core rows, then each block's rows in canonical
// block order; the child's columns in its compiled order, then each gathered
// grandchild's private columns as they were appended. A row's name is the
// child's own (the parent's copy names the same row differently; the
// comparison below is by content).
//
// THE CHANNEL is the existing price channel: the parent sends a REDUCED_COSTS
// request carrying the cmd_SOLVE option pf.oracle.gather=1 (and the depth), the
// child answers a SUBPROB_SOLUTION whose costs carry the model's TEXT in
// chunks (one `variable` per chunk: fullName = the chunk, id = its ordinal,
// realValue = the chunk count) and whose token is `model;rows=..;cols=..;nnz=..;
// bytes=..;level=..`. No IDL change, no new topic. A mid asked for its model
// first asks ITS mid children for theirs (the same request, depth + 1), so the
// gathering recurses to the leaves; a child that does not answer within
// pf.hosting.model_wait_s seconds (pf_Config.h, default 900) is named oracle.model_missing and the node
// is not placed (the placement rule: placed when every child's model is gathered
// or a true leaf copy).
//
// THE TEXT FORM (tab-separated fields, one record per line; numbers %.17g):
//   M <node> <level> <rows> <cols> <nnz>
//   C <name> <lb> <ub> <obj> [I]             one per column, in order (the field I marks an integer column, written
//                                            only under the integer oracle; absent = continuous)
//   R <name> <lb> <ub> <k> <j>:<a> ...       one per row, in order; j indexes the C records
//
// gather_vs_copy: on f5 the writer's whole-subtree copy
// and the gathered model are two routes to the same model and must agree to
// 1e-12 in every coefficient and bound; pf_CompareModels() matches rows by
// their column-name signature (names, not row names) and reports rows matched,
// missing, extra and the largest difference. On f4 the copy is a relaxation
// and the comparison records how much of the true model it lacks.
//---------------------------------------------------------------------------

#ifndef PF_SUBTREE_MODEL_H
#define PF_SUBTREE_MODEL_H

#include "pf_Oracle.h"   // the keys and the rules this header's readers stand on
#include "pf_Config.h"   // pf.hosting.model_wait_s, pf.hosting.gather_chunk_bytes

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "pf_Globals.h"   // pfVar_ns::var / vars: the chunk carrier

enum class pf_SubtreeModelMode { Copy, Gather, Unknown };

/** The key pf.oracle.subtree_model (pf_Oracle.h), default gather -- where something reads the gathered models (a placed
 *  master, or the window's gathered bound); else `copy`. */
inline pf_SubtreeModelMode pf_SubtreeModelModeValue()
{
    return pf_OracleSubtreeGather() ? pf_SubtreeModelMode::Gather : pf_SubtreeModelMode::Copy;
}

inline bool pf_SubtreeGatherEnabled() { return pf_SubtreeModelModeValue() == pf_SubtreeModelMode::Gather; }

inline const char* pf_SubtreeModelName()
{
    switch (pf_SubtreeModelModeValue())
    {
    case pf_SubtreeModelMode::Gather:  return "gather";
    case pf_SubtreeModelMode::Unknown: return "unknown";
    default:                              return "copy";
    }
}

inline std::string pf_SubtreeModelRaw() { return pf_Config::instance().get("pf.oracle.subtree_model"); }

/** How long a parent waits for a child's model before its first campaign: the key pf.hosting.model_wait_s
 *  (pf_Config.h, default 900). Each level adopts its module only after its own model is compiled (190 to 256 s for a
 *  4,096-device feeder, 394 to 402 s for an 8,192-device one), so the wait must outlast the level below. */
inline long pf_ModelWaitS()
{
    return pf_ModelWaitSeconds();
}


/** The cmd_SOLVE options of a GATHER request (the carrier the CONFIRM request uses). */
inline const char* const PF_ORACLE_GATHER_OPTION = "pf.oracle.gather";
inline const char* const PF_ORACLE_GATHER_DEPTH_OPTION = "pf.oracle.gather_depth";
/** The reply token's first word when the costs carry a model. */
inline const char* const PF_ORACLE_MODEL_TOKEN = "model";
/** The chunk size of the model's text on the wire (one `variable` per chunk): the key pf.hosting.gather_chunk_bytes
 *  (pf_Config.h, default 2097152). At 65,536 bytes a 15 MB model is 227 chunks behind a response writer that keeps
 *  the last sixteen; at 2 MB it is eight. */
inline std::size_t pf_OracleModelChunk()
{
    return pf_GatherChunkBytes();
}

/** A gathered (or locally assembled) model: rows with bounds over named columns with bounds. */
struct pf_GatheredModel
{
    unsigned long long node = 0ULL;   // the service that assembled it
    int level = 0;                    // mid levels inside it: 1 = a mid over leaves, 2 = a mid over such mids, ...
    std::vector<std::string> colNames;
    std::vector<double> colLB, colUB, colObj;
    std::vector<char> colInt;         // parallel to colNames, 1 = integer; empty = no marks
    std::vector<std::string> rowNames;
    std::vector<double> rowLB, rowUB;
    std::vector<std::vector<std::pair<int, double> > > rows;   // per row: (column index, coefficient)
    // records
    unsigned long bytes = 0UL;        // the text form's length
    double assemblyMs = 0.0;          // the child's own assembly (its records, carried in the token)
    double roundTripMs = 0.0;         // request to reply at the parent
    double parseMs = 0.0;             // the parent's receipt (chunks to model)
    unsigned long childrenGathered = 0UL;
    unsigned long revision = 0UL;     // PF_MODEL_REVISION: the child's revision as shipped; 0 = not stamped

    unsigned long nnz() const
    {
        unsigned long n = 0UL;
        for (std::size_t r = 0U; r < rows.size(); r++) n += static_cast<unsigned long>(rows[r].size());
        return n;
    }
    void clear() { *this = pf_GatheredModel(); }

    static void putNumber(std::string& out, double v)
    {
        char buf[48];
        std::snprintf(buf, sizeof(buf), "%.17g", v);
        out += buf;
    }

    std::string serialize() const
    {
        std::string out;
        out.reserve(64U + colNames.size() * 48U + nnz() * 28U);
        out += "M\t"; out += std::to_string(node); out += '\t'; out += std::to_string(level); out += '\t';
        out += std::to_string(rows.size()); out += '\t'; out += std::to_string(colNames.size()); out += '\t';
        out += std::to_string(nnz()); out += '\n';
        for (std::size_t j = 0U; j < colNames.size(); j++)
        {
            out += "C\t"; out += colNames[j]; out += '\t';
            putNumber(out, colLB[j]); out += '\t'; putNumber(out, colUB[j]); out += '\t';
            putNumber(out, (j < colObj.size()) ? colObj[j] : 0.0);
            if (j < colInt.size() && colInt[j] != 0) out += "\tI";
            out += '\n';
        }
        for (std::size_t r = 0U; r < rows.size(); r++)
        {
            out += "R\t"; out += (r < rowNames.size()) ? rowNames[r] : std::to_string(r); out += '\t';
            putNumber(out, rowLB[r]); out += '\t'; putNumber(out, rowUB[r]); out += '\t';
            out += std::to_string(rows[r].size());
            for (std::size_t k = 0U; k < rows[r].size(); k++)
            {
                out += '\t'; out += std::to_string(rows[r][k].first); out += ':'; putNumber(out, rows[r][k].second);
            }
            out += '\n';
        }
        return out;
    }

    /** One numeric field of the text: the whole field converts, and to a number (an infinity is one; a NaN is not). */
    static bool number(const std::string& field, double& value)
    {
        if (field.empty()) return false;
        char* end = nullptr;
        value = std::strtod(field.c_str(), &end);
        return end != nullptr && *end == '\0' && !std::isnan(value);
    }

    /** The text form back into a model; false (and why) on a malformed text. */
    bool parse(const std::string& text, std::string& why)
    {
        clear();
        std::size_t pos = 0U;
        unsigned long declRows = 0UL, declCols = 0UL, declNnz = 0UL;
        bool header = false;
        while (pos < text.size())
        {
            std::size_t eol = text.find('\n', pos);
            if (eol == std::string::npos) eol = text.size();
            const std::string line = text.substr(pos, eol - pos);
            pos = eol + 1U;
            if (line.empty()) continue;
            std::vector<std::string> f;
            std::size_t a = 0U;
            while (true)
            {
                const std::size_t t = line.find('\t', a);
                f.push_back(line.substr(a, (t == std::string::npos) ? std::string::npos : t - a));
                if (t == std::string::npos) break;
                a = t + 1U;
            }
            if (f[0] == "M" && f.size() >= 6U)
            {
                node = std::strtoull(f[1].c_str(), nullptr, 10);
                level = std::atoi(f[2].c_str());
                declRows = std::strtoul(f[3].c_str(), nullptr, 10);
                declCols = std::strtoul(f[4].c_str(), nullptr, 10);
                declNnz = std::strtoul(f[5].c_str(), nullptr, 10);
                header = true;
            }
            else if (f[0] == "C" && f.size() >= 5U)
            {
                double lb = 0.0, ub = 0.0, obj = 0.0;
                if (!number(f[2], lb) || !number(f[3], ub) || !number(f[4], obj)) { why = "column field is not a number"; return false; }
                colNames.push_back(f[1]);
                colLB.push_back(lb);
                colUB.push_back(ub);
                colObj.push_back(obj);
                colInt.push_back((f.size() >= 6U && f[5] == "I") ? 1 : 0);
            }
            else if (f[0] == "R" && f.size() >= 5U)
            {
                double lb = 0.0, ub = 0.0;
                if (!number(f[2], lb) || !number(f[3], ub)) { why = "row field is not a number"; return false; }
                rowNames.push_back(f[1]);
                rowLB.push_back(lb);
                rowUB.push_back(ub);
                const unsigned long k = std::strtoul(f[4].c_str(), nullptr, 10);
                std::vector<std::pair<int, double> > row;
                row.reserve(k);
                for (std::size_t i = 5U; i < f.size(); i++)
                {
                    const std::size_t colon = f[i].find(':');
                    if (colon == std::string::npos) { why = "malformed nonzero"; return false; }
                    const int j = std::atoi(f[i].substr(0, colon).c_str());
                    double coefficient = 0.0;
                    if (!number(f[i].substr(colon + 1U), coefficient)) { why = "coefficient is not a number"; return false; }
                    row.push_back(std::make_pair(j, coefficient));
                }
                if (row.size() != k) { why = "nonzero count"; return false; }
                rows.push_back(row);
            }
            else { why = "unknown record " + f[0]; return false; }
        }
        if (!header) { why = "no header"; return false; }
        if (rows.size() != declRows || colNames.size() != declCols || nnz() != declNnz)
        {
            why = "header disagrees with the records"; return false;
        }
        for (std::size_t r = 0U; r < rows.size(); r++)
            for (std::size_t k = 0U; k < rows[r].size(); k++)
                if (rows[r][k].first < 0 || static_cast<std::size_t>(rows[r][k].first) >= colNames.size())
                { why = "column index out of range"; return false; }
        bytes = static_cast<unsigned long>(text.size());
        return true;
    }
};

/** The model's text into reply variables (one chunk each: fullName = the chunk, id = ordinal, realValue = count). */
inline void pf_ModelToChunks(const std::string& text, pfVar_ns::vars& out)
{
    out.varValues.clear();
    const std::size_t chunk = pf_OracleModelChunk();
    const std::size_t n = (text.size() + chunk - 1U) / chunk;
    for (std::size_t c = 0U; c < n; c++)
    {
        pfVar_ns::var v;
        v.id = static_cast<unsigned long long>(c);
        v.fullName = text.substr(c * chunk, chunk);
        v.type = pfVar_ns::varType::REAL;
        v.value.realValue = static_cast<long double>(n);
        out.varValues.push_back(v);
    }
}

/** The chunks back into the text; false (and why) when a chunk is missing or the count disagrees. */
inline bool pf_ModelFromChunks(const pfVar_ns::vars& in, std::string& text, std::string& why)
{
    text.clear();
    if (in.varValues.empty()) { why = "no chunks"; return false; }
    const std::size_t n = static_cast<std::size_t>(in.varValues.front().value.realValue);
    if (n == 0U || n != in.varValues.size()) { why = "chunk count " + std::to_string(in.varValues.size()) + " of " + std::to_string(n); return false; }
    std::vector<const std::string*> ordered(n, nullptr);
    for (std::size_t i = 0U; i < in.varValues.size(); i++)
    {
        const std::size_t c = static_cast<std::size_t>(in.varValues[i].id);
        if (c >= n || ordered[c] != nullptr) { why = "chunk ordinal"; return false; }
        // every chunk states the count of the text it is cut from: one that states another is of another text
        if (static_cast<std::size_t>(in.varValues[i].value.realValue) != n) { why = "chunk total"; return false; }
        ordered[c] = &in.varValues[i].fullName;
    }
    for (std::size_t c = 0U; c < n; c++) text += *ordered[c];
    return true;
}

/** gather_vs_copy: two models of the same block compared by content (rows matched on their column-name signature). */
struct pf_ModelCompare
{
    unsigned long copyRows = 0UL, gatheredRows = 0UL, matched = 0UL, missing = 0UL, extra = 0UL;
    double maxCoefDiff = 0.0, maxBoundDiff = 0.0;
    std::string worst;   // "<copy row>~<gathered row>" of the largest coefficient difference
};

inline pf_ModelCompare pf_CompareModels(const pf_GatheredModel& copy, const pf_GatheredModel& gathered)
{
    pf_ModelCompare c;
    c.copyRows = static_cast<unsigned long>(copy.rows.size());
    c.gatheredRows = static_cast<unsigned long>(gathered.rows.size());
    typedef std::vector<std::pair<std::string, double> > Terms;
    const auto termsOf = [](const pf_GatheredModel& m, std::size_t r) -> Terms
    {
        Terms t;
        for (std::size_t k = 0U; k < m.rows[r].size(); k++)
            t.push_back(std::make_pair(m.colNames[static_cast<std::size_t>(m.rows[r][k].first)], m.rows[r][k].second));
        std::sort(t.begin(), t.end());
        return t;
    };
    const auto keyOf = [](const Terms& t, double lb, double ub) -> std::string
    {
        std::string k;
        for (std::size_t i = 0U; i < t.size(); i++) { k += t[i].first; k += '\x01'; }
        k += (lb > -1.0e20) ? "L" : "l";
        k += (ub < 1.0e20) ? "U" : "u";
        return k;
    };
    std::map<std::string, std::vector<std::size_t> > copyByKey;
    std::vector<Terms> copyTerms(copy.rows.size());
    for (std::size_t r = 0U; r < copy.rows.size(); r++)
    {
        copyTerms[r] = termsOf(copy, r);
        copyByKey[keyOf(copyTerms[r], copy.rowLB[r], copy.rowUB[r])].push_back(r);
    }
    for (std::size_t g = 0U; g < gathered.rows.size(); g++)
    {
        const Terms gt = termsOf(gathered, g);
        const std::map<std::string, std::vector<std::size_t> >::iterator it = copyByKey.find(keyOf(gt, gathered.rowLB[g], gathered.rowUB[g]));
        if (it == copyByKey.end() || it->second.empty()) { c.extra++; continue; }
        // the candidate with the smallest coefficient difference
        std::size_t best = 0U;
        double bestDiff = 1.0e300;
        for (std::size_t cand = 0U; cand < it->second.size(); cand++)
        {
            const Terms& ct = copyTerms[it->second[cand]];
            double d = 0.0;
            for (std::size_t i = 0U; i < gt.size(); i++) d = std::max(d, std::fabs(gt[i].second - ct[i].second));
            if (d < bestDiff) { bestDiff = d; best = cand; }
        }
        const std::size_t r = it->second[best];
        it->second.erase(it->second.begin() + static_cast<std::ptrdiff_t>(best));
        c.matched++;
        if (bestDiff > c.maxCoefDiff)
        {
            c.maxCoefDiff = bestDiff;
            c.worst = ((r < copy.rowNames.size()) ? copy.rowNames[r] : std::to_string(r)) + "~"
                    + ((g < gathered.rowNames.size()) ? gathered.rowNames[g] : std::to_string(g));
        }
        const auto bdiff = [](double a, double b) -> double
        {
            const bool ai = (a <= -1.0e20 || a >= 1.0e20), bi = (b <= -1.0e20 || b >= 1.0e20);
            if (ai && bi) return 0.0;
            if (ai != bi) return 1.0e300;
            return std::fabs(a - b);
        };
        c.maxBoundDiff = std::max(c.maxBoundDiff, std::max(bdiff(copy.rowLB[r], gathered.rowLB[g]), bdiff(copy.rowUB[r], gathered.rowUB[g])));
    }
    for (std::map<std::string, std::vector<std::size_t> >::const_iterator it = copyByKey.begin(); it != copyByKey.end(); it++)
        c.missing += static_cast<unsigned long>(it->second.size());
    return c;
}

/**
* THE GATHERED MODELS OF ONE NODE, owned by the solver manager because they have to outlive the pf_DecompApp a
* node builds per campaign (as the fused LP does, pf_OracleLP): the mid children's models by block, the blocks
* asked that never answered, this node's own assembled model (what a mid ships), and the fused LP's private
* columns once it is assembled. Cleared when a new RMP module arrives (setupRmp: a new submission or revision).
*/
struct pf_GatheredModels
{
    std::map<int, pf_GatheredModel> byBlock;
    std::set<int> missingBlocks;
    bool ownReady = false;
    pf_GatheredModel own;
    std::string ownText;
    // the fused LP's columns beyond the node's own: fused index -> (block, name); and each block's fused rows
    std::vector<std::pair<int, std::string> > extraCols;
    std::vector<double> extraLB, extraUB;
    std::vector<char> fusedInt;   // the fused columns' integrality marks (own and private), under plan|mip
    std::map<int, std::pair<int, int> > fusedRowsOfBlock;   // block -> [first row, past-last row) in the fused LP
    std::map<int, std::vector<int> > extraColsOfBlock;      // block -> its private columns' fused indices
    unsigned long gatheredBlocks = 0UL, copyBlocks = 0UL;
    unsigned long revision = 1UL;   // PF_MODEL_REVISION: THIS node's own model's revision (1 at a new module)
    // pf_MipNoPoint.h, PF_COPY_ROW_RULE (a rule): per mid block, which of the document's copy rows the gathered model
    // implies; the signature says which gathered model it is computed over.
    struct CopyRowArm
    {
        bool computed = false;
        unsigned long sigRows = 0UL, sigBytes = 0UL, sigRevision = 0UL, sigNnz = 0UL;
        std::vector<char> armed;        // parallel to the copy's rows
        unsigned long inModel = 0UL, byBound = 0UL, byLp = 0UL, notImplied = 0UL, lps = 0UL;
        double ms = 0.0;
        std::string notArmedRows = "-";
        std::string lpStatus = "-";
    };
    std::map<int, CopyRowArm> copyRowArm;
    void pf_forgetChild(int pf_block)
    {
        byBlock.erase(pf_block);
        missingBlocks.erase(pf_block);
        copyRowArm.erase(pf_block);
        ownReady = false;
        own.clear();
        ownText.clear();
        ++revision;
    }
    void reset() { *this = pf_GatheredModels(); }
};

#endif  // PF_SUBTREE_MODEL_H
