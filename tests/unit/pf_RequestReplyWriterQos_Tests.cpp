//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// The request/reply DataWriter QoS composition.
//
// WHY THIS FILE EXISTS. A QoS composition defect binds EVERY request/reply
// channel in the system, and it presents as a "depth-6 volume ceiling": the
// deep DW-over-Benders configs hang, and the deepest mid's log ends with
// transport.write_failed ... iteration=65; dds_return_code=10 (RETCODE_TIMEOUT)
// on both of its resource children, 101 ms apart (measured). It is neither a
// ceiling nor about depth.
//
// THE DEFECT. A writer site that composes
//
//     DURABILITY = TRANSIENT_LOCAL
//     HISTORY    = KEEP_ALL
//     RESOURCE_LIMITS.max_samples_per_instance = 64
//
// In OpenDDS (DataWriterImpl.cpp), KEEP_ALL sets history_depth_ to 2^31-1, and
// a non-VOLATILE durability sets max_durable_per_instance_ to that same depth.
// WriteDataContainer::data_delivered() then refuses to release an ACKNOWLEDGED
// sample -- it is kept as durable history -- and remove_excess_durable() trims
// only beyond 2^31-1, i.e. never. So obtain_buffer()'s per-instance limit of 64
// stops being back-pressure on UNDELIVERED samples and becomes a LIFETIME WRITE
// BUDGET per instance: the 65th write to a (master, child) instance blocks for
// max_blocking_time (100 ms, the OpenDDS default, never overridden here) and
// returns RETCODE_TIMEOUT no matter how fast the DataReader drains. Reader speed is
// irrelevant, because the samples being retained are exactly the delivered ones.
//
// THE RULE THIS FILE PINS. On a TRANSIENT_LOCAL request/reply writer the
// history MUST be KEEP_LAST at a finite depth. That is the invariant, and it is
// stated once here as isRequestReplyWriterQosSound() and then applied to each
// of the three sites. The depth must also be <= max_samples_per_instance, which
// is a DDS QoS consistency requirement in its own right (an inconsistent pair
// makes set_qos fail with RETCODE_INCONSISTENT_POLICY), and it must be at least
// the protocol's maximum outstanding exchanges per instance -- one request,
// re-published at most retryCount = 1 more time with identical content -- so
// that KEEP_LAST can only ever evict a sample that has already been delivered.
//
// WHY THE SITES ARE READ FROM SOURCE. The QoS is composed inline at three
// separate call sites, in three translation units, each a hand-copy of the
// others; they have drifted before (the mid's comment claims it is "the leaf's,
// field for field"). There is no shared builder to call, so the check that
// actually catches the next drift is a check on the sites themselves. This is
// the pf_ServicesRepo_Schema_Tests idiom: read the artifact through
// PF_S012_SOURCE_DIR and fail here rather than let a lane discover it.

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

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

std::string sourceDirectory()
{
#ifdef PF_S012_SOURCE_DIR
    return std::string(PF_S012_SOURCE_DIR);
#else
    return std::string(".");
#endif
}

/**
 * The composition of one writer site, as read from the source.
 *
 * The fields are the four that interact in the defect. `depth` is -1 when the site
 * sets no history.depth at all, which is what KEEP_ALL leaves behind.
 */
struct WriterQos
{
    std::string site;
    std::string variable;
    bool        transientLocal = false;
    bool        keepAll        = false;
    bool        keepLast       = false;
    long        depth          = -1;
    long        maxPerInstance = -1;
};

/**
 * The invariant, stated once.
 *
 * The protocol allows ONE outstanding request per (master, child) instance,
 * re-published at most retryCount = 1 more time with identical content
 * (pf_FailurePolicy.h; the retry rule in pf_DecompApp.cpp admits only the
 * write-failure cause), so 2 is the semantically necessary depth and anything
 * at or above it can only evict a delivered sample.
 */
const long kMaxOutstandingPerInstance = 2;

