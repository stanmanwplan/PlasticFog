//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Clock.h"
#include <cstdlib>
#include <map>
#include <string>
#include <utility>
#include <vector>

/**
 * A MASTER BUDGETS ITS CHILD WAITS AGAINST LOCALLY MEASURED CAMPAIGN TIME.
 * Its origin and excluded holds may differ from the application's and its parent's.
 *
 * THE WINDOW TRAVELS. pf_App resolves its results window (`--wait`, else
 * `execution.results.waitSeconds`) before it builds, and the builder stamps it
 * on every MASTER module as `pf.results.waitSeconds` -- the attribute carrier
 * the submission token uses. A leaf's module carries none; a spot update's
 * republished modules carry none, because `pf_App --update` waits for no
 * results.
 *
 * THE BOUND. For each wait the deadline is
 *
 *     min(the environment deadline, remaining - margin), floored at 1 s
 *
 * where remaining is the window less the time since the master's campaign
 * clock started, and margin is the larger of 5 s and a tenth of the window. A
 * master that knows no window keeps the environment deadline alone
 * (PF_SUBPROB_REPLY_TIMEOUT_SECONDS, pf_DecompApp::subprobReplyTimeoutSeconds()).
 * An explicit shorter deadline on a service's line therefore still wins.
 *
 * WHAT IT DOES NOT TOUCH. rider_policy_readback's reply_timeout_seconds keeps
 * printing the environment value: it reads back configuration, and three
 * extracted pfe006 ledgers carry it. Only the waits take the bound.
 *
 * THE WINDOW AT DEPTH.
 * The same duration travels to every master; each master measures its own
 * elapsed time from its locally recorded arrival, or adoption when no arrival
 * is recorded, and excludes its own pause intervals (pf_CampaignClock below).
 * No raw-clock epoch is transferred or compared between hosts.
 *   - every wait for a child -- readiness, the price reply, the resource
 *     response -- is bounded by min(its knob, remaining - margin), where the
 *     margin grows one step per level (pf_MarginStepsOf());
 *   - these are local reserves, not an absolute ordering of parent and child
 *     deadlines: delayed arrival, unequal holds or a shorter parent limit
 *     can make the parent expire first;
 *   - a budget with less than one whole second left is EXHAUSTED: the caller
 *     ends the campaign with one named outcome
 *     (pf_NoSolutionCause::WindowExhausted) instead of timing children out at
 *     a 1 s floor.
 *
 * THE ORIGIN IS THE ARRIVAL. A master's clock is dated
 * at its campaign's ARRIVAL -- the first state.module_adopted record of the
 * submission its readiness hook noted -- not at a later adoption: a campaign
 * queued behind another begins with the budget it has left, and one whose
 * budget is spent while queued ends at once with transport.window_exhausted.
 * (A master with no remote child notes no arrival; its clock starts at
 * adoption.)
 *
 * THE RIDER TOO. Each rider attempt takes
 * pf_RiderAttemptSeconds() of the budget as it stands when the attempt begins,
 * and an exhausted budget begins no attempt. No wait takes the 1 s floor;
 * boundSeconds still carries it, and nothing reads it for a wait.
 *
 * Header-only and free of every service type, so the unit test drives the
 * arithmetic directly (tests/unit/pf_ReplyDeadline_Tests.cpp).
 */

#include <chrono>

/** The attribute a master module carries its application's window in. */
inline const char* pf_ResultsWindowAttribute() { return "pf.results.waitSeconds"; }

/**
 * The window a module carries, in whole seconds; -1 when it carries none or
 * the value is not a positive whole number (a window of 0 means an
 * application that does not wait, which bounds nothing).
 */
inline long pf_ResultsWindowOf(const std::vector<std::pair<std::string, std::string>>& attributes)
{
    for (const std::pair<std::string, std::string>& attribute : attributes)
    {
        if (attribute.first != pf_ResultsWindowAttribute()) continue;
        const std::string& text = attribute.second;
        if (text.empty() || text.size() > 9U) return -1;
        long value = 0;
        for (const char c : text)
        {
            if (c < '0' || c > '9') return -1;
            value = value * 10 + (c - '0');
        }
        return value > 0 ? value : -1;
    }
    return -1;
}

