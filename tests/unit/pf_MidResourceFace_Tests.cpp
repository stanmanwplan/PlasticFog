//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE UPWARD RESOURCE FACE, over the real wire.
//
// WHAT THIS FILE PROVES, AND WHY IT IS A DDS TEST AND NOT A UNIT TEST.
//
// pf_BendersCertificate_Tests proves the child-master CERTIFICATE IN PROCESS:
// a cut read off a converged continuous Benders master's row duals,
// fail-closed against an integer master. This file proves its TRANSPORT --
// the RESOURCE_ALLOCATION reader and the RESOURCE_RESPONSE writer, linked into
// the MASTER service so a Benders mid can hear its parent and answer it --
// and a transport claim that is not measured over a transport is not a claim.
//
// So this target brings up a real OpenDDS participant, creates BOTH ends of
// both resource topics with the QoS the two services actually use, and puts
// the certificate through them:
//
//   T1  an allocation the parent's pf_ResourceAllocation_Writer publishes
//       arrives at the mid's pf_ResourceAllocation_Reader -- the class
//       pf_RmpService links for its mid face -- with every routing key and
//       every byte of payloadJson intact.
//
//   T2  the RECEIVED bytes, decoded, are what certify() consumes: the
//       certificate built from the wire-delivered allocation is byte-identical
//       to the certificate built from the local one. The wire changed nothing
//       the arithmetic depends on.
//
//   T3  that certificate, published by the mid's pf_ResourceResponse_Writer --
//       the other class pf_RmpService links for it -- arrives at the parent's
//       pf_ResourceResponse_Reader byte-faithfully, with the request's identity
//       echoed and the typed feasible/quality fields carried.
//
//   T4  the whole loop, round after round: a real parent pf_BendersMaster runs
//       its campaign with every allocation going DOWN the wire and every
//       certificate coming back UP it, and converges to 2.5 at g1 = 0.5 --
//       the in-process number, reached this time through the face. This is the
//       tie between the two files, and it is the reason the loop is driven by
//       pf_BendersMaster rather than by a script: what must be shown is that a
//       PARENT needed nothing new to consume a mid's certificate off the wire.
//
// WHAT IT DOES NOT PROVE, deliberately. There is no document here and no
// service process: the mid side is this test holding the same two objects
// pf_RmpService_Solver_Manager::ensureMidResourceFaces() creates, not a running
// mid. A B-over-B document reaches the face through the builder's
// pf.mid.parent_paradigm stamp, and the builder admits such a mid only when
// midCertifiesToResourceParent() holds (pf_ProblemGraph_Builder.cpp); that
// path is asserted where such things are asserted -- in the corpus, not here.
//
// THE INSTANCE IS pf_BendersCertificate_Tests', COPIED. The mid master, the two
// recourse leaves and the root are the same models it builds, with the
// same numbers, so "the same cut proved in isolation" is a literal
// statement about the same instance and not a family resemblance. They are
// copied rather than shared for the reason that file copies its leaf from
// pf_BendersMaster_Tests: what is under test here is the TRANSPORT, and the
// arithmetic beside it must be the known-good one rather than a shared helper
// that could drift under both.

#include "tests/unit/pf_TestSleep.h"
#include "pf_Config.h"
#include "pf_Domain.h"
#include "pf_Participant.h"
#include "pf_Publisher.h"
#include "pf_Subscriber.h"
#include "pf_Topic.h"
#include "pf_FilteredTopic.h"

// The MASTER half -- what an RMP service has always had.
#include "pf_ResourceAllocation_Writer.h"
#include "pf_ResourceResponse_Reader.h"
// The CHILD half -- what pf_RmpService links so a MID can face
// both ways. Reused exactly as the leaf holds them; if either had needed a
// change to be held by a master, this include would not compile as it stands.
#include "pf_ResourceAllocation_Reader.h"
#include "pf_ResourceResponse_Writer.h"

#include "pf_ResourceEnvelope_Types.h"
#include "pf_BendersMaster.h"
#include "pf_BendersCuts.h"

#include <coin/OsiClpSolverInterface.hpp>
#include <coin/CoinPackedMatrix.hpp>
#include <coin/CoinPackedVector.hpp>

#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace
{

int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    if (!condition) { std::printf("FAIL: %s\n", what.c_str()); ++g_Failures; }
    else            { std::printf("PASS: %s\n", what.c_str()); }
}

void checkNear(double actual, double expected, double tolerance, const std::string& what)
{
    if (!(std::fabs(actual - expected) <= tolerance))
    {
        std::printf("FAIL: %s (expected %.12g, got %.12g)\n", what.c_str(), expected, actual);
        ++g_Failures;
    }
    else
    {
        std::printf("PASS: %s (%.12g)\n", what.c_str(), actual);
    }
}

const double kInf = 1.0e30;

// The two service ids this test plays. They are arbitrary but must differ: the
// mid's content filter is subprobServiceId=<mid>, the parent's is
// rmpServiceId=<parent>, and equal ids would let each face hear itself -- which
// is the exact hazard ensureMidResourceFaces()'s filter comment addresses.
const unsigned long long kParentServiceId = 90210ULL;
const unsigned long long kMidServiceId    = 90211ULL;
const unsigned long long kParentRmpId     = 7001ULL;
const unsigned long long kMidSubprobId    = 7002ULL;

//======================================================================
//  THE INSTANCE -- pf_BendersCertificate_Tests', verbatim.
//======================================================================

enum { C_G1 = 0, C_X1 = 1, C_X2 = 2, C_X3 = 3, C_G2 = 4, C_THETA = 5, C_MID_COLS = 6 };

