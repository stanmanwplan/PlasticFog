//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// The base-class defaults and the named registry. See pf_SolverEngine.h for
// the inventory this interface is extracted from and for why "dip" is absent.

#include "pf_Clock.h"
#include "pf_SolverEngine.h"

#include "pf_Engine_Cbc.h"
#include "pf_Engine_Clp.h"
#include "pf_Engine_CuOpt.h"
#include "pf_Engine_Highs.h"
#include "pf_Engine_Symphony.h"

#include <chrono>
#include <sstream>

namespace
{

// The seam's own structured code.
//
// Spelled here rather than added to pf_ErrorCodes because every code in that
// list names a FAILURE. This one names a completed solve, which is a different
// kind of record; a local constant keeps the string in one place.
const char* const kEngineSolveCode = "solver.engine_solve";

pf_Error makeEngineError(const char* code, std::string message)
{
    pf_Error error;
    error.severity = pf_ErrorSeverity::Error;
    error.category = pf_ErrorCategory::Solver;
    error.code = code ? code : pf_ErrorCodes::GeneralFailure;
    error.message = std::move(message);
    return error;
}

// A capability object rendered as JSON. The key order is CONSTANT here rather
// than taken from a map, because describeAll() is a snapshot Track 1 consumes
// and a snapshot whose field order drifted between runs would compare unequal
// while meaning the same thing.
// `executable` rides in the same object as the capabilities, at the END of the
// constant key order, because it answers a question a consumer asks at the same
// moment: not "can this engine do duals" but "may this document run at all".
// Appended rather than inserted so an existing consumer's key expectations up
// to "gpu" are unchanged.
void appendCaps(std::ostringstream& out, const pf_EngineCaps& caps, bool executable)
{
    out << "{"
        << "\"lp\":"               << (caps.lp ? "true" : "false")
        << ",\"mip\":"             << (caps.mip ? "true" : "false")
        << ",\"duals\":"           << (caps.duals ? "true" : "false")
        << ",\"reducedCosts\":"    << (caps.reducedCosts ? "true" : "false")
        << ",\"dualRays\":"        << (caps.dualRays ? "true" : "false")
        << ",\"warmStartPrimal\":" << (caps.warmStartPrimal ? "true" : "false")
        << ",\"warmStartDual\":"   << (caps.warmStartDual ? "true" : "false")
        << ",\"mipStarts\":"       << (caps.mipStarts ? "true" : "false")
        << ",\"proofStatuses\":"   << (caps.proofStatuses ? "true" : "false")
        << ",\"deterministic\":"   << (caps.deterministic ? "true" : "false")
        << ",\"gpu\":"             << (caps.gpu ? "true" : "false")
        << ",\"executable\":"      << (executable ? "true" : "false")
        << "}";
}

} // namespace

const char* pf_EngineStatusName(pf_EngineStatus status)
{
    switch (status)
    {
        case pf_EngineStatus::NotSolved:        return "not_solved";
        case pf_EngineStatus::Optimal:          return "optimal";
        case pf_EngineStatus::PrimalInfeasible: return "primal_infeasible";
        case pf_EngineStatus::DualInfeasible:   return "dual_infeasible";
        case pf_EngineStatus::Unknown:          return "unknown";
    }
    return "unknown";
}

pf_SolverEngineBackend::pf_SolverEngineBackend()
{
}

pf_SolverEngineBackend::~pf_SolverEngineBackend()
{
}

// The defaults below are REFUSALS, not no-ops. An engine that does not
// implement a verb says so through the same status channel every other failure
// uses, so a miswired call site fails loudly at the seam instead of silently
// solving nothing and reporting a zero objective.

OsiSolverInterface* pf_SolverEngineBackend::createOsi(bool)
{
    return NULL;
}

pf_Status pf_SolverEngineBackend::loadFromMps(OsiSolverInterface&, const CoinMpsIO&)
{
    return pf_Status::failure(makeEngineError(
        pf_ErrorCodes::UnsupportedOperation,
        std::string("Engine '") + name() + "' does not load from a CoinMpsIO."));
}

pf_Status pf_SolverEngineBackend::loadFromArgv(OsiSolverInterface&, int, char**)
{
    return pf_Status::failure(makeEngineError(
        pf_ErrorCodes::UnsupportedOperation,
        std::string("Engine '") + name() + "' does not load from an argv."));
}