/** The attribute a master module carries its depth in (0: the root). */
inline const char* pf_NodeLevelAttribute() { return "pf.node_level"; }

/**
 * How many local margins a master at this module's depth keeps:
 * its level plus one (a root 1, a mid 2, ...). This reserves one additional
 * step locally; different origins, holds or independent limits can reverse
 * parent/child deadline order. An unreadable level is treated as a root (1).
 */
inline long pf_MarginStepsOf(const std::vector<std::pair<std::string, std::string>>& attributes)
{
    for (const std::pair<std::string, std::string>& attribute : attributes)
    {
        if (attribute.first != pf_NodeLevelAttribute()) continue;
        const std::string& text = attribute.second;
        if (text.empty() || text.size() > 3U) return 1;
        long value = 0;
        for (const char c : text)
        {
            if (c < '0' || c > '9') return 1;
            value = value * 10 + (c - '0');
        }
        return value + 1;
    }
    return 1;
}

/**
 * THE DECLARED LIMITS A MASTER'S MODULE CARRIES,
 * one spelling for the builder that stamps them and the master that reads
 * them. Each value is a positive whole number and travels beside its source
 * word (instance | binding | model), the resolution pf_ProblemInput's
 * resolveLimits() made:
 *   pf.limits.<child service id>.replyTimeoutSeconds   the PARENT's wait for
 *       that child's reply, in place of PF_SUBPROB_REPLY_TIMEOUT_SECONDS
 *   pf.limits.readinessSeconds   this master's readiness wait, in place of
 *       the key pf.hosting.ready_timeout_s (pf_Config.h)
 *   pf.limits.innerIterationBound   a mid's inner bound (pf_MidPricing.h)
 *   pf.limits.pricingCallCeiling   every master's pricing-call ceiling
 *       (pf_Rmp_Module.h), applied where the RMP manager adopts the module
 * A module that carries none waits on the environment knobs and keeps its
 * own pricing-call ceiling.
 */
inline std::string pf_ReplyLimitAttribute(unsigned long long childServiceId)
{
    return "pf.limits." + std::to_string(childServiceId) + ".replyTimeoutSeconds";
}
inline std::string pf_ReplyLimitSourceAttribute(unsigned long long childServiceId)
{
    return "pf.limits." + std::to_string(childServiceId) + ".replyTimeoutSource";
}
/**
 * A cmd_PATCH carries its target as TARGET=<service id>
 * and each limit as an option named by its codec key (replyTimeoutSeconds,
 * readinessSeconds, innerIterationBound, engineTimeLimitSeconds,
 * innerTimeLimitSeconds) beside CID, so it needs no wire shape of its own.
 * The pricing-call ceiling is not among them: a patch cannot carry it.
 */
inline const char* pf_PatchTargetOption() { return "TARGET"; }
/**
 * A state.rmp_patched record whose detail ends
 * `; unread=<key=value,...>` names a key its master did not apply: the
 * client counts that target answered with a structured failure (exit 9, the
 * record printed), never acknowledged.
 */
inline bool pf_PatchRecordUnread(const std::string& detail)
{
    const std::string::size_type at = detail.find("; unread=");
    return at != std::string::npos && at + 9U < detail.size();
}
inline const char* pf_ReadinessLimitAttribute() { return "pf.limits.readinessSeconds"; }
inline const char* pf_ReadinessLimitSourceAttribute() { return "pf.limits.readinessSource"; }
inline const char* pf_InnerBoundLimitAttribute() { return "pf.limits.innerIterationBound"; }
inline const char* pf_InnerBoundLimitSourceAttribute() { return "pf.limits.innerIterationBoundSource"; }
inline const char* pf_PricingCeilingAttribute() { return "pf.limits.pricingCallCeiling"; }
inline const char* pf_PricingCeilingSourceAttribute() { return "pf.limits.pricingCallCeilingSource"; }

/**
 * The limit one wait takes, and the word that names where it came from: the
 * declared limit when the module carries one, else the environment knob. The
 * campaign budget bounds it afterwards exactly as it bounded the knob
 * (pf_BoundReplyDeadline(), pf_BoundReadinessWaitMs()): a declared limit never
 * escapes the window. 'declared' is what decides whether a record prints the
 * limit at all, so a document that declares nothing prints what it printed.
 */