/** The mid master: continuous, clp-bindable, epigraph charged at exactly 1. */
std::string writeMidMaster(const char* path)
{
    OsiClpSolverInterface builder;

    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, C_MID_COLS);
    { CoinPackedVector r; r.insert(C_X1, 1.0); r.insert(C_X2, 1.0); r.insert(C_X3, 1.0);
      matrix.appendRow(r); }
    { CoinPackedVector r; r.insert(C_X1, 1.0); matrix.appendRow(r); }
    { CoinPackedVector r; r.insert(C_X2, 1.0); matrix.appendRow(r); }
    { CoinPackedVector r; r.insert(C_X3, 1.0); matrix.appendRow(r); }
    { CoinPackedVector r; r.insert(C_X2, 1.0); r.insert(C_X3, 1.0); r.insert(C_G1, -1.0);
      matrix.appendRow(r); }
    { CoinPackedVector r; r.insert(C_G2, 1.0); r.insert(C_X3, -1.0); matrix.appendRow(r); }
    { CoinPackedVector r; r.insert(C_THETA, 1.0); matrix.appendRow(r); }

    const double columnLower[C_MID_COLS] = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };
    const double columnUpper[C_MID_COLS] = { kInf, kInf, kInf, kInf, kInf, kInf };
    const double objective[C_MID_COLS]   = { 0.0, 0.0, 8.0, 1.0, 0.0, 1.0 };
    const double rowLower[7] = { -kInf, -kInf, -kInf, -kInf, 0.0, 0.0, 0.0 };
    const double rowUpper[7] = {   1.0,   1.0,   1.0,   1.0, 0.0, 0.0, kInf };

    builder.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    builder.setObjSense(1.0);
    builder.setIntParam(OsiNameDiscipline, 1);
    builder.setColName(C_G1, "g1");
    builder.setColName(C_X1, "x1");
    builder.setColName(C_X2, "x2");
    builder.setColName(C_X3, "x3");
    builder.setColName(C_G2, "g2");
    builder.setColName(C_THETA, "pf_theta");
    builder.setRowName(0, "mid_pick");
    builder.setRowName(1, "x1_cap");
    builder.setRowName(2, "x2_cap");
    builder.setRowName(3, "x3_cap");
    builder.setRowName(4, "link_g1");
    builder.setRowName(5, "link_g2");
    builder.setRowName(6, "theta_floor");

    builder.writeMps(path, "mps", 0.0);
    return std::string(path) + ".mps";
}

/** The root master: min 3 g1 + pf_theta, g1 real in [0,1]. */
std::string writeRootMaster(const char* path)
{
    OsiClpSolverInterface builder;

    CoinPackedMatrix matrix(false, 0, 0);
    matrix.setDimensions(0, 2);
    { CoinPackedVector r; r.insert(0, 1.0); matrix.appendRow(r); }
    { CoinPackedVector r; r.insert(1, 1.0); matrix.appendRow(r); }

    const double columnLower[2] = { 0.0, 0.0 };
    const double columnUpper[2] = { 1.0, kInf };
    const double objective[2]   = { 3.0, 1.0 };
    const double rowLower[2]    = { -kInf, 0.0 };
    const double rowUpper[2]    = {   1.0, kInf };

    builder.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
    builder.setObjSense(1.0);
    builder.setIntParam(OsiNameDiscipline, 1);
    builder.setColName(0, "g1");
    builder.setColName(1, "pf_theta");
    builder.setRowName(0, "g1_cap");
    builder.setRowName(1, "theta_floor");

    builder.writeMps(path, "mps", 0.0);
    return std::string(path) + ".mps";
}

/** One recourse leaf, answered exactly as pf_SubprobService answers. */
class RecourseLeaf
{
public:
    RecourseLeaf(const std::string& ownName, const std::string& linkName,
                 double gain, double need, double cap)
    {
        CoinPackedMatrix matrix(false, 0, 0);
        matrix.setDimensions(0, 2);
        { CoinPackedVector r; r.insert(0, 1.0); r.insert(1, gain); matrix.appendRow(r); }
        { CoinPackedVector r; r.insert(0, 1.0); matrix.appendRow(r); }

        const double columnLower[2] = { 0.0, 0.0 };
        const double columnUpper[2] = { kInf, kInf };
        const double objective[2]   = { 1.0, 0.0 };
        const double rowLower[2]    = { need, -kInf };
        const double rowUpper[2]    = { kInf,   cap };

        m_Solver.loadProblem(matrix, columnLower, columnUpper, objective, rowLower, rowUpper);
        m_Solver.setObjSense(1.0);
        m_Solver.messageHandler()->setLogLevel(0);

        m_NameToColumn[ownName] = 0;
        m_NameToColumn[linkName] = 1;
        m_LinkingNames.push_back(linkName);

        pf_BuildLinkingSystem(m_Solver, m_LinkingNames, m_NameToColumn, m_System, m_RowSense);
    }

