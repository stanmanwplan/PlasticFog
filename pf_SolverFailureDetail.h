//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_SolverFailureDetail -- the one grammar a reported solver failure's detail
// is written in.
//
// WHY A GRAMMAR AND NOT A SENTENCE. A constant sentence plus the request's
// rmp_id and iteration would say THAT a leaf failed and never WHY. The detail
// carries the engine that ran, how it terminated, and what it said:
//
//   <prefix>; engine=<name>; termination=<status>; <engine message>; rmp_id=<id>; iteration=<n>
//
// e.g. "the local subproblem solve failed; engine=cbc; termination=not_solved;
// The resource master is not held in the expected solver interface.;
// rmp_id=42; iteration=1".
//
// THE RULES, which later readers parse by (the infeasible verdict reads
// `termination=`):
//   * fields are separated by "; " and a keyed field is key=value;
//   * the constant prefix comes first and rmp_id / iteration come last, so a
//     detail with no engine fields is a special case;
//   * engine, termination and the engine message are each OMITTED when empty
//     (a failure before any engine ran has none of them), in that order, the
//     message last among the three;
//   * an optional `proof=<claimed|confirmed>` follows
//     termination=. Only a MID writes it, and only `confirmed`, when its own
//     pricing of a block completed the proof of its child's infeasibility
//     claim; it is omitted everywhere else, and absent READS as `claimed`, so
//     no leaf's detail carries it;
//   * NO VALUE EVER CONTAINS ';'. Every value, the prefix and the message
//     included, is sanitised: ';' becomes ',' and CR / LF become a blank, so a
//     split on "; " recovers exactly the fields that were written and the
//     record stays one line.
//
// HEADER-ONLY AND DDS-FREE on purpose: it is a pure function of its arguments,
// exercised by pf_SolverEngine_Tests without a constellation.

#ifndef PF_SOLVER_FAILURE_DETAIL_H
#define PF_SOLVER_FAILURE_DETAIL_H

#include <sstream>
#include <string>
#include <vector>

/** One detail value with ';' -> ',' and CR / LF -> ' '. */
inline std::string pf_SolverFailureDetailValue(const std::string& value)
{
    std::string sanitised(value);
    for (std::string::size_type i = 0; i < sanitised.size(); ++i)
    {
        if (sanitised[i] == ';')
        {
            sanitised[i] = ',';
        }
        else if (sanitised[i] == '\n' || sanitised[i] == '\r')
        {
            sanitised[i] = ' ';
        }
    }
    return sanitised;
}

/**
 * "engine=<name>; termination=<status>", each field omitted when empty -- the
 * engine half of the grammar, for a diagnostic that carries no request.
 */
inline std::string pf_SolverEngineFields(
    const std::string& engine,
    const std::string& termination,
    const std::string& proof = std::string())
{
    std::string fields;
    if (!engine.empty())
    {
        fields += "engine=" + pf_SolverFailureDetailValue(engine);
    }
    if (!termination.empty())
    {
        if (!fields.empty()) fields += "; ";
        fields += "termination=" + pf_SolverFailureDetailValue(termination);
    }
    if (!proof.empty())
    {
        if (!fields.empty()) fields += "; ";
        fields += "proof=" + pf_SolverFailureDetailValue(proof);
    }
    return fields;
}

/** The whole wire detail of one reported solver failure. See the header. */
inline std::string pf_BuildSolverFailureDetail(
    const std::string& prefix,
    const std::string& engine,
    const std::string& termination,
    const std::string& message,
    unsigned long long rmpId,
    unsigned long iterCount,
    const std::string& proof = std::string())
{
    std::ostringstream detail;
    detail << pf_SolverFailureDetailValue(prefix);

    const std::string engineFields = pf_SolverEngineFields(engine, termination, proof);
    if (!engineFields.empty())
    {
        detail << "; " << engineFields;
    }
    if (!message.empty())
    {
        detail << "; " << pf_SolverFailureDetailValue(message);
    }

    detail << "; rmp_id=" << rmpId
        << "; iteration=" << iterCount;
    return detail.str();
}