struct pf_WaitLimit
{
    long seconds = 0;
    std::string source = "environment";
    bool declared = false;
    // The record names the limit and its source (limit_seconds=, limit_source=
    // at its END): set where the master's module declares a limit of this
    // kind for some wait, so a document that declares none prints as before.
    bool reported = false;
};

/** A positive whole-number attribute, or -1 (absent, empty, not digits, 0). */
inline long pf_LimitAttributeOf(
    const std::vector<std::pair<std::string, std::string>>& attributes, const std::string& name)
{
    for (const std::pair<std::string, std::string>& attribute : attributes)
    {
        if (attribute.first != name) continue;
        const std::string& text = attribute.second;
        if (text.empty() || text.size() > 9U) return -1;
        long value = 0;
        for (const char c : text)
        {
            if (c < '0' || c > '9') return -1;
            value = value * 10 + (c - '0');
        }
        return value > 0 ? value : -1;
    }
    return -1;
}

/** The declared limit under \p name (its source under \p sourceName), else the knob. */
inline pf_WaitLimit pf_ComposeWaitLimit(
    const std::vector<std::pair<std::string, std::string>>& attributes,
    const std::string& name,
    const std::string& sourceName,
    long environmentSeconds)
{
    pf_WaitLimit limit;
    limit.seconds = environmentSeconds;
    const long declared = pf_LimitAttributeOf(attributes, name);
    if (declared < 0) return limit;
    limit.seconds = declared;
    limit.declared = true;
    limit.source = "binding";
    for (const std::pair<std::string, std::string>& attribute : attributes)
    {
        if (attribute.first == sourceName && !attribute.second.empty()) limit.source = attribute.second;
    }
    return limit;
}

/** True when the module carries a reply limit for ANY child (pf.limits.<digits>.replyTimeoutSeconds). */
inline bool pf_CarriesReplyLimits(const std::vector<std::pair<std::string, std::string>>& attributes)
{
    static const std::string head = "pf.limits.";
    static const std::string tail = ".replyTimeoutSeconds";
    for (const std::pair<std::string, std::string>& attribute : attributes)
    {
        const std::string& name = attribute.first;
        if (name.size() <= head.size() + tail.size()) continue;
        if (name.compare(0U, head.size(), head) != 0) continue;
        if (name.compare(name.size() - tail.size(), tail.size(), tail) != 0) continue;
        const std::string id = name.substr(head.size(), name.size() - head.size() - tail.size());
        if (id.find_first_not_of("0123456789") == std::string::npos) return true;
    }
    // A child's time limit mirrored for the derived bound is a
    // reply limit this master's waits take, so its records name it too.
    static const std::string childTail = ".childTimeLimitSeconds";
    for (const std::pair<std::string, std::string>& attribute : attributes)
    {
        const std::string& name = attribute.first;
        if (name.size() <= head.size() + childTail.size()) continue;
        if (name.compare(0U, head.size(), head) != 0) continue;
        if (name.compare(name.size() - childTail.size(), childTail.size(), childTail) != 0) continue;
        const std::string id = name.substr(head.size(), name.size() - head.size() - childTail.size());
        if (id.find_first_not_of("0123456789") == std::string::npos) return true;
    }
    return false;
}

/**
 * THE TIME LIMITS' STAMPS, in the same
 * family and with the same source attribute beside each value:
 *   pf.limits.engineTimeLimitSeconds   on a LEAF's own module -- the first
 *       leaf-side limit: the leaf hands it to its engine for every pricing
 *       solve (pf_SolverEngineBackend::timeLimitSeconds)
 *   pf.limits.<id>.engineTimeLimitSeconds   on a leaf placed on SEVERAL ids,
 *       for an id whose instance override differs; the leaf reads its own
 *       id's first
 *   pf.limits.innerTimeLimitSeconds   on a Dantzig-Wolfe MID's master module:
 *       its inner campaigns' DIP TimeLimit (pf_ComposeInnerTimeCap())
 *   pf.limits.<child id>.childTimeLimitSeconds   on a PARENT, for a remote
 *       child that declares a time limit and no reply limit: the mirror,
 *       read by pf_ComposeReplyLimit() for the derived bound
 * Nothing is stamped where nothing is declared, so a document that declares
 * no time limit carries none.
 */