    bool answer(const pf_AllocationPayload& allocation,
                pf_CutPayload& payload, bool& feasible, double& quality)
    {
        std::vector<pf_SavedColumnBound> saved;
        if (!pf_FixVariablesByAllocation(m_Solver, allocation, m_NameToColumn, saved))
        {
            return false;
        }

        if (m_Solved) m_Solver.resolve(); else { m_Solver.initialSolve(); m_Solved = true; }

        bool ok = true;
        if (m_Solver.isProvenPrimalInfeasible())
        {
            feasible = false;
            std::vector<double> ray;
            pf_Cut cut;
            pf_RayOrientation orientation;
            // As the service's leaf does: oriented by what it certifies, constructed where the ray certifies
            // nothing, and stamped.
            if (pf_FarkasRayFromSolver(m_Solver, m_RowSense, ray)
                && pf_MakeCertifiedFeasibilityCut(m_Solver, m_System, ray, m_RowSense, allocation, cut, orientation))
            {
                payload = pf_CutPayload();
                payload.kind = pf_CutKind::Feasibility;
                payload.cut = cut;
                pf_StampCertificate(payload, orientation);
                quality = pf_CutViolationAt(cut, allocation);
            }
            else ok = false;
        }
        else if (m_Solver.isProvenOptimal())
        {
            feasible = true;
            quality = m_Solver.getObjValue();
            std::vector<double> duals;
            if (pf_RowDualsFromSolver(m_Solver, m_RowSense, duals))
            {
                if (!pf_MakeOptimalityCut(m_System, duals, m_Solver.getObjValue(), payload))
                {
                    ok = false;
                }
                // The leaf NEVER skips against the master's epigraph, which stands for the TOTAL of
                // every child's recourse: this double sends its cut every round it solves to
                // optimality, as the service does, and the master's aggregate -- formed only when
                // every child gave its term -- decides.
            }
            else ok = false;
        }
        else ok = false;

        pf_RestoreColumnBounds(m_Solver, saved);
        return ok;
    }

private:
    OsiClpSolverInterface m_Solver;
    std::map<std::string, int> m_NameToColumn;
    std::vector<std::string> m_LinkingNames;
    pf_LinkingSystem m_System;
    std::vector<char> m_RowSense;
    bool m_Solved = false;
};

struct MidResult
{
    bool certified = false;
    std::string refusal;
    pf_CutPayload payload;
    bool feasible = false;
    double quality = 0.0;
    pf_SolveStatus midStatus = pf_SolveStatus::Unknown;
};

/**
 * The certification, called exactly as runMidBendersCertification() calls
 * it: canCertify() FIRST, then pin, then the loop to convergence, then
 * certify(), then restore. The production body adds the objective-semantics
 * refusal and the transport around it; the arithmetic is these five calls.
 */