bool isRequestReplyWriterQosSound(const WriterQos& qos, std::string& why)
{
    if (!qos.transientLocal)
    {
        // Not this rule's subject: without durable retention KEEP_ALL bounds
        // undelivered samples only, which is what the policy reads like.
        why = "not TRANSIENT_LOCAL; rule does not apply";
        return true;
    }
    if (qos.keepAll)
    {
        why = "TRANSIENT_LOCAL + KEEP_ALL: delivered samples are retained "
              "forever, so max_samples_per_instance becomes a lifetime write "
              "budget and write() number max_samples_per_instance + 1 fails "
              "RETCODE_TIMEOUT (S-012)";
        return false;
    }
    if (!qos.keepLast)
    {
        why = "history.kind is neither KEEP_ALL nor KEEP_LAST";
        return false;
    }
    if (qos.depth < 0)
    {
        why = "KEEP_LAST with no explicit history.depth: the depth is then "
              "whatever get_default_datawriter_qos left behind (1), and a "
              "not-yet-delivered request can be silently replaced";
        return false;
    }
    if (qos.depth < kMaxOutstandingPerInstance)
    {
        why = "history.depth is below the protocol's maximum outstanding "
              "exchanges per instance, so KEEP_LAST could evict an "
              "UNDELIVERED sample -- an undetectable lost request";
        return false;
    }
    if (qos.maxPerInstance >= 0 && qos.depth > qos.maxPerInstance)
    {
        why = "history.depth exceeds max_samples_per_instance: DDS rejects "
              "that pair as an inconsistent policy";
        return false;
    }
    why = "sound";
    return true;
}

std::string readFile(const std::string& path)
{
    std::ifstream input(path.c_str(), std::ios::binary);
    if (!input)
    {
        std::cout << "FAIL  unreadable source file: " << path << "\n";
        g_Failures++;
        return std::string();
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

/** True when `line` is inside a // comment prefix of itself. */
bool isCommentLine(const std::string& line)
{
    const std::size_t first = line.find_first_not_of(" \t");
    return first != std::string::npos && line.compare(first, 2, "//") == 0;
}

long assignedNumber(const std::string& line)
{
    const std::size_t eq = line.find('=');
    if (eq == std::string::npos)
    {
        return -1;
    }
    // the number as written, its sign included: -16 is read as -16, never as 16
    const std::size_t start = line.find_first_not_of(" \t", eq + 1U);
    if (start == std::string::npos)
    {
        return -1;
    }
    char* end = nullptr;
    const long value = std::strtol(line.c_str() + start, &end, 10);
    if (end == line.c_str() + start)
    {
        return -1;   // not a number literal at the start of the assignment
    }
    return value;
}

/**
 * Read the QoS composition a site applies to `variable`.
 *
 * Assignments to one QoS variable are contiguous-ish within a setup block, so
 * a whole-file scan for `<variable>.<policy>` is enough and does not depend on
 * line numbers, which is the point -- this must keep working when the sites
 * move. Comment lines are skipped so that an explanation naming KEEP_ALL as
 * the thing that is wrong is not mistaken for the code.
 */
WriterQos readSite(const std::string& file, const std::string& variable)
{
    WriterQos qos;
    qos.site = file;
    qos.variable = variable;

    const std::string text = readFile(sourceDirectory() + "/" + file);
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line))
    {
        if (isCommentLine(line) || line.find(variable + ".") == std::string::npos)
        {
            continue;
        }
        if (line.find("durability.kind") != std::string::npos &&
            line.find("TRANSIENT_LOCAL_DURABILITY_QOS") != std::string::npos)
        {
            qos.transientLocal = true;
        }
        if (line.find("history.kind") != std::string::npos)
        {
            qos.keepAll  = line.find("KEEP_ALL_HISTORY_QOS")  != std::string::npos;
            qos.keepLast = line.find("KEEP_LAST_HISTORY_QOS") != std::string::npos;
        }
        if (line.find("history.depth") != std::string::npos)
        {
            qos.depth = assignedNumber(line);
        }
        if (line.find("resource_limits.max_samples_per_instance") != std::string::npos)
        {
            qos.maxPerInstance = assignedNumber(line);
        }
    }
    return qos;
}

void checkSite(const WriterQos& qos)
{
    const std::string tag = qos.site + " (" + qos.variable + ")";

    check(qos.transientLocal, tag + ": durability is TRANSIENT_LOCAL");
    check(!qos.keepAll,       tag + ": history is NOT KEEP_ALL");
    check(qos.keepLast,       tag + ": history is KEEP_LAST");
    check(qos.depth == 16,    tag + ": history.depth == 16");
    check(qos.maxPerInstance == 64,
          tag + ": max_samples_per_instance == 64");
    check(qos.depth >= 0 && qos.maxPerInstance >= 0 && qos.depth <= qos.maxPerInstance,
          tag + ": history.depth <= max_samples_per_instance (QoS consistency)");

    std::string why;
    const bool sound = isRequestReplyWriterQosSound(qos, why);
    check(sound, tag + ": composition is sound -- " + why);
}

}  // namespace