inline const char* pf_EngineTimeLimitAttribute() { return "pf.limits.engineTimeLimitSeconds"; }
inline const char* pf_EngineTimeLimitSourceAttribute() { return "pf.limits.engineTimeLimitSource"; }
inline std::string pf_EngineTimeLimitAttribute(unsigned long long serviceId)
{
    return "pf.limits." + std::to_string(serviceId) + ".engineTimeLimitSeconds";
}
inline std::string pf_EngineTimeLimitSourceAttribute(unsigned long long serviceId)
{
    return "pf.limits." + std::to_string(serviceId) + ".engineTimeLimitSource";
}
inline const char* pf_InnerTimeLimitAttribute() { return "pf.limits.innerTimeLimitSeconds"; }
inline const char* pf_InnerTimeLimitSourceAttribute() { return "pf.limits.innerTimeLimitSource"; }
inline std::string pf_ChildTimeLimitAttribute(unsigned long long childServiceId)
{
    return "pf.limits." + std::to_string(childServiceId) + ".childTimeLimitSeconds";
}
inline std::string pf_ChildTimeLimitSourceAttribute(unsigned long long childServiceId)
{
    return "pf.limits." + std::to_string(childServiceId) + ".childTimeLimitSource";
}

/**
 * ONE local margin, in whole seconds: the larger of 5 s and a tenth
 * of the window -- pf_BoundReplyDeadline()'s reserve at one step.
 * This does not establish an absolute gap between two hosts' waits.
 * 5 s when no window is known.
 */
inline long pf_ReplyMarginSeconds(long windowSeconds)
{
    return (windowSeconds > 0 && windowSeconds / 10 > 5) ? windowSeconds / 10 : 5;
}

/**
 * THE REPLY LIMIT ONE CHILD'S WAITS TAKE: the reply
 * limit the document declared for that child (pf.limits.<id>.replyTimeoutSeconds
 * and its source); else, when the child declares a time limit of its
 * own -- a leaf's engineTimeLimitSeconds, a mid's innerTimeLimitSeconds,
 * mirrored onto this master as pf.limits.<id>.childTimeLimitSeconds -- that
 * limit plus one margin, source "derived"; else the environment deadline.
 * This is a relative allowance: transit, scheduling and an earlier parent
 * campaign cutoff can still end the parent's wait before the child's solve.
 * Declared beats derived; derived beats the knob. The parent's local campaign
 * budget bounds the result afterwards as it bounds every wait (waitBudget()).
 */
inline pf_WaitLimit pf_ComposeReplyLimit(
    const std::vector<std::pair<std::string, std::string>>& attributes,
    unsigned long long childServiceId,
    long environmentSeconds)
{
    pf_WaitLimit limit = pf_ComposeWaitLimit(
        attributes,
        pf_ReplyLimitAttribute(childServiceId),
        pf_ReplyLimitSourceAttribute(childServiceId),
        environmentSeconds);
    if (limit.declared) return limit;
    const long childSeconds = pf_LimitAttributeOf(attributes, pf_ChildTimeLimitAttribute(childServiceId));
    if (childSeconds < 0) return limit;
    limit.seconds = childSeconds + pf_ReplyMarginSeconds(pf_ResultsWindowOf(attributes));
    limit.declared = true;
    limit.source = "derived";
    return limit;
}

/**
 * THE RUNTIME OVERRIDE TABLE. A patch
 * (cmd_PATCH) is held by the node that READS each key -- a master for a
 * child's reply limit (and the derived mirror that follows a child's own
 * time limit) and for its own readiness, inner bound and inner time limit; a
 * leaf for its engine limit -- keyed by (target service id, key), scoped to
 * the campaign whose token the command's correlation names. Nothing is
 * stored on the constellation's side and nothing is restamped: every reader
 * takes the module's attributes THROUGH the table where its wait (or solve)
 * begins (pf_PatchedLimitAttributes()), so a wait in progress keeps the
 * deadline it started with, an expired one is not revived, the next one takes
 * the patched value with the source word "patch", and another campaign's
 * token sees none (`--update` makes a limit permanent). The keys:
 * replyTimeoutSeconds, readinessSeconds, innerIterationBound,
 * engineTimeLimitSeconds, innerTimeLimitSeconds, and the master's own
 * childTimeLimitSeconds (the derived mirror's follow).
 */