MidResult runMidAndCertify(const std::string& midMpsPath,
                           const pf_AllocationPayload& fromParent)
{
    MidResult result;

    pf_BendersConfig config;
    config.masterMpsPath = midMpsPath;
    config.engine = "clp";
    config.convergenceTolerance = 1.0e-6;
    config.iterationLimit = 0;

    pf_BendersChild leafA;
    leafA.index = 0; leafA.nodeId = "leaf_a";
    leafA.couplingNames.push_back("g1");
    pf_BendersChild leafB;
    leafB.index = 1; leafB.nodeId = "leaf_b";
    leafB.couplingNames.push_back("g2");
    config.children.push_back(leafA);
    config.children.push_back(leafB);

    pf_BendersMaster mid;
    if (!mid.setup(config)) { result.refusal = "the child master did not set up"; return result; }

    std::string whyNot;
    if (!mid.canCertify(whyNot)) { result.refusal = whyNot; return result; }

    if (!mid.fixParentAllocation(fromParent))
    {
        result.refusal = "the parent allocation could not be fixed";
        return result;
    }

    RecourseLeaf a("xa", "g1", 3.0, 2.0, 1.0);
    RecourseLeaf b("xb", "g2", 2.0, 1.0, 1.0);
    std::vector<pf_AllocationPayload> pending(2);

    pf_BendersOutcome outcome;
    const pf_Status ran = mid.run(
        [&pending](const pf_BendersChild& child, unsigned long,
                   const pf_AllocationPayload& allocation) -> bool
        { pending[static_cast<std::size_t>(child.index)] = allocation; return true; },
        [&a, &b, &pending](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        {
            responses.clear();
            for (int index = 0; index < 2; ++index)
            {
                pf_BendersResponse response;
                response.childIndex = index;
                RecourseLeaf& leaf = (index == 0) ? a : b;
                response.answered = leaf.answer(pending[static_cast<std::size_t>(index)],
                                                response.payload,
                                                response.subproblemFeasible,
                                                response.qualityMetric);
                responses.push_back(response);
            }
            return true;
        },
        []() {},
        [](const std::string&) {},
        outcome);

    result.midStatus = outcome.status;
    if (!ran)
    {
        result.refusal = "the child master's campaign failed";
        mid.restoreParentAllocation();
        return result;
    }

    // ONLY Optimal AND Infeasible CERTIFY -- the production rule, applied here
    // so the test cannot pass on a certificate the service would have refused.
    if (outcome.status != pf_SolveStatus::Optimal &&
        outcome.status != pf_SolveStatus::Infeasible)
    {
        result.refusal = "the campaign did not converge";
        mid.restoreParentAllocation();
        return result;
    }

    std::vector<std::string> parentLinking;
    for (std::size_t index = 0U; index < fromParent.values.size(); ++index)
    {
        parentLinking.push_back(fromParent.values[index].name);
    }

    const pf_Status certified =
        mid.certify(parentLinking, result.payload, result.feasible, result.quality);
    result.certified = static_cast<bool>(certified);
    if (!certified && certified.error().has_value())
    {
        result.refusal = certified.error()->message;
    }

    mid.restoreParentAllocation();
    return result;
}

//======================================================================
//  THE FACE -- both ends of both topics, with the services' own QoS.
//======================================================================

/** A mailbox a DDS sink fills and the test thread waits on. */
template <typename T>
class Mailbox
{
public:
    void post(const T& item)
    {
        {
            const std::lock_guard<std::mutex> lock(m_Mutex);
            m_Items.push_back(item);
        }
        m_Signal.notify_all();
    }

    /** Waits for one more item than already taken. False on timeout. */
    bool waitFor(std::size_t count, int seconds)
    {
        std::unique_lock<std::mutex> lock(m_Mutex);
        return m_Signal.wait_for(lock, std::chrono::seconds(seconds),
                                 [this, count] { return m_Items.size() >= count; });
    }

    std::size_t size()
    {
        const std::lock_guard<std::mutex> lock(m_Mutex);
        return m_Items.size();
    }

    T at(std::size_t index)
    {
        const std::lock_guard<std::mutex> lock(m_Mutex);
        return m_Items[index];
    }

private:
    std::mutex m_Mutex;
    std::condition_variable m_Signal;
    std::vector<T> m_Items;
};

/**
 * Blocks until a writer has matched at least one reader.
 *
 * Discovery is asynchronous, and a sample written before the match is a sample
 * the DataReader never sees on a TRANSIENT_LOCAL writer only if the durable history
 * has already been trimmed -- which under KEEP_LAST(16) it can be. Waiting for
 * the match is what makes this test's failures mean "the face is wrong" rather
 * than "discovery had not finished".
 */
bool waitForMatch(DDS::DataWriter_ptr writer, int seconds)
{
    for (int tick = 0; tick < seconds * 20; ++tick)
    {
        DDS::PublicationMatchedStatus status;
        if (writer->get_publication_matched_status(status) == DDS::RETCODE_OK
            && status.current_count >= 1)
        {
            return true;
        }
        pf_TestSleepFor(std::chrono::milliseconds(50));
    }
    return false;
}

/**
 * Everything ensureMidResourceFaces() creates on the mid, and everything
 * App_Rmp_Service creates on the parent, in one process.
 *
 * The QoS below is copied FIELD FOR FIELD from those two sites, and that is
 * half of what this test measures: an incompatible pairing (a KEEP_ALL writer
 * against this reader, an offered liveliness lease longer than the requested
 * one) does not fail loudly at either end -- the entities simply never match
 * and no sample ever flows. waitForMatch() below turns that into a failure with
 * a name.
 */
class ResourceFacePair
{
public:
    bool bringUp(int argc, ACE_TCHAR** argv)
    {
        m_Domain.setDomain(411);
        if (m_Participant.setParticipant(&m_Domain, argc, argv) != 0) return false;
        if (m_Publisher.setPublisher(&m_Participant) != 0) return false;
        if (m_Subscriber.setSubscriber(&m_Participant) != 0) return false;

        m_AllocationTopic.setTopic(&m_Participant, pf_Topic::pfTopicType::RESOURCE_ALLOCATION);
        m_ResponseTopic.setTopic(&m_Participant, pf_Topic::pfTopicType::RESOURCE_RESPONSE);

        //---- QoS: App_Rmp_Service's dw_qos_priority, field for field --------
        DDS::DataWriterQos allocationWriterQos;
        m_Publisher.getPublisher()->get_default_datawriter_qos(allocationWriterQos);
        allocationWriterQos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;
        DDS::TransportPriorityQosPolicy priority;
        priority.value = pf_TransportPriority();   // the product's: 0 (pf_Config.h)
        allocationWriterQos.transport_priority = priority;
        allocationWriterQos.history.kind = DDS::KEEP_LAST_HISTORY_QOS;
        allocationWriterQos.history.depth = 16;
        allocationWriterQos.resource_limits.max_samples_per_instance = 64;
        allocationWriterQos.liveliness.kind = DDS::AUTOMATIC_LIVELINESS_QOS;
        allocationWriterQos.liveliness.lease_duration.sec = 5;
        allocationWriterQos.liveliness.lease_duration.nanosec = 0;

        if (m_AllocationWriter.setWriter(&m_Participant, &m_AllocationTopic,
                                         &m_Publisher, allocationWriterQos) != 0)
        {
            return false;
        }

        //---- the mid's allocation reader: ensureMidResourceFaces()'s QoS ----
        m_MidAllocationTopic.setContentFilteredTopic(
            &m_Participant, &m_AllocationTopic,
            "subprobServiceId=" + std::to_string(kMidServiceId),
            "MidRmpService_ResourceAllocation_Filtered");

        DDS::DataReaderQos allocationReaderQos;
        m_Subscriber.getSubscriber()->get_default_datareader_qos(allocationReaderQos);
        allocationReaderQos.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
        allocationReaderQos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;
        allocationReaderQos.history.kind = DDS::KEEP_ALL_HISTORY_QOS;
        allocationReaderQos.resource_limits.max_samples_per_instance = 64;
        allocationReaderQos.liveliness.kind = DDS::AUTOMATIC_LIVELINESS_QOS;
        allocationReaderQos.liveliness.lease_duration.sec = 15;
        allocationReaderQos.liveliness.lease_duration.nanosec = 0;

        if (m_MidAllocationReader.setReader(
                &m_Participant, &m_MidAllocationTopic, &m_Subscriber,
                [this](const pf_AllocationSnapshot& incoming) { allocations.post(incoming); },
                kMidServiceId, allocationReaderQos) != 0)
        {
            return false;
        }

        //---- the mid's response writer: ensureMidResourceFaces()'s QoS ------
        //
        // KEEP_LAST(16). KEEP_ALL here would reintroduce the
        // lifetime write budget per instance.
        DDS::DataWriterQos responseWriterQos;
        m_Publisher.getPublisher()->get_default_datawriter_qos(responseWriterQos);
        responseWriterQos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;
        responseWriterQos.transport_priority = priority;
        responseWriterQos.history.kind = DDS::KEEP_LAST_HISTORY_QOS;
        responseWriterQos.history.depth = 16;
        responseWriterQos.resource_limits.max_samples_per_instance = 64;
        responseWriterQos.liveliness.kind = DDS::AUTOMATIC_LIVELINESS_QOS;
        responseWriterQos.liveliness.lease_duration.sec = 5;
        responseWriterQos.liveliness.lease_duration.nanosec = 0;

        if (m_MidResponseWriter.setWriter(&m_Participant, &m_ResponseTopic,
                                          &m_Publisher, responseWriterQos) != 0)
        {
            return false;
        }

        //---- the parent's response reader: App_Rmp_Service's QoS ------------
        m_ParentResponseTopic.setContentFilteredTopic(
            &m_Participant, &m_ResponseTopic,
            "rmpServiceId=" + std::to_string(kParentServiceId),
            "Topic_ResourceResponse_Filtered");

        DDS::DataReaderQos responseReaderQos;
        m_Subscriber.getSubscriber()->get_default_datareader_qos(responseReaderQos);
        responseReaderQos.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
        responseReaderQos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;
        responseReaderQos.history.kind = DDS::KEEP_ALL_HISTORY_QOS;
        responseReaderQos.resource_limits.max_samples_per_instance = 64;
        responseReaderQos.liveliness.kind = DDS::AUTOMATIC_LIVELINESS_QOS;
        responseReaderQos.liveliness.lease_duration.sec = 15;
        responseReaderQos.liveliness.lease_duration.nanosec = 0;

        if (m_ParentResponseReader.setReader(
                &m_Participant, &m_ParentResponseTopic, &m_Subscriber,
                [this](const pf_ResponseSnapshot& incoming) { responses.post(incoming); },
                kParentServiceId, responseReaderQos) != 0)
        {
            return false;
        }

        pfMessenger::RESOURCE_ALLOCATIONDataWriter_var allocationWriter =
            m_AllocationWriter.getWriter();
        pfMessenger::RESOURCE_RESPONSEDataWriter_var responseWriter =
            m_MidResponseWriter.getWriter();
        if (CORBA::is_nil(allocationWriter.in()) || CORBA::is_nil(responseWriter.in()))
        {
            return false;
        }
        return waitForMatch(allocationWriter.in(), 30)
            && waitForMatch(responseWriter.in(), 30);
    }

    /** The parent's publishAllocation(), sample for sample. */
    bool publishAllocation(unsigned long round, const pf_AllocationPayload& allocation)
    {
        pfMessenger::RESOURCE_ALLOCATION sample;
        sample.rmpId            = kParentRmpId;
        sample.rmpServiceId     = kParentServiceId;
        sample.subprobId        = kMidSubprobId;
        sample.subprobServiceId = kMidServiceId;
        sample.iterCount        = static_cast<CORBA::ULong>(round);
        sample.searchNodeId     = 0ULL;
        sample.payloadKind      = PF_PAYLOAD_KIND_ALLOCATION;
        const std::string json  = allocation.serialize();
        sample.payloadJson      = json.c_str();

        pfMessenger::RESOURCE_ALLOCATIONDataWriter_var writer = m_AllocationWriter.getWriter();
        return writer->write(sample, DDS::HANDLE_NIL) == DDS::RETCODE_OK;
    }

    /** The mid's actionMidPackageCutForParent(), sample for sample. */
    bool publishCertificate(unsigned long round, const pf_CutPayload& cut,
                            bool feasible, double quality)
    {
        pfMessenger::RESOURCE_RESPONSE sample;
        sample.rmpId              = kParentRmpId;
        sample.rmpServiceId       = kParentServiceId;
        sample.subprobId          = kMidSubprobId;
        sample.subprobServiceId   = kMidServiceId;
        sample.iterCount          = static_cast<CORBA::ULong>(round);
        sample.searchNodeId       = 0ULL;
        sample.payloadKind        = cut.payloadKind();
        const std::string json    = cut.serialize();
        sample.payloadJson        = json.c_str();
        sample.subproblemFeasible = feasible;
        sample.qualityMetric      = quality;

        pfMessenger::RESOURCE_RESPONSEDataWriter_var writer = m_MidResponseWriter.getWriter();
        return writer->write(sample, DDS::HANDLE_NIL) == DDS::RETCODE_OK;
    }

    /** The parent's exact-round drop, armed as collectResourceResponses arms it. */
    void collectingRound(unsigned long round)
    {
        pf_ResourceResponse_Listener* const listener = m_ParentResponseReader.listener();
        if (listener != nullptr) listener->setCollectingIteration(round);
    }

    /**
     * DELETE THE PARTICIPANT AND NOTHING ELSE, the pf_Conductor_Supervisor_Tests
     * discipline.
     *
     * delete_contained_entities() releases the DataReaders -- and with them the
     * listener references DDS holds -- while this object is still alive, which
     * is what stops a receive thread from calling a sink whose captures have
     * gone. Without it the process aborted at static destruction with "pure
     * virtual method called" AFTER every check had passed, which is a failure
     * that says nothing about the face.
     *
     * TheServiceParticipant->shutdown() is deliberately NOT called here: it is
     * the process-global, one-way call, made once at the end of main.
     */
    void tearDown()
    {
        m_Participant.deleteParticipant();
    }

    /**
     * T5: THE PARTICIPANT'S TEARDOWN DELETES THE
     * CONTENT-FILTERED TOPICS, in the order OpenDDS requires. OpenDDS's
     * delete_contained_entities() does not delete them, and it refuses to
     * delete one a reader still uses. This face holds two, each with a reader.
     * Counted: the refusals of pf_Participant::deleteFilteredTopics() while
     * the DataReaders live, then after delete_contained_entities() has taken the
     * DataReaders, and how many of the two are still found by name; then the
     * participant is deleted, as tearDown() does.
     */
    struct FilteredTopicTeardown
    {
        int refusedWithReaders = -1;
        int refusedAfterReaders = -1;
        int stillFound = -1;
    };
    FilteredTopicTeardown tearDownCountingFilteredTopics()
    {
        FilteredTopicTeardown result;
        result.refusedWithReaders = m_Participant.deleteFilteredTopics();
        DDS::DomainParticipant_var participant = m_Participant.getDdsParticipant_var();
        participant->delete_contained_entities();
        result.refusedAfterReaders = m_Participant.deleteFilteredTopics();
        result.stillFound = 0;
        for (const char* name : {"MidRmpService_ResourceAllocation_Filtered",
                                 "Topic_ResourceResponse_Filtered"})
        {
            DDS::TopicDescription_var found = participant->lookup_topicdescription(name);
            if (!CORBA::is_nil(found.in())) ++result.stillFound;
        }
        m_Participant.deleteParticipant();
        return result;
    }

    Mailbox<pf_AllocationSnapshot> allocations;
    Mailbox<pf_ResponseSnapshot>   responses;

private:
    pf_Domain     m_Domain;
    pf_Participant m_Participant;
    pf_Publisher  m_Publisher;
    pf_Subscriber m_Subscriber;

    pf_Topic         m_AllocationTopic;
    pf_Topic         m_ResponseTopic;
    pf_FilteredTopic m_MidAllocationTopic;
    pf_FilteredTopic m_ParentResponseTopic;

    pf_ResourceAllocation_Writer m_AllocationWriter;      // parent -> mid
    pf_ResourceAllocation_Reader m_MidAllocationReader;   // THE NEW MID HALF
    pf_ResourceResponse_Writer   m_MidResponseWriter;     // THE NEW MID HALF
    pf_ResourceResponse_Reader   m_ParentResponseReader;  // mid -> parent
};

pf_AllocationPayload allocationOf(const std::string& name, double value, double thetaUpper)
{
    pf_AllocationPayload allocation;
    pf_AllocationValue entry;
    entry.name = name;
    entry.value = value;
    allocation.values.push_back(entry);
    if (thetaUpper < kInf)
    {
        allocation.hasThetaUpperBound = true;
        allocation.thetaUpperBound = thetaUpper;
    }
    return allocation;
}

//======================================================================
//  THE RESOURCE MID'S PROJECTION.
//======================================================================
//
// runMidBendersCampaign() turns the inner loop's outcome into the column a
// resource mid hands its PRICE parent through pf_ProjectMidAllocation()
// (pf_BendersMaster.cpp), which this binary links. A projection that accepted
// IterationLimit and read every declared interface name the incumbent did not
// mention as 0.0 would return a column (measured: `returned=1 size=1 y=0`).
// The rule: no column without a feasible incumbent.

/** The two cases: the empty incumbent and a real y = 0 (the control). */
void runRv009Cases()
{
    std::printf("\n=== no column without a feasible incumbent\n");
    const std::set<std::string> interfaceNames{"y"};

    // The capped round-1 exit: a feasibility cut, then the cap. No round had
    // every child feasible, so the loop formed no incumbent.
    pf_BendersOutcome capped;
    capped.status = pf_SolveStatus::IterationLimit;
    capped.iterations = 1;
    capped.upperBound = std::numeric_limits<double>::infinity();
    std::vector<pf_ResultsVariable> column;
    const bool returned = pf_ProjectMidAllocation(capped, interfaceNames, column);
    std::printf("empty incumbent, iteration_limit -> returned=%d size=%zu y=%s\n",
                returned ? 1 : 0, column.size(),
                column.empty() ? "none" : std::to_string(column[0].value).c_str());
    check(!returned && column.empty(),
          "an empty incumbent at iteration_limit yields NO column (D10)");

    // The control: the loop DID find a feasible incumbent, and it is y = 0.
    pf_BendersOutcome feasibleZero;
    feasibleZero.status = pf_SolveStatus::Optimal;
    feasibleZero.iterations = 2;
    feasibleZero.upperBound = 0.0;
    pf_ResultsVariable y;
    y.name = "y";
    y.value = 0.0;
    feasibleZero.primalValues.push_back(y);
    const bool controlReturned = pf_ProjectMidAllocation(feasibleZero, interfaceNames, column);
    check(controlReturned && column.size() == 1U && column[0].name == "y" && column[0].value == 0.0,
          "control: a real feasible incumbent y = 0 is still a column");
}

} // namespace