int main()
{
    std::cout << "pf_RequestReplyWriterQos_Tests -- the request/reply writers' QoS\n\n";

    // The FOUR request/reply WRITER sites, six writers, four topics.
    //
    //   App_Rmp_Service.cpp              REDUCED_COSTS, RESOURCE_ALLOCATION
    //   App_Subprob_Service.cpp          SUBPROB_SOLUTION, RESOURCE_RESPONSE
    //   pf_RmpService_Solver_Manager.cpp SUBPROB_SOLUTION  (the mid's upward reply)
    //   pf_RmpService_Solver_Manager.cpp RESOURCE_RESPONSE (the mid's certificate)
    //
    // All of them must be sound: correcting one only MOVES the wall to the next
    // writer in the exchange, which is exactly what the diagnosis measured
    // when it raised the master's limit alone.
    //
    // THE FOURTH SITE is the upward resource face's.
    // It is a hand-copy of the leaf's RESOURCE_RESPONSE writer, held by a MID
    // instead of a leaf, and it is pinned here for the reason the other three
    // are: a hand-copy is exactly the kind of site that drifts back, and the
    // wall it would move to is the one no lane exercises yet.
    const WriterQos master   = readSite("App_Rmp_Service.cpp", "dw_qos_priority");
    const WriterQos leaf     = readSite("App_Subprob_Service.cpp", "dw_qos_priority");
    const WriterQos mid      = readSite("pf_RmpService_Solver_Manager.cpp", "midWriterQos");
    const WriterQos midCert  =
        readSite("pf_RmpService_Solver_Manager.cpp", "midResponseWriterQos");

    checkSite(master);
    checkSite(leaf);
    checkSite(mid);
    checkSite(midCert);

    // The sites are hand-copies of one another, so pin that they still agree.
    // This is the drift the diagnosis called out as a standing risk.
    check(master.keepLast == leaf.keepLast && leaf.keepLast == mid.keepLast &&
          mid.keepLast == midCert.keepLast &&
          master.depth == leaf.depth && leaf.depth == mid.depth &&
          mid.depth == midCert.depth &&
          master.maxPerInstance == leaf.maxPerInstance &&
          leaf.maxPerInstance == mid.maxPerInstance &&
          mid.maxPerInstance == midCert.maxPerInstance,
          "the four writer sites carry the SAME composition (no drift)");

    // The rule itself, exercised in both directions, so that a change which
    // merely relaxed the predicate to make the sites pass would be caught.
    {
        std::string why;
        WriterQos wasBroken;
        wasBroken.transientLocal = true;
        wasBroken.keepAll = true;
        wasBroken.maxPerInstance = 64;
        check(!isRequestReplyWriterQosSound(wasBroken, why),
              "the TRANSIENT_LOCAL + KEEP_ALL composition is REJECTED by the rule");

        WriterQos tooShallow;
        tooShallow.transientLocal = true;
        tooShallow.keepLast = true;
        tooShallow.depth = 1;
        tooShallow.maxPerInstance = 64;
        check(!isRequestReplyWriterQosSound(tooShallow, why),
              "KEEP_LAST(1) is REJECTED: it can drop an undelivered request");

        WriterQos inconsistent;
        inconsistent.transientLocal = true;
        inconsistent.keepLast = true;
        inconsistent.depth = 128;
        inconsistent.maxPerInstance = 64;
        check(!isRequestReplyWriterQosSound(inconsistent, why),
              "depth > max_samples_per_instance is REJECTED (inconsistent policy)");

        WriterQos fixed;
        fixed.transientLocal = true;
        fixed.keepLast = true;
        fixed.depth = 16;
        fixed.maxPerInstance = 64;
        check(isRequestReplyWriterQosSound(fixed, why),
              "the composition KEEP_LAST(16)/64 is ACCEPTED");
    }

    std::cout << "\n" << (g_Checks - g_Failures) << "/" << g_Checks
              << " checks passed\n";
    return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