inline const char* pf_PatchSourceWord() { return "patch"; }

/** The five keys a patch may carry, in the codec's spelling and order. */
inline const std::vector<std::string>& pf_PatchKeys()
{
    static const std::vector<std::string> keys = {
        "replyTimeoutSeconds", "readinessSeconds", "innerIterationBound",
        "engineTimeLimitSeconds", "innerTimeLimitSeconds"};
    return keys;
}

struct pf_LimitPatchTable
{
    std::string campaign;   // the submission token the patches belong to
    std::map<std::pair<unsigned long long, std::string>, std::string> values;
};

/**
 * THE TOKEN GATE: a patch applies only to the campaign this node is serving,
 * named by the command's own correlation, never between campaigns.
 */
inline bool pf_LimitPatchAdmitted(
    const std::string& commandCampaign, const std::string& servedCampaign, bool betweenCampaigns)
{
    return !commandCampaign.empty() && commandCampaign == servedCampaign && !betweenCampaigns;
}

/** The stamp (and its source attribute) one (target, key) patch stands in for. */
inline bool pf_LimitPatchNames(
    unsigned long long target, const std::string& key, std::string& name, std::string& sourceName)
{
    if (key == "replyTimeoutSeconds")
    {
        name = pf_ReplyLimitAttribute(target);
        sourceName = pf_ReplyLimitSourceAttribute(target);
    }
    else if (key == "childTimeLimitSeconds")
    {
        name = pf_ChildTimeLimitAttribute(target);
        sourceName = pf_ChildTimeLimitSourceAttribute(target);
    }
    else if (key == "readinessSeconds")
    {
        name = pf_ReadinessLimitAttribute();
        sourceName = pf_ReadinessLimitSourceAttribute();
    }
    else if (key == "innerIterationBound")
    {
        name = pf_InnerBoundLimitAttribute();
        sourceName = pf_InnerBoundLimitSourceAttribute();
    }
    else if (key == "innerTimeLimitSeconds")
    {
        name = pf_InnerTimeLimitAttribute();
        sourceName = pf_InnerTimeLimitSourceAttribute();
    }
    else if (key == "engineTimeLimitSeconds")
    {
        // The leaf reads its own id's instance stamp first.
        name = pf_EngineTimeLimitAttribute(target);
        sourceName = pf_EngineTimeLimitSourceAttribute(target);
    }
    else
    {
        return false;
    }
    return true;
}

/**
 * \p attributes as their readers see them while \p campaign is the table's: each
 * patched stamp replaced (never duplicated) by its value and its source
 * attribute by "patch". Exactly \p attributes when no patch applies, so a
 * campaign without one composes, waits and prints what it did.
 */
inline std::vector<std::pair<std::string, std::string>> pf_PatchedLimitAttributes(
    const std::vector<std::pair<std::string, std::string>>& attributes,
    const pf_LimitPatchTable& table,
    const std::string& campaign)
{
    if (table.values.empty() || campaign.empty() || table.campaign != campaign) return attributes;
    std::map<std::string, std::string> over;
    for (const std::pair<const std::pair<unsigned long long, std::string>, std::string>& entry : table.values)
    {
        std::string name;
        std::string sourceName;
        if (!pf_LimitPatchNames(entry.first.first, entry.first.second, name, sourceName)) continue;
        over[name] = entry.second;
        over[sourceName] = pf_PatchSourceWord();
    }
    std::vector<std::pair<std::string, std::string>> patched;
    patched.reserve(attributes.size() + over.size());
    for (const std::pair<std::string, std::string>& attribute : attributes)
    {
        if (over.count(attribute.first) == 0U) patched.push_back(attribute);
    }
    for (const std::pair<const std::string, std::string>& entry : over)
    {
        patched.emplace_back(entry.first, entry.second);
    }
    return patched;
}