//*****************************************************************
//*  MAIN                                                         *
//*****************************************************************

int main(int argc, ACE_TCHAR** argv)
{
    std::printf("=== pf_MidResourceFace: the upward resource face, over the wire\n");

    // The projection: pure, no DDS; first, so a bring-up failure cannot hide it.
    runRv009Cases();

    const std::string midMps  = writeMidMaster("pf_bob_p2_mid");
    const std::string rootMps = writeRootMaster("pf_bob_p2_root");

    // HEAP, AND DELETED ONLY AFTER THE TEARDOWN -- the services' own lifetime
    // discipline, copied for the reason they adopted it. An OpenDDS
    // DataReader holds a reference to its listener and may call into it from
    // a receive thread at any point before the participant is torn down, so a
    // listener whose owner has already been destroyed is a pure virtual call,
    // not a leak. Measured here as exactly that: the pair held on the stack
    // aborts at end of main with "pure virtual method called", after every
    // check has passed. So the pair is
    // freed at the end of main, after T5's teardown and the shutdown;
    // an early failure return below leaves it alive and makes no shutdown.
    ResourceFacePair* const face_ptr = new ResourceFacePair;
    ResourceFacePair& face = *face_ptr;
    if (!face.bringUp(argc, argv))
    {
        std::printf("FAIL: the resource face pair could not be brought up (DDS)\n");
        std::fflush(stdout);
        return 1;
    }
    std::printf("PASS: both ends of RESOURCE_ALLOCATION and RESOURCE_RESPONSE matched\n");
    std::fflush(stdout);

    //-----------------------------------------------------------------
    // T1 -- AN ALLOCATION GOES DOWN THE WIRE AND ARRIVES INTACT.
    //-----------------------------------------------------------------
    std::printf("\n=== T1: the parent's allocation reaches the mid's reader\n");

    const pf_AllocationPayload sent = allocationOf("g1", 0.5, kInf);
    const std::string sentJson = sent.serialize();

    check(face.publishAllocation(1UL, sent), "the parent published a RESOURCE_ALLOCATION");
    check(face.allocations.waitFor(1U, 30), "the mid's RESOURCE_ALLOCATION reader received it");

    if (face.allocations.size() < 1U)
    {
        std::printf("FAIL: nothing arrived; the remaining checks cannot run\n");
        std::fflush(stdout);
        face.tearDown();
        return 1;
    }

    const pf_AllocationSnapshot got = face.allocations.at(0U);
    check(got.rmpId == kParentRmpId,                    "rmpId survived the wire");
    check(got.rmpServiceId == kParentServiceId,         "rmpServiceId survived the wire");
    check(got.subprobId == kMidSubprobId,               "subprobId survived the wire");
    check(got.subprobServiceId == kMidServiceId,        "subprobServiceId survived the wire");
    check(got.iterCount == 1UL,                         "iterCount survived the wire");
    check(got.searchNodeId == 0ULL,                     "the reserved searchNodeId is echoed as 0");
    check(got.payloadKind == PF_PAYLOAD_KIND_ALLOCATION, "payloadKind is \"allocation\"");
    check(got.payloadJson == sentJson,
          "payloadJson is byte-identical to what the parent serialized");

    //-----------------------------------------------------------------
    // T2 -- THE RECEIVED BYTES ARE WHAT certify() CONSUMES.
    //-----------------------------------------------------------------
    std::printf("\n=== T2: the received allocation feeds certify()\n");

    pf_AllocationPayload decoded;
    const pf_Status parsed = pf_AllocationPayload::parse(got.payloadJson, decoded);
    check(static_cast<bool>(parsed), "the received payload decodes as pf.allocation.v1");
    check(static_cast<bool>(pf_ValidateAllocation(decoded)),
          "and it validates -- the two-call discipline the mid applies before it fixes");
    check(decoded.values.size() == 1U && decoded.values[0].name == "g1",
          "it names the column the parent couples on");
    checkNear(decoded.values.empty() ? -1.0 : decoded.values[0].value, 0.5, 1.0e-12,
              "with the value the parent fixed");

    const MidResult fromWire  = runMidAndCertify(midMps, decoded);
    const MidResult fromLocal = runMidAndCertify(midMps, sent);

    check(fromWire.certified,
          "the child master certifies the WIRE-DELIVERED allocation" +
              (fromWire.certified ? std::string() : (" (" + fromWire.refusal + ")")));
    check(fromLocal.certified, "and the locally-built one");
    check(fromWire.midStatus == pf_SolveStatus::Optimal,
          "the child master's campaign converged (only Optimal and Infeasible certify)");
    check(fromWire.payload.kind == pf_CutKind::Optimality,
          "the certificate is an OPTIMALITY cut");
    check(fromWire.payload.serialize() == fromLocal.payload.serialize(),
          "THE TIE: the certificate from the wire-delivered allocation is byte-identical "
          "to the one built in process for the same allocation");
    checkNear(fromWire.quality, fromLocal.quality, 1.0e-12,
              "and reports the same recourse cost");

    //-----------------------------------------------------------------
    // T3 -- THE CERTIFICATE COMES BACK UP THE WIRE.
    //-----------------------------------------------------------------
    std::printf("\n=== T3: the mid's certificate reaches the parent's reader\n");

    face.collectingRound(1UL);
    const std::string certJson = fromWire.payload.serialize();
    check(face.publishCertificate(1UL, fromWire.payload, fromWire.feasible, fromWire.quality),
          "the mid published a RESOURCE_RESPONSE");
    check(face.responses.waitFor(1U, 30), "the parent's RESOURCE_RESPONSE reader received it");

    if (face.responses.size() < 1U)
    {
        std::printf("FAIL: no certificate arrived; the remaining checks cannot run\n");
        std::fflush(stdout);
        face.tearDown();
        return 1;
    }

    const pf_ResponseSnapshot back = face.responses.at(0U);
    check(back.rmpId == kParentRmpId,             "the reply echoes the request's rmpId");
    check(back.rmpServiceId == kParentServiceId,  "and its rmpServiceId");
    check(back.subprobId == kMidSubprobId,        "and its subprobId");
    check(back.subprobServiceId == kMidServiceId, "and its subprobServiceId");
    check(back.iterCount == 1UL,                  "and its iterCount (the parent's stale guard)");
    check(back.searchNodeId == 0ULL,              "and the reserved searchNodeId, never re-minted");
    check(back.payloadKind == std::string(PF_PAYLOAD_KIND_OPTIMALITY_CUT),
          "payloadKind is \"optimality_cut\"");
    check(back.payloadJson == certJson,
          "payloadJson is byte-identical to the certificate the mid serialized");
    check(back.subproblemFeasible == fromWire.feasible,
          "the typed feasible flag travelled");
    checkNear(back.qualityMetric, fromWire.quality, 1.0e-12,
              "and the typed quality metric");

    pf_CutPayload received;
    check(static_cast<bool>(pf_CutPayload::parse(back.payloadJson, received)),
          "the parent decodes the received certificate as pf.cut.v1");
    check(static_cast<bool>(pf_ValidateCut(received)),
          "and it validates -- so the parent may install it as a row");
    check(received.serialize() == certJson,
          "and re-serializes to the same bytes: the round trip is lossless");

    //-----------------------------------------------------------------
    // T4 -- THE WHOLE LOOP, ROUND AFTER ROUND, THROUGH THE FACE.
    //-----------------------------------------------------------------
    std::printf("\n=== T4: a real parent campaign driven entirely over the face\n");

    pf_BendersConfig rootConfig;
    rootConfig.masterMpsPath = rootMps;
    rootConfig.engine = "clp";
    rootConfig.convergenceTolerance = 1.0e-6;
    rootConfig.iterationLimit = 60;

    pf_BendersChild midChild;
    midChild.index = 0; midChild.nodeId = "mid";
    midChild.couplingNames.push_back("g1");
    rootConfig.children.push_back(midChild);

    pf_BendersMaster root;
    if (!root.setup(rootConfig))
    {
        check(false, "the root master sets up");
        std::fflush(stdout);
        face.tearDown();
        return 1;
    }

    // Rounds start at 2: round 1 is spent above, and the mid's allocation
    // listener accepts only a STRICTLY NEWER iterCount per routing key. That is
    // not a workaround -- it is the watermark doing its job, and starting over
    // at 1 here is exactly the restarted count the producer-side monotonic counter
    // exists to prevent.
    unsigned long wireRound = 1UL;
    int roundsOverTheWire = 0;
    int wireFailures = 0;
    pf_AllocationPayload pending;

    pf_BendersOutcome rootOutcome;
    const pf_Status rootRan = root.run(
        [&pending](const pf_BendersChild&, unsigned long,
                   const pf_AllocationPayload& allocation) -> bool
        { pending = allocation; return true; },
        [&](unsigned long, std::vector<pf_BendersResponse>& responses) -> bool
        {
            responses.clear();

            ++wireRound;
            const std::size_t allocationsBefore = face.allocations.size();
            const std::size_t responsesBefore   = face.responses.size();

            // DOWN THE WIRE.
            if (!face.publishAllocation(wireRound, pending)) { ++wireFailures; return false; }
            if (!face.allocations.waitFor(allocationsBefore + 1U, 30)) { ++wireFailures; return false; }
            const pf_AllocationSnapshot arrived = face.allocations.at(allocationsBefore);

            // THE MID: decode what actually arrived, certify from it.
            pf_AllocationPayload midSees;
            if (!pf_AllocationPayload::parse(arrived.payloadJson, midSees)) { ++wireFailures; return false; }
            const MidResult certificate = runMidAndCertify(midMps, midSees);
            if (!certificate.certified) { ++wireFailures; return false; }

            // The same epigraph skip a leaf makes, so "no cut anywhere" stays a
            // reachable terminating condition.
            pf_CutPayload toSend = certificate.payload;
            if (certificate.feasible && midSees.hasThetaUpperBound
                && certificate.quality <= midSees.thetaUpperBound + 1.0e-9)
            {
                toSend = pf_CutPayload();
            }

            // UP THE WIRE.
            face.collectingRound(wireRound);
            if (!face.publishCertificate(wireRound, toSend,
                                         certificate.feasible, certificate.quality))
            {
                ++wireFailures;
                return false;
            }
            if (!face.responses.waitFor(responsesBefore + 1U, 30)) { ++wireFailures; return false; }
            const pf_ResponseSnapshot reply = face.responses.at(responsesBefore);

            // THE PARENT: nothing new. Decode the reply and hand it to the
            // campaign exactly as collectResourceResponses() hands a leaf's.
            pf_BendersResponse response;
            response.childIndex = 0;
            if (!pf_CutPayload::parse(reply.payloadJson, response.payload)) { ++wireFailures; return false; }
            response.answered           = true;
            response.subproblemFeasible = reply.subproblemFeasible;
            response.qualityMetric      = reply.qualityMetric;
            responses.push_back(response);

            ++roundsOverTheWire;
            return true;
        },
        []() {},
        [](const std::string&) {},
        rootOutcome);

    check(static_cast<bool>(rootRan), "the root campaign ran to completion over the face");
    check(wireFailures == 0, "every round completed its round trip");
    check(roundsOverTheWire >= 2, "the campaign took more than one round over the wire");
    check(rootOutcome.status == pf_SolveStatus::Optimal, "the root reports optimal");
    checkNear(rootOutcome.lowerBound, 2.5, 1.0e-6,
              "THE IN-PROCESS NUMBER, REACHED OVER THE WIRE: the root's optimum is 2.5");

    double g1 = -1.0;
    for (std::size_t index = 0U; index < rootOutcome.primalValues.size(); ++index)
    {
        if (rootOutcome.primalValues[index].name == "g1")
        {
            g1 = rootOutcome.primalValues[index].value;
        }
    }
    checkNear(g1, 0.5, 1.0e-6, "at g1 = 0.5, the allocation measured in process");

    // T5: the teardown and its content-filtered topics.
    const ResourceFacePair::FilteredTopicTeardown teardown = face.tearDownCountingFilteredTopics();
    check(teardown.refusedWithReaders == 2,
          "T5: both content-filtered topics are refused while their readers live");
    check(teardown.refusedAfterReaders == 0,
          "T5: both are deleted once delete_contained_entities() has taken the readers");
    check(teardown.stillFound == 0,
          "T5: neither is found by name afterwards");

    std::printf("\nrounds over the wire = %d, allocations delivered = %zu, "
                "certificates delivered = %zu\n",
                roundsOverTheWire, face.allocations.size(), face.responses.size());
    std::printf("%s\n", g_Failures == 0 ? "ALL CHECKS PASSED" : "THERE WERE FAILURES");

    // FLUSHED BEFORE THE PROCESS'S OWN TEARDOWN RUNS. stdout is block-buffered
    // into ctest's pipe, so a crash in static destruction would take the whole
    // report with it and leave a failure with no evidence -- which is how the
    // pure-virtual abort above first presented. (T5 deleted the participant.)
    std::fflush(stdout);

    // THIS TEST'S OWN TEARDOWN, in the services' order. T5 deleted the
    // participant, and with it every reader and the
    // listener references DDS held; nothing after this line needs DDS, so
    // the service participant is shut down, and only then is the pair freed
    // -- its wrappers' destructors release references and never call into
    // DDS. Without this teardown LSan counts the pair's DataReaders, listeners and
    // filtered topics (a leak row of the sanitizer table).
    TheServiceParticipant->shutdown();
    delete face_ptr;

    return g_Failures == 0 ? 0 : 1;
}