pf_Status pf_SolverEngineBackend::solveLp(OsiSolverInterface&, bool, pf_EngineSolveResult& out)
{
    out = pf_EngineSolveResult();
    return pf_Status::failure(makeEngineError(
        pf_ErrorCodes::UnsupportedOperation,
        std::string("Engine '") + name() + "' does not solve an LP."));
}

// TRUE by default: an engine that solves the interface it is handed needs
// nothing here; an engine that solves a COPY has to override this and say
// so. pf_Engine_Highs and pf_Engine_CuOpt do.
bool pf_SolverEngineBackend::solvesCallerModel() const
{
    return true;
}

pf_Status pf_SolverEngineBackend::solveMip(OsiSolverInterface&, pf_EngineSolveResult& out)
{
    out = pf_EngineSolveResult();
    return pf_Status::failure(makeEngineError(
        pf_ErrorCodes::UnsupportedOperation,
        std::string("Engine '") + name() + "' does not solve a MIP."));
}

double pf_EngineClockSeconds()
{
    return std::chrono::duration_cast<std::chrono::duration<double> >(
               pf_RawClock::now().time_since_epoch()).count();
}

void pf_LogEngineSolve(const char* engineName,
                       const char* role,
                       double startedAtSeconds,
                       pf_EngineStatus status)
{
    const double elapsedMs = (pf_EngineClockSeconds() - startedAtSeconds) * 1000.0;

    PF_LOG_INFO_NATIVE(
        pf_ErrorCategory::Solver,
        kEngineSolveCode,
        "engine=" << (engineName != NULL ? engineName : "")
            << "; role=" << (role != NULL ? role : "")
            << "; ms=" << elapsedMs
            << "; status=" << pf_EngineStatusName(status),
        "A solver engine completed a solve.");
}

//---------------------------------------------------------------------
// CERTIFICATION. See the block in pf_SolverEngine.h.
//---------------------------------------------------------------------

const char* const PF_PROOF_STATUS_PROVED         = "proved";
const char* const PF_PROOF_STATUS_UNPROVEN       = "unproven";
const char* const PF_PROOF_STATUS_NOT_APPLICABLE = "not_applicable";

namespace
{
const char* const kCertificationCode = "solver.certification";
const char* const kRayFallbackCode   = "solver.ray_fallback";
}

bool pf_EngineSolveIsProven(const pf_EngineCaps& caps, pf_EngineStatus status)
{
    // BOTH halves, and neither is redundant. An engine with no proof vocabulary
    // reporting Optimal is reporting a word, not a proof; an engine with a real
    // proof vocabulary reporting TimeLimit is reporting that it did not finish.
    return caps.proofStatuses && status == pf_EngineStatus::Optimal;
}

const char* pf_EngineProofStatusFor(const pf_EngineCaps& caps, pf_EngineStatus status)
{
    return pf_EngineSolveIsProven(caps, status)
        ? PF_PROOF_STATUS_PROVED
        : PF_PROOF_STATUS_UNPROVEN;
}

void pf_LogCertification(const char* role,
                         const char* candidateEngine,
                         const char* certifyingEngine,
                         const char* trigger,
                         const char* outcome)
{
    PF_LOG_INFO_NATIVE(
        pf_ErrorCategory::Solver,
        kCertificationCode,
        "role=" << (role != NULL ? role : "")
            << "; candidate_engine=" << (candidateEngine != NULL ? candidateEngine : "")
            << "; certifying_engine=" << (certifyingEngine != NULL ? certifyingEngine : "")
            << "; trigger=" << (trigger != NULL ? trigger : "")
            << "; outcome=" << (outcome != NULL ? outcome : ""),
        "A candidate engine's uncertified round was referred to an exact engine.");
}

void pf_LogRayFallback(const char* role,
                       const char* rayIncapableEngine,
                       const char* sourceEngine,
                       const char* outcome)
{
    PF_LOG_INFO_NATIVE(
        pf_ErrorCategory::Solver,
        kRayFallbackCode,
        "role=" << (role != NULL ? role : "")
            << "; engine=" << (rayIncapableEngine != NULL ? rayIncapableEngine : "")
            << "; source_engine=" << (sourceEngine != NULL ? sourceEngine : "")
            << "; outcome=" << (outcome != NULL ? outcome : ""),
        "A recourse infeasibility under a ray-incapable engine was re-solved by "
        "the configured fallback engine.");
}