/** What the bound came to, and the pieces the deadline record prints. */
struct pf_ReplyDeadlineBound
{
    long boundSeconds = 0;      // the deadline every wait of this moment takes
    long marginSeconds = 0;     // 0 when no window is known
    bool windowKnown = false;
    // Less than one whole second of the budget is left. Always
    // false when no window is known.
    bool exhausted = false;
    // The budget left, in milliseconds (window - margin - elapsed,
    // never negative); -1 when no window is known.
    long long remainingMs = -1;
    // The campaign's elapsed time this bound is computed at,
    // in ms (the campaign clock less its pauses; 0 when no clock runs) --
    // pf_ComposeInnerTimeCap()'s document ceiling reads it.
    long long elapsedMs = 0;
};

/**
 * The bound, from the environment deadline, the window (-1 or 0: unknown) and
 * the milliseconds since the master's campaign clock started. \p marginSteps
 * multiplies the margin; 1, the default, is one margin (a root's).
 */
inline pf_ReplyDeadlineBound pf_BoundReplyDeadline(
    long environmentSeconds, long windowSeconds, long long elapsedMs, long marginSteps = 1)
{
    pf_ReplyDeadlineBound bound;
    bound.boundSeconds = environmentSeconds;
    bound.elapsedMs = elapsedMs > 0 ? elapsedMs : 0;
    if (windowSeconds <= 0) return bound;

    bound.windowKnown = true;
    bound.marginSeconds = (windowSeconds / 10 > 5 ? windowSeconds / 10 : 5)
        * (marginSteps > 1 ? marginSteps : 1);

    const long long elapsed = elapsedMs > 0 ? elapsedMs : 0;
    const long long leftMs =
        static_cast<long long>(windowSeconds - bound.marginSeconds) * 1000LL - elapsed;
    const long long leftSeconds = leftMs > 0 ? leftMs / 1000LL : 0;
    bound.remainingMs = leftMs > 0 ? leftMs : 0;
    bound.exhausted = leftSeconds < 1;

    long boundSeconds = environmentSeconds;
    if (leftSeconds < static_cast<long long>(boundSeconds))
    {
        boundSeconds = static_cast<long>(leftSeconds);
    }
    bound.boundSeconds = boundSeconds < 1 ? 1 : boundSeconds;
    return bound;
}

/**
 * THE DOCUMENT'S TIME LIMIT on a module: the
 * builder stamps execution.timeLimitSeconds on the root and on every
 * Dantzig-Wolfe mid's master under this name. In milliseconds (at least 1);
 * -1 when the module carries none (0 or absent: unlimited).
 */
inline const char* pf_DocumentTimeLimitAttribute() { return "pf.execution.time_limit_seconds"; }
inline long long pf_DocumentTimeLimitMsOf(const std::vector<std::pair<std::string, std::string>>& attributes)
{
    for (const std::pair<std::string, std::string>& attribute : attributes)
    {
        if (attribute.first != pf_DocumentTimeLimitAttribute()) continue;
        const double seconds = std::atof(attribute.second.c_str());
        if (!(seconds > 0.0)) return -1;
        const long long ms = static_cast<long long>(seconds * 1000.0 + 0.5);
        return ms > 0 ? ms : 1LL;
    }
    return -1;
}

/**
 * A MID'S INNER TIME CAP, composed at each inner
 * campaign's start from its own module and its campaign budget: the declared
 * innerTimeLimitSeconds (its source: instance | binding | model), never more
 * than the budget the mid has left (remaining - margin x steps, \p budget,
 * waitBudget()'s reading), source "budget" when the budget is the smaller. A
 * module that declares none is not capped: DIP keeps its own default.
 * Milliseconds, at least 1, so a spent budget files a cap rather than DIP's
 * unbounded default.
 *
 * A THIRD CEILING, THE DOCUMENT'S. A mid whose
 * module carries the document's execution.timeLimitSeconds is never capped
 * above that limit LESS ITS CAMPAIGN'S ELAPSED TIME (\p budget.elapsedMs, the
 * clock dated at the campaign's local arrival), at least 1 ms. This charges
 * time already spent locally; it does not align the mid's cutoff with the
 * root's independently dated cutoff. The cap is the SMALLEST ceiling
 * that applies -- the declared limit, the document's less elapsed (source
 * "document"), the budget (source "budget", which bounds a cap and is never
 * one alone) -- and its source names the smallest; on a tie the earlier in
 * that order. A mid with neither a declared nor a document limit is not
 * capped.
 */