/** The fields of one parsed detail; see pf_ParseSolverFailureDetail(). */
struct pf_SolverFailureDetailFields
{
    std::string prefix;
    std::string engine;
    std::string termination;
    /** `confirmed` only when the detail says so; absent means `claimed`. */
    std::string proof = "claimed";
    std::string message;
    unsigned long long rmpId = 0ULL;
    unsigned long iterCount = 0UL;
};

/**
 * THE INVERSE OF pf_BuildSolverFailureDetail(): a split on
 * "; ", the prefix first, then engine= and termination= when present, then at
 * most one unkeyed field (the engine's message), then rmp_id= and iteration=,
 * which must be last and numeric. True with \p fieldsOut filled when
 * \p detail has that shape; false, and \p fieldsOut unspecified, for anything
 * else -- the master's own republished no-solution detail, an empty string, a
 * detail with its tail cut off. A detail the builder did not write is never
 * half-read.
 *
 * The one ambiguity the grammar leaves: a message that itself begins
 * "engine=" or "termination=" with that field absent would be read as the
 * field. No engine message in this tree does.
 */
inline bool pf_ParseSolverFailureDetail(
    const std::string& detail,
    pf_SolverFailureDetailFields& fieldsOut)
{
    std::vector<std::string> fields;
    std::string::size_type begin = 0;
    for (;;)
    {
        const std::string::size_type at = detail.find("; ", begin);
        if (at == std::string::npos)
        {
            fields.push_back(detail.substr(begin));
            break;
        }
        fields.push_back(detail.substr(begin, at - begin));
        begin = at + 2;
    }

    // prefix + rmp_id + iteration at the least.
    if (fields.size() < 3U || fields[0].empty())
    {
        return false;
    }

    const auto numericAfter = [](const std::string& field, const std::string& key,
                                 unsigned long long& valueOut) -> bool
    {
        if (field.compare(0, key.size(), key) != 0 || field.size() == key.size())
        {
            return false;
        }
        unsigned long long value = 0ULL;
        for (std::string::size_type i = key.size(); i < field.size(); ++i)
        {
            if (field[i] < '0' || field[i] > '9')
            {
                return false;
            }
            value = value * 10ULL + static_cast<unsigned long long>(field[i] - '0');
        }
        valueOut = value;
        return true;
    };

    unsigned long long rmpId = 0ULL;
    unsigned long long iterCount = 0ULL;
    if (!numericAfter(fields[fields.size() - 2U], "rmp_id=", rmpId)
        || !numericAfter(fields[fields.size() - 1U], "iteration=", iterCount))
    {
        return false;
    }

    pf_SolverFailureDetailFields parsed;
    parsed.prefix = fields[0];
    parsed.rmpId = rmpId;
    parsed.iterCount = static_cast<unsigned long>(iterCount);

    std::size_t index = 1U;
    const std::size_t end = fields.size() - 2U;
    const std::string engineKey("engine=");
    const std::string terminationKey("termination=");
    const std::string proofKey("proof=");
    if (index < end && fields[index].compare(0, engineKey.size(), engineKey) == 0)
    {
        parsed.engine = fields[index].substr(engineKey.size());
        ++index;
    }
    if (index < end && fields[index].compare(0, terminationKey.size(), terminationKey) == 0)
    {
        parsed.termination = fields[index].substr(terminationKey.size());
        ++index;
    }
    if (index < end && fields[index].compare(0, proofKey.size(), proofKey) == 0)
    {
        parsed.proof = fields[index].substr(proofKey.size());
        ++index;
    }
    if (index < end)
    {
        parsed.message = fields[index];
        ++index;
    }
    if (index != end)
    {
        return false;
    }

    fieldsOut = parsed;
    return true;
}

#endif // PF_SOLVER_FAILURE_DETAIL_H