std::unique_ptr<pf_SolverEngineBackend> pf_SolverEngineRegistry::create(const std::string& engineName)
{
    if (engineName == "clp")      return std::unique_ptr<pf_SolverEngineBackend>(new pf_Engine_Clp());
    if (engineName == "cbc")      return std::unique_ptr<pf_SolverEngineBackend>(new pf_Engine_Cbc());
    if (engineName == "symphony") return std::unique_ptr<pf_SolverEngineBackend>(new pf_Engine_Symphony());
    // Constructible from here because it is built and proven; whether a
    // document may RUN it is isExecutable()'s question below.
    if (engineName == "highs")    return std::unique_ptr<pf_SolverEngineBackend>(new pf_Engine_Highs());
    // ALWAYS CONSTRUCTIBLE, including on a machine with no
    // cuOpt and no GPU -- there is no build-time dependency on cuOpt anywhere,
    // so the wrapper compiles and links unconditionally. Whether it may RUN is
    // a separate question answered by the live probe in isExecutable() below,
    // which is the first time in this registry that executability is a
    // property of the MACHINE rather than of the build.
    if (engineName == "cuopt")    return std::unique_ptr<pf_SolverEngineBackend>(new pf_Engine_CuOpt());
    return std::unique_ptr<pf_SolverEngineBackend>();
}

bool pf_SolverEngineRegistry::isRegistered(const std::string& engineName)
{
    return engineName == "clp" || engineName == "cbc" || engineName == "symphony"
        || engineName == "highs" || engineName == "cuopt";
}

bool pf_SolverEngineRegistry::isExecutable(const std::string& engineName)
{
    // EVERY REGISTERED ENGINE IS EXECUTABLE BUT cuopt: there is no name this
    // build can construct but must not run. highs runs at priceSubproblem,
    // resourceSubproblem and resourceMaster, proved on pfe001, pfe004h and
    // pfe-mixed.
    //
    // THE E-SIDE AND THE CODEC SIDE MUST AGREE. pf_ProblemInput's
    // solverEngineIsExecutable() answers the same question for the document
    // layer. They are asserted against each other in
    // tests/unit/pf_EngineHighs_Parity_Tests.cpp so the two cannot drift apart.
    //
    // The ROLE question is a different one and lives only on the codec side:
    // highs is executable HERE and refused at a PRICE MASTER by
    // solverEngineAllowedForRole(), because dip is pinned there.
    //
    // cuopt is CONDITIONAL. Its backend is compiled in on EVERY machine (no
    // build-time dependency on cuOpt exists anywhere in this tree), and whether
    // it can actually solve depends on a library and a device that may or may
    // not be present. So for cuopt "registered" and "executable" are separate,
    // as a MEASUREMENT.
    //
    // The probe is pf_CuOptProbe, reached through pf_Engine_CuOpt::probeOk(),
    // and it is the SAME function the codec side calls. That is not a
    // convenience: the two sides' answers must be EQUAL, and for cuopt the
    // answer depends on the machine, so equality is only achievable if there
    // is literally one implementation. pf_EngineCuOpt_Loader_Tests asserts the
    // equality in BOTH probe states.
    //
    // Every other engine answers from isRegistered().
    if (engineName == "cuopt")
    {
        return isRegistered(engineName) && pf_Engine_CuOpt::probeOk();
    }
    return isRegistered(engineName);
}

std::vector<std::string> pf_SolverEngineRegistry::names()
{
    // Sorted, and cuopt sorts between clp and highs. The order is asserted in
    // pf_SolverEngine_Tests rather than merely intended, because describeAll()
    // is a snapshot Track 1 consumes and a snapshot whose order drifted would
    // compare unequal while meaning the same thing.
    std::vector<std::string> registered;
    registered.push_back("cbc");
    registered.push_back("clp");
    registered.push_back("cuopt");
    registered.push_back("highs");
    registered.push_back("symphony");
    return registered;
}

std::string pf_SolverEngineRegistry::describeAll()
{
    const std::vector<std::string> registered = names();

    std::ostringstream out;
    out << "{\"engines\":{";
    for (std::size_t i = 0U; i < registered.size(); ++i)
    {
        if (i != 0U) out << ",";
        out << "\"" << registered[i] << "\":";

        const std::unique_ptr<pf_SolverEngineBackend> engine = create(registered[i]);
        if (engine)
        {
            appendCaps(out, engine->caps(), isExecutable(registered[i]));
        }
        else
        {
            // Unreachable while names() and create() agree, and written rather
            // than asserted so a future name added to one and not the other
            // produces readable output instead of a crash.
            out << "null";
        }
    }
    out << "}}";
    return out.str();
}