struct pf_InnerTimeCap
{
    bool capped = false;
    long long milliseconds = 0;
    std::string source;
};

inline pf_InnerTimeCap pf_ComposeInnerTimeCap(
    const std::vector<std::pair<std::string, std::string>>& attributes,
    const pf_ReplyDeadlineBound& budget)
{
    pf_InnerTimeCap cap;
    const pf_WaitLimit declared = pf_ComposeWaitLimit(
        attributes, pf_InnerTimeLimitAttribute(), pf_InnerTimeLimitSourceAttribute(), 0L);
    if (declared.declared)
    {
        cap.capped = true;
        cap.milliseconds = static_cast<long long>(declared.seconds) * 1000LL;
        cap.source = declared.source;
    }
    const long long documentMs = pf_DocumentTimeLimitMsOf(attributes);
    if (documentMs > 0)
    {
        const long long elapsed = budget.elapsedMs > 0 ? budget.elapsedMs : 0LL;
        const long long left = documentMs - elapsed > 0 ? documentMs - elapsed : 1LL;
        if (!cap.capped || left < cap.milliseconds)
        {
            cap.capped = true;
            cap.milliseconds = left;
            cap.source = "document";
        }
    }
    if (!cap.capped) return cap;
    if (budget.windowKnown && budget.remainingMs < cap.milliseconds)
    {
        cap.milliseconds = budget.remainingMs > 0 ? budget.remainingMs : 1LL;
        cap.source = "budget";
    }
    return cap;
}

/** The cap as the PF_MID_INNER_END line prints it: whole seconds, else to the ms. */
inline std::string pf_InnerTimeCapText(long long milliseconds)
{
    if (milliseconds % 1000LL == 0) return std::to_string(milliseconds / 1000LL);
    std::string fraction = std::to_string(milliseconds % 1000LL);
    while (fraction.size() < 3U) fraction = "0" + fraction;
    return std::to_string(milliseconds / 1000LL) + "." + fraction;
}

/**
 * THE RIDER READS ITS WAIT PER ATTEMPT. The seconds one
 * rider attempt waits, computed when that attempt begins: min(the rider
 * ceiling, the remaining budget less the margin, in whole seconds). 0 means
 * BEGIN NO ATTEMPT -- less than one whole second of the budget is left (no
 * 1 s floor: no wait takes it), so the
 * configured outcome fires while the application still listens. The ceiling
 * alone when no window is known. \p ceilingSeconds is
 * min(deadlineSeconds, PF_SUBPROB_REPLY_TIMEOUT_SECONDS) (pfRiderWait()).
 */
inline long pf_RiderAttemptSeconds(long ceilingSeconds, const pf_ReplyDeadlineBound& budget)
{
    if (!budget.windowKnown) return ceilingSeconds;
    if (budget.exhausted) return 0;
    const long long leftSeconds = budget.remainingMs / 1000LL;
    return leftSeconds < static_cast<long long>(ceilingSeconds)
        ? static_cast<long>(leftSeconds)
        : ceilingSeconds;
}

/**
 * The readiness wait's bound in milliseconds:
 * min(the readiness knob, the remaining budget), never negative. The knob
 * alone when no window is known, so a lane's explicit shorter readiness knob
 * (pf.hosting.ready_timeout_s=5) is the wait.
 */
inline long long pf_BoundReadinessWaitMs(long knobSeconds, const pf_ReplyDeadlineBound& budget)
{
    const long long knobMs = static_cast<long long>(knobSeconds) * 1000LL;
    if (!budget.windowKnown) return knobMs;
    return budget.remainingMs < knobMs ? budget.remainingMs : knobMs;
}

/**
 * A master's campaign clock, as durations only. It starts
 * at adoption; time between pause() and resume() is not elapsed time, so a
 * campaign resumed after a long pause has the budget it had when it paused.
 * The caller supplies every time point, so the unit test drives it without
 * sleeping; the manager keeps one under its clock mutex.
 */
struct pf_CampaignClock
{
    using clock = pf_RawClock;

    bool started = false;
    clock::time_point start;
    long long pausedMs = 0;          // closed pauses, summed
    bool paused = false;
    clock::time_point pausedSince;

    void startAt(clock::time_point now)
    {
        started = true;
        start = now;
        pausedMs = 0;
        paused = false;
    }

    void pauseAt(clock::time_point now)
    {
        if (!started || paused) return;
        paused = true;
        pausedSince = now;
    }

    /** Closes an open pause; returns its length in ms (0 when none is open). */
    long long resumeAt(clock::time_point now)
    {
        if (!paused) return 0;
        paused = false;
        const long long held = std::chrono::duration_cast<std::chrono::milliseconds>(now - pausedSince).count();
        const long long counted = held > 0 ? held : 0;
        pausedMs += counted;
        return counted;
    }

    /** Every ms paused so far, the open pause included. */
    long long pausedMsAt(clock::time_point now) const
    {
        long long total = pausedMs;
        if (paused)
        {
            const long long open = std::chrono::duration_cast<std::chrono::milliseconds>(now - pausedSince).count();
            total += open > 0 ? open : 0;
        }
        return total;
    }

    /** Elapsed campaign time: since start, less every pause. 0 when not started. */
    long long elapsedMsAt(clock::time_point now) const
    {
        if (!started) return 0;
        const long long raw = std::chrono::duration_cast<std::chrono::milliseconds>(now - start).count();
        const long long net = raw - pausedMsAt(now);
        return net > 0 ? net : 0;
    }
};

/**
 * HELD TIME IS NOT THE CAMPAIGN'S. A hold the application asks for -- a pause of a master -- stops that master's
 * own clock (pf_CampaignClock). Its PARENT's clock runs on while it waits for the held master's answer, so the held
 * master says how long it is held, on the answer itself (one reply option, present only when there is a hold),
 * and the parent keeps the sum. The root's budget is then compared with WORKED time: the campaign clock's elapsed
 * time less what its child masters were held, and a round's length less both the root's own pause and its
 * children's holds inside it. A mid's seconds budget is compared with worked time in the same way: its own pauses
 * and its child masters' holds since its campaign began are taken out. The reply waits and the campaign's window
 * are not touched: the window still binds.
 *
 * Children are asked side by side, so what several of them say between two folds counts once, at its longest.
 */
struct pf_CampaignHold
{
    /** The reply option a held master states its held time in, ms. */
    static const char* replyOption() { return "HELD"; }

    long long childHeldMs = 0;   // this campaign: what the child masters were held, folded
    long long pendingMs = 0;     // the longest held time said since the last fold
    long long forParentMs = 0;   // what this master's own answer owes its parent's account

    /** A campaign begins: its children's holds are counted from here. What is owed to the parent is not reset. */
    void start() { childHeldMs = 0; pendingMs = 0; }

    /** A child master's answer said it is held \p ms. */
    void note(long long ms) { if (ms > pendingMs) pendingMs = ms; }

    /** The waits since the last fold are over: what is said in them is this campaign's held time. */
    void fold() { childHeldMs += pendingMs; forParentMs += pendingMs; pendingMs = 0; }

    /** This master itself held for \p ms while a campaign is in its hands. */
    void own(long long ms) { if (ms > 0) forParentMs += ms; }

    /** What this master's next answer states, and the account starts again. */
    long long takeForParent() { fold(); const long long ms = forParentMs; forParentMs = 0; return ms; }

    /** What is left of \p rawSeconds once \p heldMs of it is a hold; never below 0. */
    static double workedSeconds(double rawSeconds, long long heldMs)
    {
        const double worked = rawSeconds - static_cast<double>(heldMs > 0 ? heldMs : 0) / 1000.0;
        return worked > 0.0 ? worked : 0.0;
    }

    /**
     * The slack the budget's stop rule leaves: the longest worked round, or the guard, whichever is larger -- the
     * guard never above half of \p budgetLeftSeconds, what the budget had left when the campaign's rounds began, so
     * that a guard sized for a long window cannot exceed what a short window, or a campaign that waited for
     * admission, began with and end the campaign at its first round's end.
     */
    static double slackSeconds(double longestRoundSeconds, double guardSeconds, double budgetLeftSeconds)
    {
        const double cap = (budgetLeftSeconds > 0.0) ? budgetLeftSeconds / 2.0 : 0.0;
        const double guard = (guardSeconds < cap) ? guardSeconds : cap;
        return (longestRoundSeconds > guard) ? longestRoundSeconds : guard;
    }
};
