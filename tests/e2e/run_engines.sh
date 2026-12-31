#!/usr/bin/env bash
#
# run_engines.sh -- the ENGINE lanes.
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# WHY THIS IS ITS OWN HARNESS.
#
# The same judgement run_generalized.sh records about run_scenario.sh, and
# run_resource.sh about run_nested.sh: a different QUESTION gets its own
# harness, and the PURE helpers are shared through lib.sh.
#
# These three lanes ask one question no inherited lane can ask: did the
# binding's solver.engine decide which engine actually solved? Every inherited
# lane resolves the ROLE DEFAULT at every site -- that is what keeps them
# byte-stable -- so none of them can distinguish "the seam resolved a name" from
# "the seam used the name it always used". Folding these into run_resource.sh
# would give one script two paradigms and two oracles; folding them into
# run_generalized.sh would give it a resource lane. They are three lanes with
# one question, so they live together here.
#
# THE THREE LANES.
#
#   pfe001     price-directed, flat, two leaf subproblems, BOTH on highs.
#              Oracle 6.0 from the hand-flattened monolith
#              tests/fixtures/pfe001/Pf_e001_mono.zpl, solved independently with
#              the vendored SYMPHONY and cross-checked with the vendored cbc.
#
#                  app --> ovr --> root (RMP 1038, dip)
#                                    |              |
#                                    v              v
#                          A (Sub 10058, highs)  B (Sub 10048, highs)
#
#   pfe004h    resource-directed (Benders). The pf004b robot cell, model for
#              model, with the resourceMaster and BOTH recourse children rebound
#              to highs. Oracle 40.0 -- THE SAME VALUE the standing pf004b lane
#              asserts, read out of assert_resource.sh by assert_pfe004h.sh
#              rather than re-typed, so the two cannot drift.
#
#   pfe-mixed  TWO runs of the same document in sequence: one with sub1 on
#              symphony and sub2 on highs, one with no solver block at all so
#              every engine is the role default. The lane asserts the two
#              objectives are IDENTICAL and that each child used its own bound
#              engine and not the other's. This is the per-binding control:
#              dispatch is per binding or it is not, and a lane whose children
#              share an engine cannot tell the difference.
#
# WHY THE ENGINE EVIDENCE IS READ OFF stderr. pf_LogEngineSolve writes one
# structured record per solve, and pf_Error.h emits the PF_LOG stream as JSON on
# stderr. Every harness lane parses service STDOUT and several assert on exact
# line counts, so a stamp printed there would be a behaviour change dressed as
# observability. The .err files are where the evidence is allowed to live, and
# that is exactly why these lanes can prove dispatch while the inherited matrix
# stays byte-stable.
#
# THE THREE cuopt LANES, and why two of them stand up no
# constellation at all.
#
#   pfe-cuopt-refusal  The REFUSING side of cuopt's conditional executability, in
#              two branches. Branch 1: engine:cuopt at a LEGAL role under
#              PF_CUOPT_FORCE_UNAVAILABLE=1 -> exit 4, and the refusal NAMES
#              the probe outcome lib_missing. Branch 2: engine:cuopt at a
#              resourceMaster WITH the stub loaded -> still exit 4, through the
#              standing solver.engine_role_incompatible code. Branch 2 is the
#              one that would catch the role check lost behind the probe, and
#              running it with a WORKING library is the entire point.
#
#   pfe-cuopt-stub  The ACCEPTING side. PF_CUOPT_LIB points at the stub and the
#              same legal-role document is accepted, with a negative control
#              that takes the stub away and gets the refusal back. A
#              conditional asserted only on its refusing branch is satisfied by
#              a probe hard-wired to false -- which looks identical to a correct
#              implementation on every machine in this matrix.
#
#   cuopt-smoke  [GATED] Real library, real GPU. Runs ONLY when PF_E2E_CUOPT=1
#              and is NEVER part of --lane all. Without the gate it prints
#              SKIPPED (gated) and exits 0.
#
# WHY THE TWO cuopt LANES USE --dry-run AND NOT SIX PROCESSES. Both outcomes
# are decided in VALIDATION, before any DDS entity exists: pf_Submit_Flow's
# dry-run path applies the same compatibility gate a real submit does
# (pf_Submit_Flow.cpp, run()) and returns the same exit_InvalidProblem. Standing
# up a constellation to watch a refusal happen in the validator would add
# failure modes without adding evidence. And for the accepting lane it would be
# WORSE than useless: the stub does no mathematics, so a live solve through it
# could only produce a number that looked like an answer. The stub proves
# loader, status and refusal wiring; --dry-run is exactly as far as that
# reaches, and everything past it belongs to cuopt-smoke.
#
# THE CERTIFICATION AND FALLBACK LANES.
#
#   pfe-certify  PRICING CERTIFICATION. pfe001's models with solver.guarantee on
#              all three bindings and PF_PRICING_FORCE_UNPROVEN naming ONE child.
#              A candidate engine's "no improving column" without an exact proof
#              is referred to symphony before convergence may be declared. The
#              OTHER child is the control: same engine, same guarantee, not named
#              by the hook, and it must certify ZERO times. Without that half the
#              lane would be satisfied by a certification wired to fire always.
#
#   pfe-fallback  RECOURSE RAY CAPABILITY, both halves. The pfe004h robot cell
#              with the recourse children on cuopt -- caps().dualRays FALSE --
#              and a guarantee naming clp. The stub answers INFEASIBLE and
#              nothing else, so every NUMBER in the run is clp's and the oracle
#              is pf004b's own 40.0. The negative half runs the same document
#              with cuopt named as its OWN fallback: role-LEGAL, and refused
#              anyway on capability, naming dualRays.
#
#   cuopt-roles-smoke  [GATED] cuopt as a CANDIDATE engine on a real device,
#              with NO test hook set: cuopt answers caps().proofStatuses FALSE,
#              so its rounds are uncertified on their own merits. NEVER part of
#              --lane all.
#
#   pfe004h-cuopt  [GATED] pfe-fallback's document, Pf_e005c_fallback, on the
#              REAL library: both recourse children on cuopt, the guarantee
#              naming clp. A recourse round cuopt solves to optimality is cut
#              from cuopt's own multipliers; a round it finds infeasible is
#              re-solved by clp, whose ray builds the feasibility cut. Both
#              counts are RECORDED; the objective is pf004b's 40.0. Runs ONLY
#              when PF_E2E_CUOPT=1 and is NEVER part of --lane all.
#
# WHY pfe-fallback RUNS A LIVE CONSTELLATION WHERE THE TWO cuopt DRY-RUN LANES
# DO NOT. A stub doing no mathematics "could only produce a number that looked
# like an answer" -- but in this lane the stub's only contribution is the WORD
# INFEASIBLE, which hands the round to clp, and from that point every number is
# clp's. If the fallback failed to fire the lane would produce no cut at all and
# the campaign would abort -- a loud failure, not a plausible number.
#
# THE TWO FARM LANES.
#
#   pfe006-k1  THE BASELINE. pfe006's BASE document -- no solver.speculation
#              anywhere -- through the same flat six-process constellation
#              pfe001 uses. It pins the two hand-derived oracles: the
#              optimal objective z* = -61 and the baseline pricing-round count
#              R1 = 7 (two phase-I rounds plus five phase-II rounds). It is also
#              the DEFAULTS-OFF control: a document with no speculation block
#              must produce not one farm stamp and not one farmed exchange.
#
#                  app --> ovr --> root (RMP 1038, dip)
#                                    |              |
#                                    v              v
#                          A (Sub 10058, highs)  B (Sub 10048, highs)
#
#   pfe006-farm  THE LANE THAT EARNS RETIREMENT OF RATCHET ENTRY S1. The same
#              staging and the same constellation, submitting
#              Pf_e006_farm.problem.json -- the base document plus
#              solver.speculation {columns 4, epsilon 0.2, seed 20260815} on
#              BOTH children, which ratchet entry S1 refused at submit with
#              solver.speculation_not_executed and pf_App exit 4. It asserts the
#              SAME objective -61, SIX productive pricing rounds (and at most
#              one repeat at unchanged duals) where K = 1 takes seven, and the
#              eight farm stamps computed on paper.
#
# WHY THE ROUND COUNT NEEDS NO NEW OUTPUT AND NO DEBUG ENV.
# pf_DecompApp::pricingDiag() already writes one structured record per block per
# batch pricing round to the PF_LOG stderr stream, carrying
# "phase=publish; round=<n>", and <n> is m_BatchRound -- incremented exactly once
# per pricing round. The number of DISTINCT round values in those records IS the
# round count, read off an existing deterministic line. Nothing new reaches
# stdout, and the farm's own records use phase=farm_publish / phase=farm_reply
# so they can never be miscounted as rounds.
#
# NEITHER FARM LANE JOINS `--lane all`. `all` stays the seven CPU lanes, the
# matrix compared byte for byte against its own baseline. Both are reached by
# naming them.
#
# WHAT `--lane all` MEANS: THE DEFAULT CPU MATRIX -- the SEVEN
# CPU lanes. BOTH smoke lanes are deliberately excluded and can only be reached
# by naming them AND setting PF_E2E_CUOPT=1.
#
# Usage:
#   tests/e2e/run_engines.sh --lane pfe001             [--domain N] [--inforepo-port P]
#   tests/e2e/run_engines.sh --lane pfe004h            [...]
#   tests/e2e/run_engines.sh --lane pfe-mixed          [...]
#   tests/e2e/run_engines.sh --lane pfe-cuopt-refusal  [...]
#   tests/e2e/run_engines.sh --lane pfe-cuopt-stub     [...]
#   tests/e2e/run_engines.sh --lane pfe-certify        [...]
#   tests/e2e/run_engines.sh --lane pfe-fallback       [...]
#   tests/e2e/run_engines.sh --lane pfe006-k1          --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-farm        --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-debt        --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-sampled     --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-escalate    --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-rider-fail      --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-rider-recover   --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-rider-departed  --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane lr-remote-abort        --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane lr-remote-substitute   --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-k1-fail        --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-rider-drop     --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-rider-stop     --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-rider-update   --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-rider-candidate --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-farm-cuopt  --domain 260 --inforepo-port 12360   (needs the GPU env below)
#   tests/e2e/run_engines.sh --lane pfe006-debt-cuopt  --domain 260 --inforepo-port 12360   (needs the GPU env below)
#   tests/e2e/run_engines.sh --lane pfe006-sampled-cuopt  --domain 260 --inforepo-port 12360   (needs the GPU env below)
#   tests/e2e/run_engines.sh --lane pfe004h-cuopt      --domain 260 --inforepo-port 12360   (needs the GPU env below)
#
# THE THREE PROOF-DEBT LANES, and what each one earns.
#
#   pfe006-debt      RETIRES RATCHET ENTRY S2. certification policy mode
#                    'terminal_only', seed 20260816, K = 1. Five emptiness
#                    claims, NONE certified inline, and the candidate-terminal
#                    interception settles the two that would otherwise have
#                    closed the loop uncertified. Residual interior debt 3,
#                    NAMED in the settlement stamp.
#
#   pfe006-sampled   RETIRES RATCHET ENTRY S3 (with pfe006-escalate). mode
#                    'sampled' p = 0.5 seed 20260916, K = 1. The five draws are
#                    asserted at 17 SIGNIFICANT DIGITS against
#                    pf_CertificationDraw's pinned output, and the lane's
#                    centrepiece is the TERMINAL OVERRIDE: child A's round-7
#                    draw says SKIP and the interception certifies it anyway,
#                    because the terminal invariant is structural.
#
#   pfe006-escalate  RETIRES RATCHET ENTRY S3 (with pfe006-sampled), and is the
#                    only lane that exercises `audit_fail` and ESCALATION.
#                    sampled p = 0.5 AND a K = 4 farm, with
#                    PF_PRICING_FORCE_FALSE_EMPTY=10058 making child A's claims
#                    FALSE. It asserts THEOREMS ONLY -- objective -61,
#                    audit_failures >= 1, escalated true, every terminal claim
#                    settled -- and RECORDS its actual schedule, because a
#                    manufactured lie changes every subsequent dual and no
#                    honest table for it exists to assert against.
#
# ALL THREE CARRY PF_PRICING_FORCE_UNPROVEN=10058,10048 -- the ID-LIST FORM,
# naming both children by id. It puts BOTH children in the unproven state
# their claims
# must be in to be ledgered at all: both bind highs, which reports
# caps().proofStatuses TRUE, so without the hook every claim on this fixture
# would be proven by its own engine and no policy would have anything to decide
# (tests/fixtures/pfe006/README.md s6.2).
#
# NONE OF THE THREE JOINS `--lane all`, for the reason the farm lanes do not.
#
# THE THREE GATED TWINS -- pfe006 UNDER REAL cuOpt.
#
#   pfe006-farm-cuopt  [GATED] Pf_e006_farm_cuopt.problem.json: the
#              farm document with problem.id changed, BOTH children's
#              solver.engine moved from highs to cuopt, and its first
#              description sentence rewritten -- and NOTHING else (but
#              also the debt twin's terminal-only policy). The master
#              stays dip, because dip is the only engine legal at a price
#              master. Runs ONLY when PF_E2E_CUOPT=1 and is NEVER part of
#              --lane all.
#
#   pfe006-debt-cuopt  [GATED] Pf_e006_debt_cuopt.problem.json, derived the same
#              way from the debt document. THIS IS THE CERTIFICATION POLICY'S
#              ONE RUN ON GENUINELY UNPROVEN CLAIMS, and that is the reason
#              it exists. Same gate, same exclusion from --lane all.
#
#   pfe006-sampled-cuopt  [GATED] Pf_e006_sampled_cuopt.problem.json, derived
#              the same way from the sampled document: mode 'sampled',
#              sampleRate 0.5, seed 20260916, drawing for claims that are
#              cuopt's own. Same gate, same exclusion from --lane all.
#
# WHY THE TWINS SET NO TEST HOOK, AND WHY THAT IS THE WHOLE POINT.
# The three proof-debt lanes all carry PF_PRICING_FORCE_UNPROVEN=10058,10048
# (the id-list form), because highs answers caps().proofStatuses TRUE: on
# that engine every emptiness claim is proven by the engine that made it,
# nothing would ever be ledgered, and the
# ledger would have nothing to hold. Those lanes prove the MECHANISM and
# SIMULATE its premise. cuopt answers caps().proofStatuses FALSE, so on a real
# device its claims are unproven ON THEIR OWN MERITS. Every twin therefore runs
# with NO hook set and its assert script REFUSES to run with one, because a
# hook would make every claim the harness's doing.
#
# WHY THE TWINS ASSERT THEOREMS AND TOLERANCES AND NOT THE CPU TABLES.
# pfe006-farm and pfe006-debt assert SCHEDULES -- which block farms at which
# round, how many claims arise, which rounds they arise on -- derived on paper
# by hand against the vertices highs returns. A different LP engine may
# lawfully return a different optimal vertex of the same face, and on this
# fixture several options tie. Copying those tables here would assert that
# cuopt makes the same arbitrary choice highs makes, which is not a property of
# the mechanism. The twins assert the objective, the engine identity, the D7
# identities and the terminal invariant -- the debt twin the terminal_only
# theorem as well, and the sampled twin every draw it consumes, checked against
# pf_CertificationDraw at that draw's child and round -- and they RECORD
# everything else.
#
# THE GPU ENVIRONMENT IS APPLIED PER INVOCATION AND NEVER EXPORTED, exactly as
# the two cuopt smoke lanes are invoked (docs/design/engine_cuopt.md s7); CUOPT_VENV names the
# virtual environment that holds cuOpt (docs/design/install_from_scratch.md):
#
#   env PF_E2E_CUOPT=1 \
#       PF_CUOPT_LIB=$CUOPT_VENV/lib/python3.12/site-packages/libcuopt/lib64/libcuopt.so \
#       LD_PRELOAD=$CUOPT_VENV/lib/python3.12/site-packages/nvidia/cu13/lib/libcudart.so.13 \
#       tests/e2e/run_engines.sh --lane pfe006-farm-cuopt --domain 260 --inforepo-port 12360
#
#   env PF_E2E_CUOPT=1 \
#       PF_CUOPT_LIB=$CUOPT_VENV/lib/python3.12/site-packages/libcuopt/lib64/libcuopt.so \
#       LD_PRELOAD=$CUOPT_VENV/lib/python3.12/site-packages/nvidia/cu13/lib/libcudart.so.13 \
#       tests/e2e/run_engines.sh --lane pfe006-debt-cuopt --domain 260 --inforepo-port 12360
#
#   env PF_E2E_CUOPT=1 \
#       PF_CUOPT_LIB=$CUOPT_VENV/lib/python3.12/site-packages/libcuopt/lib64/libcuopt.so \
#       LD_PRELOAD=$CUOPT_VENV/lib/python3.12/site-packages/nvidia/cu13/lib/libcudart.so.13 \
#       tests/e2e/run_engines.sh --lane pfe006-sampled-cuopt --domain 260 --inforepo-port 12360
#
# The LD_PRELOAD is not decoration: the 26.8 libcuopt wheel links cudart
# STATICALLY with the symbol hidden, so the probe's Group-B check needs cudart
# ambient (docs/design/engine_cuopt.md s3, the measured static-cudart
# amendment). PF_CUOPT_LIB reaches the children through LAUNCH_ENV, exactly as
# the two smoke lanes pass it, and is never exported into the driver shell.
#
#   tests/e2e/run_engines.sh --lane cuopt-smoke        [...]   (needs PF_E2E_CUOPT=1)
#   tests/e2e/run_engines.sh --lane cuopt-roles-smoke  [...]   (needs PF_E2E_CUOPT=1)
#   tests/e2e/run_engines.sh --lane all                [...]   (the SEVEN CPU lanes)
#   tests/e2e/run_engines.sh --lane pfe001 --keep
#
# Exit status: 0 PASS, 1 FAIL, 2 usage error.

# Deliberately no `set -e`: every failure path must reach the teardown trap.
set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
. "$REPO_ROOT/tests/e2e/lib.sh"

BUILD_DIR="${PF_BUILD_DIR:-$REPO_ROOT/build}"

LANE=""
DOMAIN=260
INFOREPO_PORT=12360
# --inforepo-host H, the address the InfoRepo
# listens on and every process is pointed at; --advertise A, the address every
# process advertises to its peers, by the transport file lib.sh's
# pf_lib_address_args writes into each run's workdir. Defaults localhost and
# none: the added arguments are an
# array that is empty unless A is given. The lr-* lanes hand both to
# run_document.sh, and only when given.
INFOREPO_HOST=localhost
ADVERTISE=""
TIMEOUT=300
KEEP=0

REGISTER_MARK="$PF_LIB_REGISTER_ACK_MARK"

# Two subproblem services, not three: every lane here has exactly two children
# and a third idle service would only add a peer that appears in no assertion.
REGISTRANTS=(ovr rmp sub1 sub2)

# An `env` prefix on each child rather than an export into this shell, exactly
# as run_scenario.sh and run_resource.sh apply it, so a run in the same shell
# afterwards is unaffected.
declare -a LAUNCH_ENV=(env)
# A LANE OF THE CAMPAIGN BEFORE THE ORACLE. Its reference is the pricing campaign's own trajectory -- the rounds it
# counts, its farm stamps, its claim ledger, the round a rider or a fault is aimed at -- so it runs with the oracle
# placed nowhere. `before_oracle "<reason>"`, called once the lane has set its LAUNCH_ENV, adds
# pf.oracle.placement=none to it (the caller's own PF_CONFIG kept) and says so with the lane's reason.
before_oracle() {
  LAUNCH_ENV+=("PF_CONFIG=$(pf_lib_config_items | tr '\n' ';')pf.oracle.placement=none")
  echo "NOTE  this lane runs with the oracle placed nowhere (pf.oracle.placement=none): $1"
}
# The function a lane names to act INSIDE the run -- called
# by run_constellation()'s wait loop once per poll until it returns 0. Empty on
# every other lane.
DURING_RUN_HOOK=""

usage() {
  cat <<'EOF'
run_engines.sh -- the E-track engine lanes.

  --lane NAME              pfe001 | pfe004h | pfe-mixed
                           | pfe-cuopt-refusal | pfe-cuopt-stub
                           | pfe-certify | pfe-fallback
                           | pfe006-k1 | pfe006-farm
                                           (SF2; NEITHER is in `all`)
                           | pfe006-debt | pfe006-sampled | pfe006-escalate
                                           (SF3; NONE is in `all`)
                           | pfe006-rider-fail | pfe006-rider-recover
                           | pfe006-rider-departed
                                           (FR3b; NONE is in `all`)
                           | pfe006-mixed-policy | pfe006-rider-unsettled
                           | pfe006-rider-unsettled-false
                           | pfe006-stale-caught | pfe006-inline-unsettled
                                           (TI-F; NONE is in `all`)
                           | lr-remote-abort | lr-remote-substitute
                                           (LANES-LR; NEITHER is in `all`)
                           | pfe006-k1-fail | pfe006-rider-drop
                           | pfe006-rider-stop | pfe006-rider-update
                                           (net4e, FI-A, FI-E and FI-B; NONE is in `all`)
                           | pfe006-rider-candidate
                                           (a rider whose candidate solve failed; not in `all`)
                           | pfe006-farm-cuopt | pfe006-debt-cuopt
                                           (SF4 twins; GATED: need PF_E2E_CUOPT=1;
                                            NEITHER is in `all`)
                           | pfe006-sampled-cuopt | pfe004h-cuopt
                                           (GATED: need PF_E2E_CUOPT=1; NEITHER is in `all`)
                           | cuopt-smoke | cuopt-roles-smoke
                                           (GATED: need PF_E2E_CUOPT=1)
                           | all           (the SEVEN CPU lanes; NEVER a smoke)
                                                                            (required)
  --domain N               DDS domain id                    (default 260)
  --inforepo-port P        DCPSInfoRepo TCP port            (default 12360)
  --inforepo-host H        InfoRepo host (bind and connect) (default localhost)
  --advertise A            Address all processes advertise  (default none; given, writes pf_transport.ini)
  --timeout S              Seconds to wait for the campaign (default 300)
  --keep                   Retain the workdir on success (always retained on failure)
  --chaos SERVICE=SPEC     SEAM-1a: put PF_CHAOS=SPEC on ONE service's launch line
                           (SERVICE: reg | ovr | rmp | sub1 | sub2 | app), as an
                           `env` prefix, never exported. The lr-* lanes launch
                           through run_document.sh, which has no per-service
                           environment, so there it rides on run_document.sh's
                           own `env` line with the lane's other variables.
                           docs/design/chaos_mode.md is the contract.
EOF
  exit 2
}

while [ $# -gt 0 ]; do
  case "$1" in
    --lane)          LANE="${2:-}"; shift 2 ;;
    --domain)        DOMAIN="${2:-}"; shift 2 ;;
    --inforepo-port) INFOREPO_PORT="${2:-}"; shift 2 ;;
    --inforepo-host)
      INFOREPO_HOST="${2:-}"
      [ -n "$INFOREPO_HOST" ] || { echo "run_engines.sh: --inforepo-host wants a host or address" >&2; usage; }
      shift 2 ;;
    --advertise)
      ADVERTISE="${2:-}"
      [ -n "$ADVERTISE" ] || { echo "run_engines.sh: --advertise wants an address" >&2; usage; }
      shift 2 ;;
    --timeout)       TIMEOUT="${2:-}"; shift 2 ;;
    --keep)          KEEP=1; shift ;;
    --chaos)         CHAOS_ARG="${2:-}"; shift 2 ;;
    -h|--help)       usage ;;
    *) echo "run_engines.sh: unknown argument '$1'" >&2; usage ;;
  esac
done

# --chaos SERVICE=SPEC. The spec itself is judged by the service,
# which refuses anything it does not define (chaos.invalid_spec); this only
# checks the shape and the service name.
CHAOS_SERVICE=""
CHAOS_SPEC=""
if [ -n "${CHAOS_ARG:-}" ]; then
  CHAOS_SERVICE="${CHAOS_ARG%%=*}"
  CHAOS_SPEC="${CHAOS_ARG#*=}"
  case "$CHAOS_SERVICE" in
    reg|ovr|rmp|sub1|sub2|app) ;;
    *) echo "run_engines.sh: --chaos wants SERVICE=SPEC with SERVICE one of reg ovr rmp sub1 sub2 app, got '$CHAOS_ARG'" >&2; usage ;;
  esac
  if [ -z "$CHAOS_SPEC" ] || [ "$CHAOS_SPEC" = "$CHAOS_ARG" ]; then
    echo "run_engines.sh: --chaos wants SERVICE=SPEC, got '$CHAOS_ARG'" >&2; usage
  fi
fi

case "$LANE" in
  pfe001|pfe004h|pfe-mixed|pfe-cuopt-refusal|pfe-cuopt-stub) ;;
  pfe-certify|pfe-fallback|cuopt-smoke|cuopt-roles-smoke|all) ;;
  pfe006-k1|pfe006-farm) ;;
  pfe006-debt|pfe006-sampled|pfe006-escalate) ;;
  pfe006-farm-cuopt|pfe006-debt-cuopt) ;;
  pfe006-sampled-cuopt|pfe004h-cuopt) ;;
  pfe006-rider-fail|pfe006-rider-recover|pfe006-rider-departed) ;;
  pfe006-mixed-policy|pfe006-rider-unsettled|pfe006-rider-unsettled-false) ;;
  pfe006-stale-caught|pfe006-inline-unsettled) ;;
  lr-remote-abort|lr-remote-substitute) ;;
  pfe006-k1-fail|pfe006-rider-drop|pfe006-rider-stop|pfe006-rider-update) ;;   # net4e (NE-1 FI-A; NE-4 FI-E; NE-2 FI-B)
  pfe006-rider-candidate) ;;
  "") echo "run_engines.sh: --lane is required" >&2; usage ;;
  *)  echo "run_engines.sh: unknown lane '$LANE'" >&2; usage ;;
esac

#==========================================================================
# ONE CONSTELLATION RUN.
#
# Brought up, submitted to, torn down. Every lane here is a flat six-process
# shape, so unlike run_nested.sh there is no second RMP and no staging that
# differs per lane -- only the fixture directory, the root model and the
# document change. That is why one function serves all three lanes and why
# pfe-mixed can simply call it twice.
#
#   $1  workdir
#   $2  fixture directory
#   $3  root model filename inside the fixture (installed as app/Pf.zpl)
#   $4  problem definition filename inside the fixture
#   $5  space-separated extra fixture files to stage into app/ ("" for none)
#==========================================================================
run_constellation() {
  local WORKDIR="$1" FIXTURE_DIR="$2" ROOT_MODEL="$3" PROBLEM_DEF="$4" EXTRAS="$5"

  local PIDS=() PIDNAMES=() FIFO_FDS=() APP_PID="" INFOREPO_PID="" APP_EXIT_CODE=""
  local -a PF_ADDRESS_ARGS=()

  teardown() {
    echo "--- teardown ---" | tee -a "$WORKDIR/summary.txt"
    local i pid fd
    for i in "${!PIDS[@]}"; do
      pid="${PIDS[$i]}"
      kill -0 "$pid" 2>/dev/null && kill -TERM "$pid" 2>/dev/null
    done
    sleep 1
    for i in "${!PIDS[@]}"; do
      pid="${PIDS[$i]}"
      kill -0 "$pid" 2>/dev/null && kill -KILL "$pid" 2>/dev/null
    done
    [ -n "$INFOREPO_PID" ] && kill -KILL "$INFOREPO_PID" 2>/dev/null
    for fd in "${FIFO_FDS[@]}"; do
      eval "exec $fd>&-" 2>/dev/null
    done
    PIDS=()
    FIFO_FDS=()
    INFOREPO_PID=""
    echo "  teardown complete" | tee -a "$WORKDIR/summary.txt"
  }
  # An interrupt or a termination tears the lane down and ends it (130, 143).
  trap teardown EXIT
  trap 'teardown; exit 130' INT
  trap 'teardown; exit 143' TERM

  fail() {
    echo "FAIL: $*" | tee -a "$WORKDIR/summary.txt" >&2
    echo "--- tail of every stream ---" | tee -a "$WORKDIR/summary.txt"
    local f
    for f in "$WORKDIR"/*.out "$WORKDIR"/*.err; do
      [ -s "$f" ] || continue
      {
        echo "=== $(basename "$f") (last 40 lines) ==="
        tail -40 "$f"
      } | tee -a "$WORKDIR/summary.txt"
    done
    echo "workdir(s) retained: $WORKDIR" | tee -a "$WORKDIR/summary.txt" >&2
    exit 1
  }

  launch() {
    local name="$1"
    shift
    local bin fifo fd
    bin="$(pf_lib_binary_for "$name")"
    fifo="$WORKDIR/stdin/$name.fifo"

    rm -f "$fifo"
    mkfifo "$fifo" || fail "could not create fifo for $name"
    exec {fd}<>"$fifo" || fail "could not open fifo for $name"
    FIFO_FDS+=("$fd")

    # --chaos reaches the ONE service it names, on its own line.
    local -a launch_env=("${LAUNCH_ENV[@]}")
    [ -n "$CHAOS_SERVICE" ] && [ "$name" = "$CHAOS_SERVICE" ] && launch_env+=("PF_CHAOS=$CHAOS_SPEC")

    ( cd "$WORKDIR/$name" && exec "${launch_env[@]}" stdbuf -oL -eL "./$bin" "$@" \
        "${PF_ADDRESS_ARGS[@]+"${PF_ADDRESS_ARGS[@]}"}" -DCPSInfoRepo "$INFOREPO_HOST:$INFOREPO_PORT" ) \
      <&"$fd" > "$WORKDIR/$name.out" 2> "$WORKDIR/$name.err" &

    local pid=$!
    PIDS+=("$pid")
    PIDNAMES+=("$name")
    [ "$name" = "app" ] && APP_PID="$pid"
    echo "$name $pid" >> "$WORKDIR/pids"
    echo "  launched $name ($bin) pid=$pid" | tee -a "$WORKDIR/summary.txt"
  }

  #------------------------------------------------------------------------
  # Stage
  #------------------------------------------------------------------------
  : > "$WORKDIR/summary.txt"
  {
    echo "fixture       : $FIXTURE_DIR"
    echo "root model    : $ROOT_MODEL (installed as app/Pf.zpl)"
    echo "definition    : $PROBLEM_DEF"
    echo "domain        : $DOMAIN"
    echo "inforepo port : $INFOREPO_PORT"
    echo "timeout       : ${TIMEOUT}s"
    echo "workdir       : $WORKDIR"
    echo "build dir     : $BUILD_DIR"
    echo "repo HEAD     : $(git -C "$REPO_ROOT" rev-parse HEAD)"
    echo "started       : $(date -u +%Y-%m-%dT%H:%M:%SZ)"
  } | tee -a "$WORKDIR/summary.txt"

  echo "--- staging ---" | tee -a "$WORKDIR/summary.txt"
  local d
  for d in app reg ovr rmp sub1 sub2; do
    rm -rf "${WORKDIR:?}/$d"
    cp -a "$REPO_ROOT/$d" "$WORKDIR/$d" || fail "could not stage $d"
    pf_lib_install_binary "$BUILD_DIR/$(pf_lib_binary_for "$d")" "$WORKDIR/$d" \
      || fail "$PF_LIB_INSTALL_ERROR"
    printf '%s\n' "$DOMAIN" > "$WORKDIR/$d/pf_Domain_Id.ini"
  done

  # The root model is installed as Pf.zpl: the RMP service hardcodes the Zimpl
  # output basename and looks for Pf.tbl/Pf.mps, and every definition here names
  # "Pf.zpl" for its root model to match.
  cp -f "$FIXTURE_DIR/$ROOT_MODEL" "$WORKDIR/app/Pf.zpl" \
    || fail "could not install $ROOT_MODEL as app/Pf.zpl"
  cp -f "$FIXTURE_DIR/$PROBLEM_DEF" "$WORKDIR/app/" \
    || fail "could not stage $PROBLEM_DEF"

  local extra
  for extra in $EXTRAS; do
    cp -f "$FIXTURE_DIR/$extra" "$WORKDIR/app/" \
      || fail "could not stage $extra"
  done

  echo "  staged 6 directories; installed $ROOT_MODEL as app/Pf.zpl; domain=$DOMAIN" \
    | tee -a "$WORKDIR/summary.txt"

  mkdir -p "$WORKDIR/stdin"

  #------------------------------------------------------------------------
  # Launch
  #------------------------------------------------------------------------
  echo "--- launch ---" | tee -a "$WORKDIR/summary.txt"

  # --advertise -- this run's transport file, and the arguments every
  # service and app line below takes before its -DCPSInfoRepo.
  if [ -n "$ADVERTISE" ]; then
    local arg
    while IFS= read -r arg; do PF_ADDRESS_ARGS+=("$arg"); done \
      < <(pf_lib_address_args "$WORKDIR" "$ADVERTISE")
    [ "${#PF_ADDRESS_ARGS[@]}" -gt 0 ] || fail "could not write $WORKDIR/pf_transport.ini"
    echo "  advertise: $ADVERTISE ($WORKDIR/pf_transport.ini)" | tee -a "$WORKDIR/summary.txt"
  fi

  ( cd "$WORKDIR" && exec stdbuf -oL -eL DCPSInfoRepo \
      -ORBListenEndpoints "iiop://$INFOREPO_HOST:$INFOREPO_PORT" -o repo.ior ) \
    > "$WORKDIR/inforepo.out" 2> "$WORKDIR/inforepo.err" &
  INFOREPO_PID=$!
  echo "inforepo $INFOREPO_PID" >> "$WORKDIR/pids"

  local waited=0
  while [ "$waited" -lt 150 ]; do
    [ -s "$WORKDIR/repo.ior" ] && break
    sleep 0.1
    waited=$((waited + 1))
  done
  [ -s "$WORKDIR/repo.ior" ] || fail "DCPSInfoRepo never wrote a non-empty repo.ior"

  launch reg
  pf_lib_wait_for "$WORKDIR/reg.out" "$(pf_lib_banner_for reg)" 30 "reg startup banner" \
    || fail "reg did not start"
  sleep 1

  local expected_registrations=0 name
  for name in "${REGISTRANTS[@]}"; do
    launch "$name"
    pf_lib_wait_for "$WORKDIR/$name.out" "$(pf_lib_banner_for "$name")" 30 "$name startup banner" \
      || fail "$name did not start"
    expected_registrations=$((expected_registrations + 1))
    pf_lib_wait_for_count "$WORKDIR/reg.out" "$REGISTER_MARK" "$expected_registrations" 60 \
      "$name registration in reg.out" \
      || fail "$name never registered with the register service"
    echo "  $name registered (${expected_registrations} total)" | tee -a "$WORKDIR/summary.txt"
  done

  #------------------------------------------------------------------------
  # Submit
  #------------------------------------------------------------------------
  echo "--- submitting (generalized path, wait ${TIMEOUT}s) ---" | tee -a "$WORKDIR/summary.txt"

  launch app \
    --problem "$WORKDIR/app/$PROBLEM_DEF" \
    --source-root "$WORKDIR/app" \
    --wait "$TIMEOUT" \
    --out results.json

  waited=0
  local app_exited=0
  # A HOOK INSIDE THE RUN. A lane that must
  # act WHILE the campaign runs -- a stop or an update sent during the rider
  # wait -- names a function in DURING_RUN_HOOK; it is called once per poll
  # with the workdir until it returns 0 (fired), and never again. Empty on
  # every other lane, where the loop runs without it.
  local hook_fired=0
  while [ "$waited" -lt $((TIMEOUT * 10)) ]; do
    if ! kill -0 "$APP_PID" 2>/dev/null; then
      app_exited=1
      break
    fi
    if [ -n "${DURING_RUN_HOOK:-}" ] && [ "$hook_fired" = 0 ]; then
      if "$DURING_RUN_HOOK" "$WORKDIR"; then hook_fired=1; fi
    fi
    sleep 0.1
    waited=$((waited + 1))
  done

  if [ "$app_exited" = 1 ]; then
    wait "$APP_PID" 2>/dev/null
    APP_EXIT_CODE=$?
  else
    APP_EXIT_CODE="timeout"
  fi
  printf '%s\n' "$APP_EXIT_CODE" > "$WORKDIR/app_exit_code"
  echo "  app exited with '$APP_EXIT_CODE'" | tee -a "$WORKDIR/summary.txt"

  # Let the RMP finish flushing before teardown.
  sleep 2
  teardown

  # The trap has done its work. Disarmed so the caller's own exit path -- which
  # may remove the workdir -- does not run a second teardown that writes into a
  # summary file that is no longer there.
  trap - EXIT INT TERM
  return 0
}

#==========================================================================
# The lanes.
#==========================================================================
PFE001_FIXTURE="$REPO_ROOT/tests/fixtures/pfe001"
PFE004H_FIXTURE="$REPO_ROOT/tests/fixtures/pfe004h"

# The pfe001 instance data and the per-child block template, staged beside the
# root model because --source-root points at app/.
PFE001_EXTRAS="Sub_01.zpl choices.data rmp.data subprobs.data"
PFE004H_EXTRAS="Robot_A.zpl Robot_B.zpl"

# pfe006 is pfe001's structure file for file, so it stages
# through the same helper with the same four extras and the same root-model
# rename; only the fixture directory, the root model and the document differ.
PFE006_FIXTURE="$REPO_ROOT/tests/fixtures/pfe006"
PFE006_EXTRAS="Sub_01.zpl choices.data rmp.data subprobs.data"

new_workdir() {
  local tag="$1" dir
  dir="$REPO_ROOT/tests/e2e/.runs/$(date -u +%Y%m%dT%H%M%SZ)-$tag"
  mkdir -p "$dir"
  # HYG: the retention policy (lib.sh), as this lane's own workdir exists
  # and is the newest. Stderr only: this function's stdout IS the workdir name.
  pf_lib_prune_runs "$REPO_ROOT/tests/e2e/.runs" "${PF_RUNS_KEEP:-20}" || true
  printf '%s' "$dir"
}

finish() {
  local lane="$1" rc="$2" elapsed="$3"
  shift 3
  local dirs=("$@")
  if [ "$rc" != 0 ]; then
    echo "RESULT: FAIL ($lane, ${elapsed}s) -- workdir(s) retained: ${dirs[*]}" >&2
    return 1
  fi
  echo "RESULT: PASS ($lane, ${elapsed}s)"
  if [ "$KEEP" = 1 ]; then
    echo "workdir(s) retained: ${dirs[*]}"
  else
    echo "removing workdir(s) (pass --keep to retain): ${dirs[*]}"
    local d
    for d in "${dirs[@]}"; do rm -rf "${d:?}"; done
  fi
  return 0
}

lane_pfe001() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe001)"
  echo "=== LANE pfe001 (price-directed, both children on highs) ==="
  run_constellation "$dir" "$PFE001_FIXTURE" "Pf_e001.zpl" "Pf_e001.problem.json" "$PFE001_EXTRAS" \
    || return 1
  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  "$REPO_ROOT/tests/e2e/assert_pfe001.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe001 "$rc" "$elapsed" "$dir"
}

#--------------------------------------------------------------------------
# The two pfe006 farm lanes.
#
# Invoked exactly as the header documents:
#   tests/e2e/run_engines.sh --lane pfe006-k1   --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-farm --domain 260 --inforepo-port 12360
#
# Both use run_constellation() unchanged: the fixture is pfe001's shape with a
# different instance, so a second staging function would be a second place for
# the same six directories to be laid out slightly differently.
#--------------------------------------------------------------------------

lane_pfe006_k1() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe006-k1)"
  echo "=== LANE pfe006-k1 (the BASELINE: no speculation, ORACLE z* = -61, R1 = 7) ==="
  before_oracle "the baseline's seven rounds (R1 = 7) are the pricing campaign's own"
  run_constellation "$dir" "$PFE006_FIXTURE" "Pf_e006.zpl" "Pf_e006.problem.json" "$PFE006_EXTRAS" \
    || return 1
  LAUNCH_ENV=(env)
  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  "$REPO_ROOT/tests/e2e/assert_pfe006_k1.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe006-k1 "$rc" "$elapsed" "$dir"
}

lane_pfe006_farm() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe006-farm)"
  echo "=== LANE pfe006-farm (K = 4, epsilon 0.2, seed 20260815 on BOTH children) ==="
  before_oracle "the farm's stamps are those of the pricing campaign's rounds"
  run_constellation "$dir" "$PFE006_FIXTURE" "Pf_e006.zpl" "Pf_e006_farm.problem.json" "$PFE006_EXTRAS" \
    || return 1
  LAUNCH_ENV=(env)
  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  "$REPO_ROOT/tests/e2e/assert_pfe006_farm.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe006-farm "$rc" "$elapsed" "$dir"
}

#--------------------------------------------------------------------------
# The three proof-debt lanes.
#
# Invoked exactly as the header documents:
#   tests/e2e/run_engines.sh --lane pfe006-debt     --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-sampled  --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-escalate --domain 260 --inforepo-port 12360
#
# All three stage through run_constellation() unchanged, exactly as the two farm
# pfe006 lanes do; only the document and the environment differ.
#
# THE HOOK GOES ON THE WHOLE CONSTELLATION AND NAMES BOTH CHILDREN BY ID.
# PF_PRICING_FORCE_UNPROVEN=10058,10048 is the ID-LIST FORM: the variable
# matches a SERVICE ID so that pfe-certify's unnamed child stays a control, and
# these lanes need the opposite -- both children unproven, because a claim an
# engine proved for itself is never ledgered and these lanes are about the
# ledger. Naming both ids says that in the variable's own grammar. pfe-certify
# passes 10058 alone. A literal "1" matches nothing: it is not a service id.
#--------------------------------------------------------------------------

lane_pfe006_debt() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe006-debt)"
  echo "=== LANE pfe006-debt (terminal_only, seed 20260816, K = 1; BOTH children unproven) ==="

  LAUNCH_ENV=(env "PF_PRICING_FORCE_UNPROVEN=10058,10048")
  before_oracle "the claim ledger it checks round by round is the pricing campaign's"
  run_constellation "$dir" "$PFE006_FIXTURE" "Pf_e006.zpl" "Pf_e006_debt.problem.json" "$PFE006_EXTRAS"
  local built=$?
  LAUNCH_ENV=(env)
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  "$REPO_ROOT/tests/e2e/assert_pfe006_debt.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe006-debt "$rc" "$elapsed" "$dir"
}

lane_pfe006_sampled() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe006-sampled)"
  echo "=== LANE pfe006-sampled (sampled p = 0.5, seed 20260916, K = 1; BOTH children unproven) ==="

  LAUNCH_ENV=(env "PF_PRICING_FORCE_UNPROVEN=10058,10048")
  before_oracle "the pinned draws fall on the pricing campaign's rounds"
  run_constellation "$dir" "$PFE006_FIXTURE" "Pf_e006.zpl" "Pf_e006_sampled.problem.json" "$PFE006_EXTRAS"
  local built=$?
  LAUNCH_ENV=(env)
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  "$REPO_ROOT/tests/e2e/assert_pfe006_sampled.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe006-sampled "$rc" "$elapsed" "$dir"
}

lane_pfe006_escalate() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe006-escalate)"
  echo "=== LANE pfe006-escalate (sampled p = 0.5 + K = 4 farm; child A's claims FORCED FALSE) ==="

  # THE SECOND HOOK NAMES ONE CHILD. PF_PRICING_FORCE_FALSE_EMPTY carries the
  # SERVICE ID of child A, so child B is the control: B tells the truth all the
  # way through and its claims are the ones that must NOT produce
  # `audit_failures`.
  LAUNCH_ENV=(env "PF_PRICING_FORCE_UNPROVEN=10058,10048" "PF_PRICING_FORCE_FALSE_EMPTY=10058")
  before_oracle "the audit and the escalation it exercises are the pricing campaign's"
  run_constellation "$dir" "$PFE006_FIXTURE" "Pf_e006.zpl" "Pf_e006_escalate.problem.json" "$PFE006_EXTRAS"
  local built=$?
  LAUNCH_ENV=(env)
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  "$REPO_ROOT/tests/e2e/assert_pfe006_escalate.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe006-escalate "$rc" "$elapsed" "$dir"
}

#--------------------------------------------------------------------------
# THE THREE GATED cuOpt TWINS.
#
# Invoked exactly as the header documents, with the GPU environment applied
# PER INVOCATION and never exported into the driver shell:
#
#   env PF_E2E_CUOPT=1 \
#       PF_CUOPT_LIB=$CUOPT_VENV/lib/python3.12/site-packages/libcuopt/lib64/libcuopt.so \
#       LD_PRELOAD=$CUOPT_VENV/lib/python3.12/site-packages/nvidia/cu13/lib/libcudart.so.13 \
#       tests/e2e/run_engines.sh --lane pfe006-farm-cuopt --domain 260 --inforepo-port 12360
#
#   env PF_E2E_CUOPT=1 \
#       PF_CUOPT_LIB=$CUOPT_VENV/lib/python3.12/site-packages/libcuopt/lib64/libcuopt.so \
#       LD_PRELOAD=$CUOPT_VENV/lib/python3.12/site-packages/nvidia/cu13/lib/libcudart.so.13 \
#       tests/e2e/run_engines.sh --lane pfe006-debt-cuopt --domain 260 --inforepo-port 12360
#
#   env PF_E2E_CUOPT=1 \
#       PF_CUOPT_LIB=$CUOPT_VENV/lib/python3.12/site-packages/libcuopt/lib64/libcuopt.so \
#       LD_PRELOAD=$CUOPT_VENV/lib/python3.12/site-packages/nvidia/cu13/lib/libcudart.so.13 \
#       tests/e2e/run_engines.sh --lane pfe006-sampled-cuopt --domain 260 --inforepo-port 12360
#
# THE GATE IS CHECKED FIRST AND EXITS 0, exactly as both cuopt smoke lanes do and
# for the same reason: a lane that failed on every machine that cannot run it
# would be disabled within a week and would then prove nothing while appearing
# to. SKIPPED is a truthful outcome and is printed as one.
#
# NO PF_PRICING_FORCE_UNPROVEN AND NO PF_PRICING_FORCE_FALSE_EMPTY. No twin
# sets a hook and every twin's assert script REFUSES to pass with one set. On a
# real device cuopt answers caps().proofStatuses FALSE, so its emptiness claims
# are unproven on their own merits -- which is the one property no environment
# variable can simulate, and the reason these lanes exist at all.
#
# All three stage through run_constellation() unchanged, exactly as the five CPU
# pfe006 lanes do; only the document and the environment differ. PF_CUOPT_LIB is
# forwarded to the children through LAUNCH_ENV, the same forwarding the two
# smoke lanes use.
#--------------------------------------------------------------------------

lane_pfe006_farm_cuopt() {
  if [ "${PF_E2E_CUOPT:-}" != "1" ]; then
    echo "=== LANE pfe006-farm-cuopt ==="
    echo "RESULT: SKIPPED (gated) (pfe006-farm-cuopt) -- set PF_E2E_CUOPT=1 on a machine"
    echo "        with a real cuOpt install and a GPU. Procedure: docs/design/engine_cuopt.md s7."
    return 0
  fi

  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe006-farm-cuopt)"
  echo "=== LANE pfe006-farm-cuopt (THE FARM CUOPT TWIN: K = 4, epsilon 0.2, seed 20260815; BOTH children on cuopt) ==="

  LAUNCH_ENV=(env ${PF_CUOPT_LIB:+PF_CUOPT_LIB=$PF_CUOPT_LIB})
  before_oracle "the farm's invariants are those of the pricing campaign's rounds"
  run_constellation "$dir" "$PFE006_FIXTURE" "Pf_e006.zpl" \
    "Pf_e006_farm_cuopt.problem.json" "$PFE006_EXTRAS"
  local built=$?
  LAUNCH_ENV=(env)
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  "$REPO_ROOT/tests/e2e/assert_pfe006_farm_cuopt.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe006-farm-cuopt "$rc" "$elapsed" "$dir"
}

lane_pfe006_debt_cuopt() {
  if [ "${PF_E2E_CUOPT:-}" != "1" ]; then
    echo "=== LANE pfe006-debt-cuopt ==="
    echo "RESULT: SKIPPED (gated) (pfe006-debt-cuopt) -- set PF_E2E_CUOPT=1 on a machine"
    echo "        with a real cuOpt install and a GPU. Procedure: docs/design/engine_cuopt.md s7."
    return 0
  fi

  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe006-debt-cuopt)"
  echo "=== LANE pfe006-debt-cuopt (THE DEBT CUOPT TWIN: terminal_only, seed 20260816, K = 1; NO hook, claims are cuopt's own) ==="

  LAUNCH_ENV=(env ${PF_CUOPT_LIB:+PF_CUOPT_LIB=$PF_CUOPT_LIB})
  run_constellation "$dir" "$PFE006_FIXTURE" "Pf_e006.zpl" \
    "Pf_e006_debt_cuopt.problem.json" "$PFE006_EXTRAS"
  local built=$?
  LAUNCH_ENV=(env)
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  "$REPO_ROOT/tests/e2e/assert_pfe006_debt_cuopt.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe006-debt-cuopt "$rc" "$elapsed" "$dir"
}

lane_pfe006_sampled_cuopt() {
  if [ "${PF_E2E_CUOPT:-}" != "1" ]; then
    echo "=== LANE pfe006-sampled-cuopt ==="
    echo "RESULT: SKIPPED (gated) (pfe006-sampled-cuopt) -- set PF_E2E_CUOPT=1 on a machine"
    echo "        with a real cuOpt install and a GPU. Procedure: docs/design/engine_cuopt.md s7."
    return 0
  fi

  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe006-sampled-cuopt)"
  echo "=== LANE pfe006-sampled-cuopt (THE SAMPLED CUOPT TWIN: sampled p = 0.5, seed 20260916, K = 1; NO hook, claims are cuopt's own) ==="

  LAUNCH_ENV=(env ${PF_CUOPT_LIB:+PF_CUOPT_LIB=$PF_CUOPT_LIB})
  run_constellation "$dir" "$PFE006_FIXTURE" "Pf_e006.zpl" \
    "Pf_e006_sampled_cuopt.problem.json" "$PFE006_EXTRAS"
  local built=$?
  LAUNCH_ENV=(env)
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  "$REPO_ROOT/tests/e2e/assert_pfe006_sampled_cuopt.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe006-sampled-cuopt "$rc" "$elapsed" "$dir"
}

#--------------------------------------------------------------------------
# THE THREE RIDER-TIMEOUT LANES.
#
# Invoked exactly as the header documents:
#   tests/e2e/run_engines.sh --lane pfe006-rider-fail      --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-rider-recover   --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-rider-departed  --domain 260 --inforepo-port 12360
#
# All three stage through run_constellation() unchanged, exactly as the five
# CPU pfe006 lanes do; only the document and the environment differ. They run
# the three rider-timeout fixtures, and together
# they are what earns the BEHAVIOUR half of docs/design/rider_timeouts.md --
# the detector, the retry loop, the fail_run response, the failure record and
# the evidence seam.
#
# THE STALL HOOK IS SET HERE AND NOWHERE ELSE.
# PF_PRICING_FORCE_RIDER_STALL=<id>[:<n>][:depart][,...] makes the named child
# withhold its CERTIFY-RIDER reply -- and only that reply; an ordinary k = 1
# pricing exchange and a farmed exchange are untouched. It is applied with an
# `env` prefix per child through LAUNCH_ENV, never exported into this shell,
# exactly as PF_PRICING_FORCE_FALSE_EMPTY is applied on pfe006-escalate. The
# inherited-matrix driver asserts it UNSET at both ends of both runs.
#
# ALL THREE ALSO CARRY PF_PRICING_FORCE_UNPROVEN=10058,10048 -- the id-list
# form -- for the reason the three proof-debt lanes carry it: both children
# bind highs, highs answers caps().proofStatuses TRUE, and without the hook
# every emptiness claim would be proven by its own engine, nothing would be
# ledgered, and no rider would ever be issued for a timeout to happen to
# (tests/fixtures/pfe006/README.md s6.2).
#
# NONE OF THE THREE JOINS `--lane all`, for the reason the farm, proof-debt and
# gated lanes do not: `all` stays the seven CPU lanes, compared byte for byte
# against their own baseline.
#
# WHY THE TWO SLOW ONES ARE SLOW, stated so that nobody "speeds them up".
# The fail lane spends three 5-second deadlines and the recover lane two
# 15-second ones, because a timeout lane's whole subject is time passing. The
# deadlines are the FIXTURES'; they are not tuning
# knobs, and shortening one would change what the lane measures.
#--------------------------------------------------------------------------

#--------------------------------------------------------------------------
# THE MIXED-POLICY LANE.
#
#   tests/e2e/run_engines.sh --lane pfe006-mixed-policy --domain 260 --inforepo-port 12360
#
# Staged through run_constellation() unchanged, exactly as the five CPU pfe006
# lanes are; only the document and the environment differ.
#
# WHY IT EXISTS. A candidate-terminal predicate that judged a block carrying NO
# certification policy by MEMBERSHIP in blocksAnswered rather than by the alpha
# inequality would let a block whose exact engine answered the terminal round
# with its best NON-IMPROVING point declare the round non-terminal -- and the
# interception that settles the OTHER child's terminal claim would never run.
# Measured so: the run converged, reported `optimal / -61.0 / proved`, and
# never asked anyone to prove the claim it had ledgered. The answer right and
# the proof absent is the one outcome the certification mechanism exists to
# make impossible.
#
# THE HOOK NAMES CHILD A ONLY, and that is the point: child A is the only child
# with a policy, and child B's honest non-improving point is the thing the
# predicate has to judge. A hook on child B would replace the measurement
# with a manufactured one.
#
# NOT IN `--lane all`, for the reason none of the lanes above is.
#--------------------------------------------------------------------------

#--------------------------------------------------------------------------
# THE FOUR TERMINAL-INVARIANT LANES.
#
#   tests/e2e/run_engines.sh --lane pfe006-rider-unsettled        --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-rider-unsettled-false  --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-stale-caught           --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-inline-unsettled       --domain 260 --inforepo-port 12360
#
# All four stage through run_constellation() unchanged, exactly as the three rider-timeout
# rider lanes do; only the document and the environment differ. What they measure
# is the ONE thing the three rider-timeout lanes cannot: a document that carries NO
# riderTimeout block, so no configured response exists and only the STRUCTURAL
# floor is left.
#
# THE SET, and why it takes four lanes and not one.
#
#   pfe006-rider-unsettled         the SHAPE of the hole: a terminal
#                                  claim nobody answered, on a document that asked
#                                  for nothing. Without the floor: optimal / proved /
#                                  exit 0 / serviceErrors [].
#   pfe006-rider-unsettled-false   the COST of it: the same silence
#                                  over a lie that withheld a column, reported as
#                                  `optimal -59.75 proved gap 0.0` against a true
#                                  optimum of -61.0.
#   pfe006-stale-caught            the SAME LIE with the certifier free to answer:
#                                  the `audit_fail` fires, the run escalates, and the
#                                  answer is RIGHT. Without this lane the pair
#                                  would only show that a silenced certifier stops
#                                  a run.
#   pfe006-inline-unsettled        the stamp that COUNTED a claim nobody answered
#                                  -- the hole that makes the
#                                  settlement record itself false.
#
# PF_SUBPROB_REPLY_TIMEOUT_SECONDS=20 ON THREE OF THEM, and it is not tuning. With
# no riderTimeout block the wait IS the deployment ceiling (pfRiderWait()'s first
# return), whose default is 600 seconds. 20 is the smallest value that still lets
# the CONTROL child answer inside the same wait on this fixture, and the control
# is half of every one of these lanes. pfe006-stale-caught does not set it: no
# rider is withheld there, so nothing waits.
#
# THE STALE HOOK ARM IS USED HERE AND NOWHERE ELSE.
# PF_PRICING_FORCE_FALSE_EMPTY=<id>:from=<n>:stale re-offers the FIRST point the
# named child returned in the run. It exists because a manufactured EMPTY
# vector leaves the block out of blocksAnswered and DIP re-prices it with its own
# CBC, so an empty-vector lie never could have moved the answer. Only a
# non-improving POINT can.
#
# NONE JOINS `--lane all`, for the reason none of the lanes above does.
#--------------------------------------------------------------------------

lane_pfe006_rider_unsettled() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe006-rider-unsettled)"
  echo "=== LANE pfe006-rider-unsettled (terminal_only, NO riderTimeout; child A withholds the TERMINAL rider -- TI-D R1) ==="

  LAUNCH_ENV=(env "PF_PRICING_FORCE_UNPROVEN=10058,10048" \
    "PF_PRICING_FORCE_RIDER_STALL=10058" \
    "PF_SUBPROB_REPLY_TIMEOUT_SECONDS=20")
  run_constellation "$dir" "$PFE006_FIXTURE" "Pf_e006.zpl" \
    "Pf_e006_debt.problem.json" "$PFE006_EXTRAS"
  local built=$?
  LAUNCH_ENV=(env)
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  env "PF_PRICING_FORCE_UNPROVEN=10058,10048" "PF_PRICING_FORCE_RIDER_STALL=10058" \
    "$REPO_ROOT/tests/e2e/assert_pfe006_rider_unsettled.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe006-rider-unsettled "$rc" "$elapsed" "$dir"
}

lane_pfe006_rider_unsettled_false() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe006-rider-unsettled-false)"
  echo "=== LANE pfe006-rider-unsettled-false (child B withholds a COLUMN and then the rider -- TI-FD run 7's wrong answer) ==="

  LAUNCH_ENV=(env "PF_PRICING_FORCE_UNPROVEN=10058,10048" \
    "PF_PRICING_FORCE_FALSE_EMPTY=10048:from=5:stale" \
    "PF_PRICING_FORCE_RIDER_STALL=10048" \
    "PF_SUBPROB_REPLY_TIMEOUT_SECONDS=20")
  before_oracle "the rider it stalls goes out at the pricing campaign's terminal round"
  run_constellation "$dir" "$PFE006_FIXTURE" "Pf_e006.zpl" \
    "Pf_e006_debt.problem.json" "$PFE006_EXTRAS"
  local built=$?
  LAUNCH_ENV=(env)
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  env "PF_PRICING_FORCE_UNPROVEN=10058,10048" \
    "PF_PRICING_FORCE_FALSE_EMPTY=10048:from=5:stale" \
    "PF_PRICING_FORCE_RIDER_STALL=10048" \
    "$REPO_ROOT/tests/e2e/assert_pfe006_rider_unsettled_false.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe006-rider-unsettled-false "$rc" "$elapsed" "$dir"
}

lane_pfe006_stale_caught() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe006-stale-caught)"
  echo "=== LANE pfe006-stale-caught (the SAME lie, NO stall: the certifier answers, the audit fires, the answer is right) ==="

  LAUNCH_ENV=(env "PF_PRICING_FORCE_UNPROVEN=10058,10048" \
    "PF_PRICING_FORCE_FALSE_EMPTY=10048:from=5:stale")
  before_oracle "the lie it plants is at the pricing campaign's round 5"
  run_constellation "$dir" "$PFE006_FIXTURE" "Pf_e006.zpl" \
    "Pf_e006_debt.problem.json" "$PFE006_EXTRAS"
  local built=$?
  LAUNCH_ENV=(env)
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  env "PF_PRICING_FORCE_UNPROVEN=10058,10048" \
    "PF_PRICING_FORCE_FALSE_EMPTY=10048:from=5:stale" \
    "$REPO_ROOT/tests/e2e/assert_pfe006_stale_caught.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe006-stale-caught "$rc" "$elapsed" "$dir"
}

lane_pfe006_inline_unsettled() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe006-inline-unsettled)"
  echo "=== LANE pfe006-inline-unsettled (escalate document; the HONEST child withholds an INLINE rider -- TI-FD F4b) ==="

  LAUNCH_ENV=(env "PF_PRICING_FORCE_UNPROVEN=10058,10048" \
    "PF_PRICING_FORCE_FALSE_EMPTY=10058" \
    "PF_PRICING_FORCE_RIDER_STALL=10048" \
    "PF_SUBPROB_REPLY_TIMEOUT_SECONDS=20")
  before_oracle "the inline rider it stalls belongs to the pricing campaign's escalation"
  run_constellation "$dir" "$PFE006_FIXTURE" "Pf_e006.zpl" \
    "Pf_e006_escalate.problem.json" "$PFE006_EXTRAS"
  local built=$?
  LAUNCH_ENV=(env)
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  env "PF_PRICING_FORCE_UNPROVEN=10058,10048" "PF_PRICING_FORCE_FALSE_EMPTY=10058" \
    "PF_PRICING_FORCE_RIDER_STALL=10048" \
    "$REPO_ROOT/tests/e2e/assert_pfe006_inline_unsettled.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe006-inline-unsettled "$rc" "$elapsed" "$dir"
}

lane_pfe006_mixed_policy() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe006-mixed-policy)"
  echo "=== LANE pfe006-mixed-policy (child A terminal_only; child B NO guarantee -- TI-FD F4a) ==="

  LAUNCH_ENV=(env "PF_PRICING_FORCE_UNPROVEN=10058")
  run_constellation "$dir" "$PFE006_FIXTURE" "Pf_e006.zpl" \
    "Pf_e006_mixed.problem.json" "$PFE006_EXTRAS"
  local built=$?
  LAUNCH_ENV=(env)
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  env "PF_PRICING_FORCE_UNPROVEN=10058" \
    "$REPO_ROOT/tests/e2e/assert_pfe006_mixed_policy.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe006-mixed-policy "$rc" "$elapsed" "$dir"
}

lane_pfe006_rider_fail() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe006-rider-fail)"
  echo "=== LANE pfe006-rider-fail (terminal_only + riderTimeout 5.0s/2 retries/fail_run; child A withholds EVERY rider reply) ==="

  # THE STALL NAMES ONE CHILD. Child B is the control: same document, same
  # deadline, not named by the hook, and its rider must answer and settle.
  LAUNCH_ENV=(env "PF_PRICING_FORCE_UNPROVEN=10058,10048" "PF_PRICING_FORCE_RIDER_STALL=10058")
  run_constellation "$dir" "$PFE006_FIXTURE" "Pf_e006.zpl" \
    "Pf_e006_rider_fail.problem.json" "$PFE006_EXTRAS"
  local built=$?
  LAUNCH_ENV=(env)
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  env "PF_PRICING_FORCE_UNPROVEN=10058,10048" "PF_PRICING_FORCE_RIDER_STALL=10058" \
    "$REPO_ROOT/tests/e2e/assert_pfe006_rider_fail.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe006-rider-fail "$rc" "$elapsed" "$dir"
}

lane_pfe006_rider_recover() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe006-rider-recover)"
  echo "=== LANE pfe006-rider-recover (terminal_only + riderTimeout 15.0s/3 retries/fail_run; child A withholds TWO rider replies then answers) ==="

  LAUNCH_ENV=(env "PF_PRICING_FORCE_UNPROVEN=10058,10048" "PF_PRICING_FORCE_RIDER_STALL=10058:2")
  before_oracle "the rider it stalls goes out at the pricing campaign's terminal round"
  run_constellation "$dir" "$PFE006_FIXTURE" "Pf_e006.zpl" \
    "Pf_e006_rider_recover.problem.json" "$PFE006_EXTRAS"
  local built=$?
  LAUNCH_ENV=(env)
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  env "PF_PRICING_FORCE_UNPROVEN=10058,10048" "PF_PRICING_FORCE_RIDER_STALL=10058:2" \
    "$REPO_ROOT/tests/e2e/assert_pfe006_rider_recover.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe006-rider-recover "$rc" "$elapsed" "$dir"
}

lane_pfe006_rider_departed() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe006-rider-departed)"
  echo "=== LANE pfe006-rider-departed (terminal_only + riderTimeout 5.0s/4 retries/fail_run; BOTH children withhold the rider reply and LEAVE) ==="

  # BOTH children depart, and the assert script's header says why: the evidence
  # seam's permitted surface yields COUNTS and not identities, so a DEPARTED
  # observation is only attributable when every peer that is ever present is
  # gone. Departing one child would be answered `unknown` -- correctly, and
  # uninformatively.
  LAUNCH_ENV=(env "PF_PRICING_FORCE_UNPROVEN=10058,10048" \
    "PF_PRICING_FORCE_RIDER_STALL=10058:depart,10048:depart")
  run_constellation "$dir" "$PFE006_FIXTURE" "Pf_e006.zpl" \
    "Pf_e006_rider_departed.problem.json" "$PFE006_EXTRAS"
  local built=$?
  LAUNCH_ENV=(env)
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  env "PF_PRICING_FORCE_UNPROVEN=10058,10048" \
    "PF_PRICING_FORCE_RIDER_STALL=10058:depart,10048:depart" \
    "$REPO_ROOT/tests/e2e/assert_pfe006_rider_departed.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe006-rider-departed "$rc" "$elapsed" "$dir"
}

#--------------------------------------------------------------------------
# THE POLICY BLOCK'S LEAF FAILS AT
# THE TERMINAL ROUND.
#
#   tests/e2e/run_engines.sh --lane pfe006-k1-fail --domain 260 --inforepo-port 12360
#
# The policy-carrying K = 1 document (Pf_e006_debt.problem.json: terminal_only
# on both children, no riderTimeout -- the pfe006-debt lane's own fixture,
# untouched) with PF_PRICING_FORCE_UNPROVEN=10058,10048 exactly as that lane
# carries it, and ONE fault: PF_CHAOS=fail_reply_at_round:7 on child A's launch
# line (sub1, service 10058) and nowhere else, through --chaos's own mechanism
# (the env prefix on the one launch line). Round 7 is the terminal round the
# reference runs of pfe006-k1 and pfe006-debt give (R1 = 7):
# child A's 7th cost reply is reported as a solver failure instead, by the
# path a real failure takes (pf_Chaos.h). The verdict is
# assert_pfe006_k1_fail.sh's: the product's own records -- the leaf's failure
# record, the master's routing and resolution, the campaign's end by name --
# never the fault's own line. Not in `--lane all`.
#--------------------------------------------------------------------------
lane_pfe006_k1_fail() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe006-k1-fail)"
  echo "=== LANE pfe006-k1-fail (terminal_only on both children, K = 1; child A reports a solver failure at round 7 -- B36 row 11) ==="

  # THE FAULT ON ONE LINE, in --chaos's shape, set by the lane itself so the
  # registration carries no spec; a --chaos given on the command line beside
  # it is refused rather than silently replaced.
  if [ -n "$CHAOS_SERVICE" ]; then
    echo "run_engines.sh: pfe006-k1-fail sets its own fault (sub1=fail_reply_at_round:7); --chaos may not be given with it" >&2
    return 1
  fi
  CHAOS_SERVICE="sub1"
  CHAOS_SPEC="fail_reply_at_round:7"
  LAUNCH_ENV=(env "PF_PRICING_FORCE_UNPROVEN=10058,10048")
  before_oracle "the fault is aimed at the pricing campaign's round 7"
  run_constellation "$dir" "$PFE006_FIXTURE" "Pf_e006.zpl" \
    "Pf_e006_debt.problem.json" "$PFE006_EXTRAS"
  local built=$?
  LAUNCH_ENV=(env)
  CHAOS_SERVICE=""
  CHAOS_SPEC=""
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  env "PF_PRICING_FORCE_UNPROVEN=10058,10048" \
    "$REPO_ROOT/tests/e2e/assert_pfe006_k1_fail.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe006-k1-fail "$rc" "$elapsed" "$dir"
}

#--------------------------------------------------------------------------
# THE RIDER'S REPLY DROPPED ONCE.
#
#   tests/e2e/run_engines.sh --lane pfe006-rider-drop --domain 260 --inforepo-port 12360
#
# The T1 fixture (Pf_e006_rider_fail.problem.json: terminal_only + riderTimeout
# 5.0 s / 2 retries / fail_run on both children, untouched) with
# PF_PRICING_FORCE_UNPROVEN=10058,10048 as the rider lanes carry it, and ONE
# fault: PF_CHAOS=drop_rider_reply on child A's launch line (sub1, 10058) and
# nowhere else, through --chaos's own mechanism. Child A drops the FIRST
# certify-rider reply it would publish and answers the re-issue: the master's
# deadline expires once, the rider is re-issued once, the re-issue settles the
# claim and the run converges -- fail_run, though named by the document, is
# never reached. No rider lane drives the stall hook's `:1` (fail withholds
# every reply, recover two, departed leaves), so this is the lane that measures
# one dropped reply. The verdict is assert_pfe006_rider_drop.sh's. Not in
# `--lane all`.
#--------------------------------------------------------------------------
lane_pfe006_rider_drop() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe006-rider-drop)"
  echo "=== LANE pfe006-rider-drop (terminal_only + riderTimeout 5.0s/2 retries/fail_run; child A DROPS its first rider reply, then answers -- FI-E) ==="

  if [ -n "$CHAOS_SERVICE" ]; then
    echo "run_engines.sh: pfe006-rider-drop sets its own fault (sub1=drop_rider_reply); --chaos may not be given with it" >&2
    return 1
  fi
  CHAOS_SERVICE="sub1"
  CHAOS_SPEC="drop_rider_reply"
  LAUNCH_ENV=(env "PF_PRICING_FORCE_UNPROVEN=10058,10048")
  before_oracle "the rider reply it drops is the pricing campaign's terminal rider's"
  run_constellation "$dir" "$PFE006_FIXTURE" "Pf_e006.zpl" \
    "Pf_e006_rider_fail.problem.json" "$PFE006_EXTRAS"
  local built=$?
  LAUNCH_ENV=(env)
  CHAOS_SERVICE=""
  CHAOS_SPEC=""
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  env "PF_PRICING_FORCE_UNPROVEN=10058,10048" \
    "$REPO_ROOT/tests/e2e/assert_pfe006_rider_drop.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe006-rider-drop "$rc" "$elapsed" "$dir"
}

#--------------------------------------------------------------------------
# A RIDER WHOSE CANDIDATE SOLVE FAILED.
#
#   tests/e2e/run_engines.sh --lane pfe006-rider-candidate --domain 260 --inforepo-port 12360
#
# pfe006-debt's own configuration (Pf_e006_debt.problem.json, untouched:
# terminal_only on both children; PF_PRICING_FORCE_UNPROVEN=10058,10048) and
# ONE fault: PF_CHAOS=fail_rider_candidate on child A's launch line (sub1,
# 10058) and nowhere else, through --chaos's own mechanism. On every request
# that carries a certify rider, child A's candidate answer is discarded as a
# failed solve. A rider forces the certification whatever the candidate did:
# child A goes to its certifier, the certifier's answer is the reply, the
# master routes no failure and waits out no deadline, and the run ends with
# pfe006-debt's own ledger. The verdict is assert_pfe006_rider_candidate.sh's,
# which runs assert_pfe006_debt.sh on the same records. Not in `--lane all`.
#--------------------------------------------------------------------------
lane_pfe006_rider_candidate() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe006-rider-candidate)"
  echo "=== LANE pfe006-rider-candidate (terminal_only, K = 1; BOTH children unproven; child A's candidate solve FAILS on every rider) ==="

  if [ -n "$CHAOS_SERVICE" ]; then
    echo "run_engines.sh: pfe006-rider-candidate sets its own fault (sub1=fail_rider_candidate); --chaos may not be given with it" >&2
    return 1
  fi
  CHAOS_SERVICE="sub1"
  CHAOS_SPEC="fail_rider_candidate"
  LAUNCH_ENV=(env "PF_PRICING_FORCE_UNPROVEN=10058,10048")
  before_oracle "the riders whose candidates fail are the pricing campaign's terminal riders"
  run_constellation "$dir" "$PFE006_FIXTURE" "Pf_e006.zpl" "Pf_e006_debt.problem.json" "$PFE006_EXTRAS"
  local built=$?
  LAUNCH_ENV=(env)
  CHAOS_SERVICE=""
  CHAOS_SPEC=""
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  env "PF_PRICING_FORCE_UNPROVEN=10058,10048" \
    "$REPO_ROOT/tests/e2e/assert_pfe006_rider_candidate.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe006-rider-candidate "$rc" "$elapsed" "$dir"
}

#--------------------------------------------------------------------------
# A STOP, AND A SPOT UPDATE, SENT
# DURING THE RIDER WAIT.
#
#   tests/e2e/run_engines.sh --lane pfe006-rider-stop   --domain 260 --inforepo-port 12360
#   tests/e2e/run_engines.sh --lane pfe006-rider-update --domain 260 --inforepo-port 12360
#
# Both stage the T1 fixture (Pf_e006_rider_fail.problem.json, untouched) with
# the rider lanes' environment and the stall hook on child A for EVERY rider
# reply (PF_PRICING_FORCE_RIDER_STALL=10058), which holds the master's rider
# wait open for three 5-second deadlines at the terminal round; inside that
# window the lane's hook -- DURING_RUN_HOOK, polled by run_constellation()'s
# wait loop until it fires -- sends ONE command from the application's own
# directory against the campaign's topology snapshot, in the shape
# run_nested.sh's stop lane and update lane send theirs (issue_command,
# issue_update), its document written into the workdir from the lane's own
# ids as those lanes write theirs:
#
#   pfe006-rider-stop     pf.problem_command.v1, verb stop, target `root`
#                         (control_plane.md s9.2: a stop that reaches a root
#                         inside its campaign ends it at its next round head,
#                         halted, exit 12), sent
#                         the moment the master's rider to child A is out
#   pfe006-rider-update   pf.problem_update.v1, merge_patch on /execution
#                         alone (the results window), interrupt never, sent at
#                         the same moment
#
# The verdicts are assert_pfe006_rider_stop.sh's and
# assert_pfe006_rider_update.sh's: what the run showed, pinned. Neither is in
# `--lane all`.
#--------------------------------------------------------------------------
rider_wait_open() {   # $1 workdir: true once the master's first rider to child A is out
  grep -aqE 'phase=rider_publish; round=[0-9]+; block=[0-9]+; subproblem_service_id=10058; iteration=[0-9]+; outcome=sent' "$1/rmp.err" 2>/dev/null \
    && [ -s "$1/app/results.json.topology.json" ]
}

rider_stop_hook() {
  local w="$1"
  rider_wait_open "$w" || return 1
  printf '{\n  "schemaVersion": "pf.problem_command.v1",\n  "command": {\n    "id": "pfe006_rider_stop_root",\n    "problemId": "pfe006_rider_fail",\n    "verb": "stop",\n    "targets": {\n      "nodeIds": ["root"]\n    },\n    "applyToChildren": false\n  }\n}\n' \
    > "$w/app/stop_root.json"
  echo "--- stop root during the rider wait (against app/results.json.topology.json) ---" | tee -a "$w/summary.txt"
  date -u +%Y-%m-%dT%H:%M:%S.%3NZ > "$w/cmd_stop_root_sent_utc"
  ( cd "$w/app" && exec stdbuf -oL -eL ./pf_App \
      --command stop_root.json \
      --against results.json.topology.json \
      --wait 20 \
      "${PF_ADDRESS_ARGS[@]+"${PF_ADDRESS_ARGS[@]}"}" -DCPSInfoRepo "$INFOREPO_HOST:$INFOREPO_PORT" ) \
    > "$w/cmd_stop_root.out" 2> "$w/cmd_stop_root.err"
  printf '%s\n' "$?" > "$w/cmd_stop_root_exit_code"
  date -u +%Y-%m-%dT%H:%M:%S.%3NZ > "$w/cmd_stop_root_exit_utc"
  echo "  command stop root: exit $(cat "$w/cmd_stop_root_exit_code") ($(cat "$w/cmd_stop_root_sent_utc") -> $(cat "$w/cmd_stop_root_exit_utc"))" | tee -a "$w/summary.txt"
  return 0
}

rider_update_hook() {
  local w="$1"
  rider_wait_open "$w" || return 1
  printf '{\n  "schemaVersion": "pf.problem_update.v1",\n  "update": {\n    "id": "pfe006_rider_update_window",\n    "problemId": "pfe006_rider_fail",\n    "baseRevision": 1,\n    "mode": "merge_patch",\n    "interrupt": "never",\n    "description": "net4e (NE-2 b): an execution-only change, the results window, sent while the master waits on a certify rider."\n  },\n  "payload": {\n    "execution": {\n      "results": {\n        "waitSeconds": 600\n      }\n    }\n  }\n}\n' \
    > "$w/app/update_window.json"
  echo "--- update (results window) during the rider wait (against app/results.json.topology.json) ---" | tee -a "$w/summary.txt"
  date -u +%Y-%m-%dT%H:%M:%S.%3NZ > "$w/upd_rider_sent_utc"
  ( cd "$w/app" && exec stdbuf -oL -eL ./pf_App \
      --update update_window.json \
      --against results.json.topology.json \
      --source-root "$w/app" \
      --out results_upd \
      "${PF_ADDRESS_ARGS[@]+"${PF_ADDRESS_ARGS[@]}"}" -DCPSInfoRepo "$INFOREPO_HOST:$INFOREPO_PORT" ) \
    > "$w/upd_rider.out" 2> "$w/upd_rider.err"
  printf '%s\n' "$?" > "$w/upd_rider_exit_code"
  date -u +%Y-%m-%dT%H:%M:%S.%3NZ > "$w/upd_rider_exit_utc"
  echo "  update during the rider wait: exit $(cat "$w/upd_rider_exit_code") ($(cat "$w/upd_rider_sent_utc") -> $(cat "$w/upd_rider_exit_utc"))" | tee -a "$w/summary.txt"
  return 0
}

lane_pfe006_rider_stop() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe006-rider-stop)"
  echo "=== LANE pfe006-rider-stop (T1: deadline 5.0s/2 retries/fail_run; child A withholds EVERY rider reply; a STOP at the root during the rider wait -- B36 row 13) ==="

  LAUNCH_ENV=(env "PF_PRICING_FORCE_UNPROVEN=10058,10048" "PF_PRICING_FORCE_RIDER_STALL=10058")
  before_oracle "the command is aimed at the pricing campaign's terminal rider"
  DURING_RUN_HOOK=rider_stop_hook
  run_constellation "$dir" "$PFE006_FIXTURE" "Pf_e006.zpl" \
    "Pf_e006_rider_fail.problem.json" "$PFE006_EXTRAS"
  local built=$?
  DURING_RUN_HOOK=""
  LAUNCH_ENV=(env)
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  env "PF_PRICING_FORCE_UNPROVEN=10058,10048" "PF_PRICING_FORCE_RIDER_STALL=10058" \
    "$REPO_ROOT/tests/e2e/assert_pfe006_rider_stop.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe006-rider-stop "$rc" "$elapsed" "$dir"
}

lane_pfe006_rider_update() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe006-rider-update)"
  echo "=== LANE pfe006-rider-update (T1: deadline 5.0s/2 retries/fail_run; child A withholds EVERY rider reply; a SPOT UPDATE during the rider wait -- B36 row 13) ==="

  LAUNCH_ENV=(env "PF_PRICING_FORCE_UNPROVEN=10058,10048" "PF_PRICING_FORCE_RIDER_STALL=10058")
  before_oracle "the command is aimed at the pricing campaign's terminal rider"
  DURING_RUN_HOOK=rider_update_hook
  run_constellation "$dir" "$PFE006_FIXTURE" "Pf_e006.zpl" \
    "Pf_e006_rider_fail.problem.json" "$PFE006_EXTRAS"
  local built=$?
  DURING_RUN_HOOK=""
  LAUNCH_ENV=(env)
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  env "PF_PRICING_FORCE_UNPROVEN=10058,10048" "PF_PRICING_FORCE_RIDER_STALL=10058" \
    "$REPO_ROOT/tests/e2e/assert_pfe006_rider_update.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe006-rider-update "$rc" "$elapsed" "$dir"
}

lane_pfe004h() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe004h)"
  echo "=== LANE pfe004h (resource-directed Benders, master + recourse on highs) ==="
  run_constellation "$dir" "$PFE004H_FIXTURE" "Pf_e004h.zpl" "Pf_e004h.problem.json" "$PFE004H_EXTRAS" \
    || return 1
  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  "$REPO_ROOT/tests/e2e/assert_pfe004h.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe004h "$rc" "$elapsed" "$dir"
}

lane_pfe_mixed() {
  local start mixed_dir defaults_dir rc elapsed
  start=$(date +%s)
  echo "=== LANE pfe-mixed (sub1 symphony, sub2 highs; plus the all-defaults control) ==="

  # TWO CONSTELLATIONS IN SEQUENCE, NOT ONE WITH TWO SUBMISSIONS. The control
  # run has to resolve the ROLE DEFAULT from an absent binding, and a service
  # that had already been set up by the mixed submission would be answering
  # about a document it had seen. Separate constellations make the control a
  # genuine cold resolution of the default.
  mixed_dir="$(new_workdir pfe-mixed)"
  run_constellation "$mixed_dir" "$PFE001_FIXTURE" "Pf_e001.zpl" \
    "Pf_e001_mixed.problem.json" "$PFE001_EXTRAS" || return 1

  defaults_dir="$(new_workdir pfe-mixed-defaults)"
  run_constellation "$defaults_dir" "$PFE001_FIXTURE" "Pf_e001.zpl" \
    "Pf_e001_defaults.problem.json" "$PFE001_EXTRAS" || return 1

  echo "--- asserting ---" | tee -a "$mixed_dir/summary.txt"
  "$REPO_ROOT/tests/e2e/assert_pfe_mixed.sh" "$mixed_dir" "$defaults_dir" 2>&1 \
    | tee -a "$mixed_dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe-mixed "$rc" "$elapsed" "$mixed_dir" "$defaults_dir"
}

#==========================================================================
# THE cuOpt LANES.
#==========================================================================

# THE cuOpt DOCUMENTS LIVE BESIDE THEIR MODELS, NOT IN A FIXTURE OF THEIR OWN.
#
# The first draft put both in tests/fixtures/pfe-cuopt/ and pf_Catalog_Tests
# caught it: that suite ingests EVERY *.problem.json under tests/fixtures/ and
# requires each one's model references to resolve within its own directory,
# with exactly one known gap (the harness-staged Pf.zpl). A document sitting
# apart from its models leaves every reference unresolved.
#
# Moving them beside their models is the better arrangement anyway, and for a
# reason this campaign already cares about: the smoke lane's parity claim is
# that cuopt and highs are handed THE SAME INSTANCE. With one copy of each
# model file that is structural. With two copies it would be a promise that
# could drift silently -- the same argument assert_pfe004h.sh makes by READING
# pf004b's oracle instead of re-typing it.
PFE001_CUOPT_DOC="$REPO_ROOT/tests/fixtures/pfe001/Pf_ecuopt_legal.problem.json"
PFE004H_CUOPT_DOC="$REPO_ROOT/tests/fixtures/pfe004h/Pf_ecuopt_master.problem.json"

#--------------------------------------------------------------------------
# THE STUB, BUILT ON DEMAND.
#
# tests/tools/cuopt_stub/cuopt_stub.c is a plain C file that includes nothing
# from this tree -- deliberately, because the act under test is a dlopen of a
# FOREIGN library. That property is what lets this function compile it with a
# bare `cc -shared` instead of requiring the operator to have configured a
# -DPF_BUILD_TEST_TOOLS=ON build directory. A lane that only ran under a
# particular configure is a lane that stops being run.
#
# PF_CUOPT_STUB overrides, for an operator who already has one built.
#
# Echoes the resulting path on stdout; empty on failure.
#--------------------------------------------------------------------------
build_stub() {
  local dest="$1"
  if [ -n "${PF_CUOPT_STUB:-}" ] && [ -f "${PF_CUOPT_STUB}" ]; then
    printf '%s' "${PF_CUOPT_STUB}"
    return 0
  fi
  if [ -f "$BUILD_DIR/libcuopt_stub.so" ]; then
    printf '%s' "$BUILD_DIR/libcuopt_stub.so"
    return 0
  fi
  cc -shared -fPIC -std=c99 -o "$dest" \
     "$REPO_ROOT/tests/tools/cuopt_stub/cuopt_stub.c" 2>"$dest.buildlog" || return 1
  printf '%s' "$dest"
}

#--------------------------------------------------------------------------
# ONE VALIDATION RUN.
#
# Stages the model files the document names, runs pf_App --dry-run under the
# given environment, and records the exit code beside the captured streams.
#
# The `env` PREFIX rather than an export, exactly as every other launch in this
# file applies it and as DELTAS (6) requires: the probe reads its two variables
# per process, and a run in the same shell afterwards must be unaffected.
#
#   $1 workdir  $2 tag  $3 root model (staged as Pf.zpl)  $4 extras
#   $5 document $6...   environment assignments for `env`
#--------------------------------------------------------------------------
validate_document() {
  local workdir="$1" tag="$2" root_model="$3" extras="$4" document="$5"
  shift 5

  local stage="$workdir/$tag"
  mkdir -p "$stage"
  cp -f "$root_model" "$stage/Pf.zpl" || return 1
  local extra
  for extra in $extras; do
    cp -f "$extra" "$stage/" || return 1
  done
  cp -f "$document" "$stage/" || return 1

  local docname
  docname="$(basename "$document")"

  ( cd "$stage" && exec env "$@" "$BUILD_DIR/pf_App" \
      --problem "$stage/$docname" --source-root "$stage" --dry-run ) \
    > "$workdir/$tag.out" 2> "$workdir/$tag.err"
  printf '%s\n' "$?" > "$workdir/${tag}_exit"
  return 0
}

PFE001_MODELS="$REPO_ROOT/tests/fixtures/pfe001/Sub_01.zpl \
$REPO_ROOT/tests/fixtures/pfe001/choices.data \
$REPO_ROOT/tests/fixtures/pfe001/rmp.data \
$REPO_ROOT/tests/fixtures/pfe001/subprobs.data"

# The LP-relaxed pair under tests/fixtures/pfe001/relaxed/ (stage_relaxed_pfe001's
# transform applied to the originals) with the originals' three .data files.
# The two stub lanes stage these for Pf_ecuopt_legal, so the cuopt document
# they validate prices a continuous block; the originals stay the MIP fixture.
PFE001_RELAXED_MODELS="$REPO_ROOT/tests/fixtures/pfe001/relaxed/Sub_01.zpl \
$REPO_ROOT/tests/fixtures/pfe001/choices.data \
$REPO_ROOT/tests/fixtures/pfe001/rmp.data \
$REPO_ROOT/tests/fixtures/pfe001/subprobs.data"

PFE004H_MODELS="$REPO_ROOT/tests/fixtures/pfe004h/Robot_A.zpl \
$REPO_ROOT/tests/fixtures/pfe004h/Robot_B.zpl"

lane_pfe_cuopt_refusal() {
  local start dir rc elapsed stub
  start=$(date +%s)
  dir="$(new_workdir pfe-cuopt-refusal)"
  echo "=== LANE pfe-cuopt-refusal (both refusing branches: executability, then role) ==="

  stub="$(build_stub "$dir/libcuopt_stub.so")"
  if [ -z "$stub" ]; then
    echo "FAIL: could not build the cuopt stub" >&2
    echo "RESULT: FAIL (pfe-cuopt-refusal, 0s) -- workdir(s) retained: $dir" >&2
    return 1
  fi
  printf '%s' "$stub" > "$dir/stub_path"
  echo "  stub: $stub"

  # BRANCH 1 -- a LEGAL role with the probe FORCED unavailable.
  validate_document "$dir" branch1 \
    "$REPO_ROOT/tests/fixtures/pfe001/relaxed/Pf_e001.zpl" "$PFE001_RELAXED_MODELS" \
    "$PFE001_CUOPT_DOC" \
    PF_CUOPT_FORCE_UNAVAILABLE=1 \
    || { echo "FAIL: branch 1 staging" >&2; return 1; }

  # BRANCH 2 -- an ILLEGAL role WITH the stub available. The role must refuse
  # regardless of what the probe says, which is DELTAS (4)'s ordering.
  validate_document "$dir" branch2 \
    "$REPO_ROOT/tests/fixtures/pfe004h/Pf_e004h.zpl" "$PFE004H_MODELS" \
    "$PFE004H_CUOPT_DOC" \
    "PF_CUOPT_LIB=$stub" \
    || { echo "FAIL: branch 2 staging" >&2; return 1; }

  # THE BRANCH-2 CONTROL. "Refused even with a working library" is only a claim
  # if the library really did work on this run, so the LEGAL document is run
  # against the same stub and must be ACCEPTED. Without this, branch 2 would be
  # indistinguishable from branch 1.
  validate_document "$dir" probe_check \
    "$REPO_ROOT/tests/fixtures/pfe001/relaxed/Pf_e001.zpl" "$PFE001_RELAXED_MODELS" \
    "$PFE001_CUOPT_DOC" \
    "PF_CUOPT_LIB=$stub" \
    || { echo "FAIL: probe control staging" >&2; return 1; }
  if [ "$(cat "$dir/probe_check_exit" 2>/dev/null)" = "0" ]; then
    printf 'ok\n' > "$dir/probe_check.txt"
  else
    printf 'not-ok\n' > "$dir/probe_check.txt"
  fi

  echo "--- asserting ---"
  "$REPO_ROOT/tests/e2e/assert_pfe_cuopt_refusal.sh" "$dir" 2>&1
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe-cuopt-refusal "$rc" "$elapsed" "$dir"
}

lane_pfe_cuopt_stub() {
  local start dir rc elapsed stub
  start=$(date +%s)
  dir="$(new_workdir pfe-cuopt-stub)"
  echo "=== LANE pfe-cuopt-stub (the ACCEPTING branch; stops at validation) ==="

  stub="$(build_stub "$dir/libcuopt_stub.so")"
  if [ -z "$stub" ]; then
    echo "FAIL: could not build the cuopt stub" >&2
    echo "RESULT: FAIL (pfe-cuopt-stub, 0s) -- workdir(s) retained: $dir" >&2
    return 1
  fi
  printf '%s' "$stub" > "$dir/stub_path"
  echo "  stub: $stub"

  cp -f "$PFE001_CUOPT_DOC" "$dir/document.json"

  # THE ACCEPTANCE.
  validate_document "$dir" accept \
    "$REPO_ROOT/tests/fixtures/pfe001/relaxed/Pf_e001.zpl" "$PFE001_RELAXED_MODELS" \
    "$PFE001_CUOPT_DOC" \
    "PF_CUOPT_LIB=$stub" \
    || { echo "FAIL: acceptance staging" >&2; return 1; }

  # THE NEGATIVE CONTROL: the same document, the same binary, the same
  # invocation, without the stub and with PF_CUOPT_FORCE_UNAVAILABLE=1, which
  # makes the probe answer lib_missing before it opens any library.
  validate_document "$dir" control \
    "$REPO_ROOT/tests/fixtures/pfe001/relaxed/Pf_e001.zpl" "$PFE001_RELAXED_MODELS" \
    "$PFE001_CUOPT_DOC" \
    PF_CUOPT_FORCE_UNAVAILABLE=1 \
    || { echo "FAIL: control staging" >&2; return 1; }

  echo "--- asserting ---"
  "$REPO_ROOT/tests/e2e/assert_pfe_cuopt_stub.sh" "$dir" 2>&1
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe-cuopt-stub "$rc" "$elapsed" "$dir"
}

#==========================================================================
# THE GUARANTEE LANES.
#==========================================================================

PFE001_CERTIFY_DOC="$REPO_ROOT/tests/fixtures/pfe001/Pf_ecert_certify.problem.json"
PFE004H_FALLBACK_DOC="$REPO_ROOT/tests/fixtures/pfe004h/Pf_e005c_fallback.problem.json"
PFE004H_NOFALLBACK_DOC="$REPO_ROOT/tests/fixtures/pfe004h/Pf_e005c_nofallback.problem.json"

# THE SUBPROBLEM WHOSE ROUNDS ARE FORCED UNPROVEN. sub1's service id, and the
# other child is left alone ON PURPOSE -- it is the control that makes the lane
# mean anything. Written into the workdir so assert_pfe_certify.sh reads the
# value rather than carrying a second copy of it.
PFE_CERTIFY_FORCED_ID=10058

#--------------------------------------------------------------------------
# THE ALL-INFEASIBLE STUB, built on demand.
#
# Separate from build_stub() because it is a DIFFERENT library making a
# DIFFERENT claim, not a variant of the same one. cuopt_stub.c classifies by
# shape and recognizes two matrices, neither of which is a robot cell; it would
# answer PF_STUB_SHAPE_UNKNOWN for this lane's recourse model and the campaign
# would abort on a solver failure long before reaching the branch under test.
# See the header of tests/tools/cuopt_stub/cuopt_stub_infeasible.c.
#--------------------------------------------------------------------------
build_infeasible_stub() {
  local dest="$1"
  if [ -n "${PF_CUOPT_STUB_INFEASIBLE:-}" ] && [ -f "${PF_CUOPT_STUB_INFEASIBLE}" ]; then
    printf '%s' "${PF_CUOPT_STUB_INFEASIBLE}"
    return 0
  fi
  if [ -f "$BUILD_DIR/libcuopt_stub_infeasible.so" ]; then
    printf '%s' "$BUILD_DIR/libcuopt_stub_infeasible.so"
    return 0
  fi
  cc -shared -fPIC -std=c99 -o "$dest" \
     "$REPO_ROOT/tests/tools/cuopt_stub/cuopt_stub_infeasible.c" 2>"$dest.buildlog" || return 1
  printf '%s' "$dest"
}

lane_pfe_certify() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe-certify)"
  echo "=== LANE pfe-certify (pricing candidate/certification; sub1 forced unproven) ==="

  printf '%s' "$PFE_CERTIFY_FORCED_ID" > "$dir/forced_unproven"

  # THE HOOK GOES ON EVERY CHILD AND NAMES ONE. run_constellation launches both
  # subproblem services with the same environment, and the variable carries the
  # SERVICE ID rather than a flag precisely so that only the child it names acts
  # on it -- which is what makes the other child a control rather than a second
  # copy of the same measurement.
  LAUNCH_ENV=(env "PF_PRICING_FORCE_UNPROVEN=$PFE_CERTIFY_FORCED_ID")
  run_constellation "$dir" "$PFE001_FIXTURE" "Pf_e001.zpl" \
    "$(basename "$PFE001_CERTIFY_DOC")" "$PFE001_EXTRAS"
  local built=$?
  LAUNCH_ENV=(env)
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  "$REPO_ROOT/tests/e2e/assert_pfe_certify.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe-certify "$rc" "$elapsed" "$dir"
}

lane_pfe_fallback() {
  local start dir rc elapsed stub
  start=$(date +%s)
  dir="$(new_workdir pfe-fallback)"
  echo "=== LANE pfe-fallback (recourse ray capability: the refusal AND the fallback) ==="

  stub="$(build_infeasible_stub "$dir/libcuopt_stub_infeasible.so")"
  if [ -z "$stub" ]; then
    echo "FAIL: could not build the all-infeasible cuopt stub" >&2
    echo "RESULT: FAIL (pfe-fallback, 0s) -- workdir(s) retained: $dir" >&2
    return 1
  fi
  # The path carries the workdir's UTC timestamp, so it is reported HERE, on the
  # harness's own progress stream, and never inside a verdict line, because
  # a volatile path in a PASS line makes a lane that can never be byte-identical.
  echo "  infeasible stub: $stub"

  #----------------------------------------------------------------------
  # THE NEGATIVE, FIRST AND IN --dry-run. It is decided in VALIDATION,
  # before any DDS entity exists, so standing up six processes to watch a
  # validator refuse would add failure modes without adding evidence --
  # the judgement the two cuopt dry-run lanes rest on, applied to the half
  # of this lane it actually covers.
  #----------------------------------------------------------------------
  validate_document "$dir" negative \
    "$REPO_ROOT/tests/fixtures/pfe004h/Pf_e004h.zpl" "$PFE004H_MODELS" \
    "$PFE004H_NOFALLBACK_DOC" \
    "PF_CUOPT_LIB=$stub" \
    || { echo "FAIL: negative staging" >&2; return 1; }
  # validate_document wrote $dir/negative_exit, $dir/negative.out and
  # $dir/negative.err; assert_pfe_fallback.sh reads all three.

  #----------------------------------------------------------------------
  # THE POSITIVE, through a LIVE constellation. See the header for why a
  # no-mathematics stub is admissible here and not for the dry-run cuopt lanes.
  #----------------------------------------------------------------------
  LAUNCH_ENV=(env "PF_CUOPT_LIB=$stub")
  run_constellation "$dir" "$PFE004H_FIXTURE" "Pf_e004h.zpl" \
    "$(basename "$PFE004H_FALLBACK_DOC")" "$PFE004H_EXTRAS"
  local built=$?
  LAUNCH_ENV=(env)
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  "$REPO_ROOT/tests/e2e/assert_pfe_fallback.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe-fallback "$rc" "$elapsed" "$dir"
}

#--------------------------------------------------------------------------
# THE GATED RESOURCE-ROLE LANE: pfe-fallback's positive half on the REAL
# library.
#
# The same staging as lane_pfe_fallback's positive half -- the pfe004h fixture,
# Pf_e004h.zpl as the root model, the two robot models -- submitting
# Pf_e005c_fallback.problem.json, with NO stub and NO hook: PF_CUOPT_LIB is the
# session's, forwarded to the children through LAUNCH_ENV as the twins forward
# it. cuopt answers every recourse round; a round it solves to optimality is cut
# from its own multipliers, and a round it finds infeasible is re-solved by the
# guarantee's clp, whose ray builds the feasibility cut. Gated as the twins are.
#--------------------------------------------------------------------------
lane_pfe004h_cuopt() {
  if [ "${PF_E2E_CUOPT:-}" != "1" ]; then
    echo "=== LANE pfe004h-cuopt ==="
    echo "RESULT: SKIPPED (gated) (pfe004h-cuopt) -- set PF_E2E_CUOPT=1 on a machine"
    echo "        with a real cuOpt install and a GPU. Procedure: docs/design/engine_cuopt.md s7."
    return 0
  fi

  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir pfe004h-cuopt)"
  echo "=== LANE pfe004h-cuopt (REAL library: both recourse children on cuopt, clp the ray fallback; NO stub, NO hook) ==="

  LAUNCH_ENV=(env ${PF_CUOPT_LIB:+PF_CUOPT_LIB=$PF_CUOPT_LIB})
  run_constellation "$dir" "$PFE004H_FIXTURE" "Pf_e004h.zpl" \
    "$(basename "$PFE004H_FALLBACK_DOC")" "$PFE004H_EXTRAS"
  local built=$?
  LAUNCH_ENV=(env)
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  "$REPO_ROOT/tests/e2e/assert_pfe004h_cuopt.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish pfe004h-cuopt "$rc" "$elapsed" "$dir"
}

#--------------------------------------------------------------------------
# THE LP-RELAXED STAGING, SHARED BY BOTH GATED LANES.
#
# WHY IT EXISTS. A supervised smoke measured both gated lanes
# pointing an LP-ONLY engine at pfe001's PRICE subproblems. pfe001's interface
# columns are declared `binary`, so the lanes were asking for an integral solve
# from an engine whose caps().mip is false; the stamps read status=not_solved
# and the campaign stalled to its timeout. This function stages the models the
# lane actually runs with integrality REMOVED, so the instance handed to the
# engine is the LP the lane always meant to hand it.
#
# THE TRANSFORMATION, EXACTLY. Applied per staged *.zpl, and only inside a
# `var` declaration:
#
#     var NAME[...] binary;             ->  var NAME[...] real >= 0 <= 1;
#     var NAME[...] integer <bounds>;   ->  var NAME[...] real <bounds>;
#
# `binary` carries its own 0/1 bounds in Zimpl, so the replacement RESTATES
# them rather than dropping them: this is the textbook LP relaxation of the
# same instance, not a different model. `integer` keeps whatever bounds the
# declaration already carried. Nothing outside a `var` statement is touched.
#
# IT IS APPLIED TO A COPY, NEVER TO THE FIXTURE. Nothing may relax a
# committed model, and assert_cuopt_smoke.sh proves on every run that the
# originals are byte-identical to HEAD and that the staged copies carry no
# integrality token left.
#
# ON THIS INSTANCE THE RELAXATION IS EXACT, and the enumeration is short enough
# to state. Substituting a2 = 1 - a1 and b2 = 1 - b1 the objective is
# 10 - 3*a1 - 4*b1 subject to a1 + b1 <= 1 and both in [0,1]; the maximum of
# 3*a1 + 4*b1 over that simplex is 4, attained at the INTEGRAL vertex
# (a1,b1) = (0,1). So the relaxed optimum is 6.0 -- pfe001's own hand oracle,
# unchanged. That is a property of THIS fixture, stated because it is what lets
# a relaxed lane still be compared against the oracle. Nothing below assumes
# it: the parity claim is triangulated against two independent engines.
#
#   $1  destination directory (created)
#   $2  evidence file: the before/after line for every substitution made
#--------------------------------------------------------------------------
stage_relaxed_pfe001() {
  local dest="$1" evidence="$2"
  mkdir -p "$dest" || return 1
  cp -f "$PFE001_FIXTURE/Pf_e001.zpl" "$dest/" || return 1
  local pfe_extra
  for pfe_extra in $PFE001_EXTRAS; do
    cp -f "$PFE001_FIXTURE/$pfe_extra" "$dest/" || return 1
  done

  # BINARY IO THROUGHOUT, and a HARD FAILURE on zero substitutions. A
  # relaxation that quietly relaxed nothing would leave the lane measuring the
  # exact thing it is built to stop measuring, and would do it silently.
  python3 - "$dest" "$evidence" <<'PYRELAX' || return 1
import glob, os, re, sys

dest, evidence = sys.argv[1], sys.argv[2]

# Anchored inside a `var` declaration, so the word `binary` in a comment or
# inside an identifier cannot be rewritten. [^;\n]* stops at the statement end.
BINARY  = re.compile(rb'^([ \t]*var[ \t]+[^;\n]*?)\bbinary\b', re.M)
INTEGER = re.compile(rb'^([ \t]*var[ \t]+[^;\n]*?)\binteger\b', re.M)

report = []
total = 0
for path in sorted(glob.glob(os.path.join(dest, '*.zpl'))):
    src = open(path, 'rb').read()
    out = BINARY.sub(rb'\1real >= 0 <= 1', src)
    out = INTEGER.sub(rb'\1real', out)
    if out == src:
        continue
    name = os.path.basename(path).encode()
    for n, (before, after) in enumerate(zip(src.split(b'\n'), out.split(b'\n')), 1):
        if before != after:
            total += 1
            report.append(b'%s:%d\n-   %s\n+   %s' % (name, n, before.strip(), after.strip()))
    open(path, 'wb').write(out)

if total == 0:
    sys.stderr.write('stage_relaxed_pfe001: NO integrality was found to relax. The staged '
                     'models are not the ones this lane was built for.\n')
    sys.exit(1)

open(evidence, 'wb').write(b'\n'.join(report) + b'\n')
print('  relaxed %d integrality declaration(s) in the STAGED copies; evidence: %s'
      % (total, evidence))
PYRELAX
}

#--------------------------------------------------------------------------
# THE SECOND GATED LANE. Same gate, same reasoning, same SKIPPED outcome.
#--------------------------------------------------------------------------
lane_cuopt_roles_smoke() {
  if [ "${PF_E2E_CUOPT:-}" != "1" ]; then
    echo "=== LANE cuopt-roles-smoke ==="
    echo "RESULT: SKIPPED (gated) (cuopt-roles-smoke) -- set PF_E2E_CUOPT=1 on a machine"
    echo "        with a real cuOpt install and a GPU. Procedure: docs/design/engine_cuopt.md s7."
    return 0
  fi

  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir cuopt-roles-smoke)"
  echo "=== LANE cuopt-roles-smoke (REAL library: cuopt as a CANDIDATE engine) ==="

  # NO STUB, and it is recorded so the assertions can prove it.
  if [ -n "${PF_CUOPT_LIB:-}" ] && case "${PF_CUOPT_LIB}" in *stub*) true ;; *) false ;; esac; then
    printf 'yes\n' > "$dir/stub_used"
  else
    printf 'no\n' > "$dir/stub_used"
  fi

  # A COMPOSED FIXTURE DIRECTORY, LP-RELAXED, for the reason cuopt-smoke
  # composes one: the MODELS are pfe001's and the relaxation is applied to the
  # COPY, so the committed fixture stays byte-identical to HEAD.
  #
  # BOTH GATED LANES CALL THE SAME STAGING FUNCTION, and that is the point
  # rather than a convenience: this lane's objective is asserted against the
  # value cuopt-smoke triangulated, and that comparison means nothing unless
  # the two lanes are relaxing the same instance the same way. One function is
  # the only arrangement in which they cannot drift apart.
  local composed="$dir/fixture"
  stage_relaxed_pfe001 "$composed" "$dir/relaxation.txt" || return 1

  # pfe-certify's document with the two CHILDREN rebound to cuopt. Composed here
  # rather than committed as a fourth fixture document: it exists only when this
  # gated lane runs, and a committed document naming an engine no CPU machine can
  # execute would be a fixture the default matrix could never validate.
  python3 - "$PFE001_CERTIFY_DOC" "$composed/Pf_ecert_certify.problem.json" <<'PYDOC'
import json, sys, collections
doc = json.load(open(sys.argv[1]), object_pairs_hook=collections.OrderedDict)
for node in ("child_a", "child_b"):
    doc["topology"]["nodes"][node]["services"]["priceSubproblem"]["solver"]["engine"] = "cuopt"
json.dump(doc, open(sys.argv[2], "w"), indent=2)
PYDOC

  # NO PF_PRICING_FORCE_UNPROVEN. On a real device cuopt's rounds are
  # uncertified because caps().proofStatuses is FALSE; setting the hook would
  # make a certification record prove nothing about the engine.
  LAUNCH_ENV=(env ${PF_CUOPT_LIB:+PF_CUOPT_LIB=$PF_CUOPT_LIB})
  run_constellation "$dir" "$composed" "Pf_e001.zpl" \
    "Pf_ecert_certify.problem.json" "$PFE001_EXTRAS"
  local built=$?
  LAUNCH_ENV=(env)
  [ "$built" = 0 ] || return 1

  echo "--- asserting ---"
  "$REPO_ROOT/tests/e2e/assert_cuopt_roles_smoke.sh" "$dir" 2>&1
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish cuopt-roles-smoke "$rc" "$elapsed" "$dir"
}

#--------------------------------------------------------------------------
# THE GATED LANE.
#
# THE GATE IS CHECKED FIRST AND EXITS 0. A lane that failed on every machine
# that cannot run it would be disabled within a week and would then prove
# nothing while appearing to. SKIPPED is a truthful outcome and is printed as
# one, so a reader of the matrix can see that it did not run rather than
# assuming it passed.
#--------------------------------------------------------------------------
lane_cuopt_smoke() {
  if [ "${PF_E2E_CUOPT:-}" != "1" ]; then
    echo "=== LANE cuopt-smoke ==="
    echo "RESULT: SKIPPED (gated) (cuopt-smoke) -- set PF_E2E_CUOPT=1 on a machine with a"
    echo "        real cuOpt install and a GPU. Procedure: docs/design/engine_cuopt.md s7."
    return 0
  fi

  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir cuopt-smoke)"
  echo "=== LANE cuopt-smoke (REAL library, REAL GPU) ==="

  # NO STUB, and it is recorded so the assertions can prove it. A stub on
  # PF_CUOPT_LIB would make this lane a slower copy of pfe-cuopt-stub while
  # claiming to be the only lane that tests a real library.
  if [ -n "${PF_CUOPT_LIB:-}" ] && case "${PF_CUOPT_LIB}" in *stub*) true ;; *) false ;; esac; then
    printf 'yes\n' > "$dir/stub_used"
  else
    printf 'no\n' > "$dir/stub_used"
  fi

  # The probe outcome, read from the engine layer's own snapshot rather than
  # re-derived here, so the lane and the runtime cannot disagree about it.
  "$BUILD_DIR/pf_App" --help >/dev/null 2>&1 || true
  validate_document "$dir" probe \
    "$REPO_ROOT/tests/fixtures/pfe001/Pf_e001.zpl" "$PFE001_MODELS" \
    "$PFE001_CUOPT_DOC" \
    ${PF_CUOPT_LIB:+PF_CUOPT_LIB=$PF_CUOPT_LIB} PF_E2E_CUOPT=1 \
    || { echo "FAIL: probe staging" >&2; return 1; }

  if [ "$(cat "$dir/probe_exit" 2>/dev/null)" = "0" ]; then
    printf 'ok\n' > "$dir/probe_outcome"
  else
    sed -n 's/.*cuopt probe: \([a-z_:A-Za-z]*\)).*/\1/p' "$dir/probe.out" | head -1 \
      > "$dir/probe_outcome"
  fi

  # THE REAL SOLVE, on an LP-RELAXED staging of pfe001's models, with TWO CPU
  # references beside it.
  #
  # ONE STAGING, THREE ENGINES. The relaxed models are staged ONCE and all
  # three runs are handed that same directory, so "the same instance" is
  # STRUCTURAL rather than a promise: there is one copy of Pf_e001.zpl on disk
  # and each run installs that copy as its own app/Pf.zpl. Two copies would be
  # a claim that could drift silently, which is the argument this file already
  # makes for keeping the cuopt documents beside their models.
  #
  # WHY THREE ENGINES AND NOT TWO. Parity against a single engine is satisfied
  # by two engines wrong in the same direction. A hand oracle would close it
  # -- but pfe001's is a MIP oracle, and this lane
  # runs the RELAXATION. The independent closure on a relaxed instance is a
  # second CPU engine from a different codebase, solved on the identical
  # staging: clp is that engine, and the role table makes it legal at a price
  # subproblem. The three objectives are printed together below.
  local composed="$dir/fixture"
  stage_relaxed_pfe001 "$composed" "$dir/relaxation.txt" || return 1
  cp -f "$PFE001_CUOPT_DOC" "$composed/" || return 1
  cp -f "$PFE001_FIXTURE/Pf_e001.problem.json" "$composed/" || return 1

  # The clp reference document: pfe001's own, with the two children rebound.
  # Composed here rather than committed for the reason the roles lane composes
  # its own -- it exists only while this gated lane is running, and a committed
  # document is a document pf_Catalog_Tests must be able to validate.
  python3 - "$PFE001_FIXTURE/Pf_e001.problem.json" \
            "$composed/Pf_eclp_relaxed.problem.json" <<'PYCLP' || return 1
import json, sys, collections
doc = json.load(open(sys.argv[1]), object_pairs_hook=collections.OrderedDict)
for node in ("child_a", "child_b"):
    doc["topology"]["nodes"][node]["services"]["priceSubproblem"]["solver"]["engine"] = "clp"
json.dump(doc, open(sys.argv[2], "w"), indent=2)
PYCLP

  # THE CPU REFERENCES RUN FIRST. They are this lane's independent basis, and
  # an engine that stalls at the head of the sequence would otherwise starve
  # the two runs whose whole job is to say what the number should have been.
  local highs_dir clp_dir
  highs_dir="$(new_workdir cuopt-smoke-highs)"
  run_constellation "$highs_dir" "$composed" "Pf_e001.zpl" \
    "Pf_e001.problem.json" "$PFE001_EXTRAS" || return 1

  clp_dir="$(new_workdir cuopt-smoke-clp)"
  run_constellation "$clp_dir" "$composed" "Pf_e001.zpl" \
    "Pf_eclp_relaxed.problem.json" "$PFE001_EXTRAS" || return 1

  LAUNCH_ENV=(env ${PF_CUOPT_LIB:+PF_CUOPT_LIB=$PF_CUOPT_LIB})
  run_constellation "$dir" "$composed" "Pf_e001.zpl" \
    "Pf_ecuopt_legal.problem.json" "$PFE001_EXTRAS" || return 1
  LAUNCH_ENV=(env)

  # The sibling workdirs, recorded so the assert script READS them rather than
  # re-deriving two timestamped paths it cannot know.
  printf '%s\n' "$highs_dir" > "$dir/highs_workdir"
  printf '%s\n' "$clp_dir"   > "$dir/clp_workdir"

  # `objectiveValue` under `overall` -- the key assert_pfe001.sh reads
  # (jsonval "$RESULTS" objectiveValue), not a spelling invented here.
  local results_key="objectiveValue"
  local leg leg_name leg_dir
  for leg in "cuopt:$dir" "highs:$highs_dir" "clp:$clp_dir"; do
    leg_name="${leg%%:*}"
    leg_dir="${leg#*:}"
    python3 -c "
import json,sys
try:
    d=json.load(open('$leg_dir/app/results.json'))
    print(d['overall']['$results_key'])
except Exception:
    sys.exit(1)
" > "$dir/${leg_name}_objective" 2>/dev/null
  done

  # THE THREE OBJECTIVES, on the harness's own progress stream, so a reader of
  # the log sees the triangulation without opening three workdirs. An empty
  # value is printed as empty and never as a dash or a zero: a leg that
  # produced no number must not look like a leg that produced one.
  echo "--- the three objectives, ONE relaxed instance ---"
  for leg_name in cuopt highs clp; do
    printf '  %-6s %s\n' "$leg_name" "$(cat "$dir/${leg_name}_objective" 2>/dev/null)"
  done

  echo "--- asserting ---"
  "$REPO_ROOT/tests/e2e/assert_cuopt_smoke.sh" "$dir" 2>&1
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish cuopt-smoke "$rc" "$elapsed" "$dir" "$highs_dir" "$clp_dir"
}

#--------------------------------------------------------------------------
# The two REMOTE arms of tests/fixtures/lr/local_fail, the engine lanes that
# route a REPORTED leaf failure (a leaf that answers with an unusable answer).
#
#   lr-remote-abort       PF_SUBPROB_POLICY_10058=abort -> app exit 9, status
#                         error, one serviceErrors entry naming 10058.
#   lr-remote-substitute  the default policy -> app exit 10, feasible 8.0
#                         (over a stand-in the campaign claims no proof),
#                         pricing mixed, one substituted block.
#
# WHY run_document.sh AND NOT run_constellation(). The document is
# all-inline -- no root model file, no extras -- and run_constellation()
# installs a root model FILE as app/Pf.zpl, so it cannot stage it.
# run_document.sh derives the constellation from the document and stages
# inline models, so the lane calls it with this runner's domain and port and
# with the lane's own workdir.
#
# WHY run_document.sh's OWN VERDICT IS NOT THIS LANE'S. assert_document.sh
# asserts what a document that does NOT fail looks like (app exit 0, optimal,
# pricing distributed, every leaf answering), so on both arms it prints FAIL,
# and correctly. run_document.sh has no switch to turn it off, so its whole
# output -- stdout, stderr and its summary.txt -- is kept in document.log, and
# the lane's summary.txt is started afresh with the registration lines and the
# lane's own assert. The app's exit is DATA in app_exit_code; the lane's rc is
# its assert's.
#
# THE ENVIRONMENT is applied to the runner, which every service it launches
# inherits, and re-applied to the assert script -- the rider lanes' pattern.
#--------------------------------------------------------------------------
LR_LOCAL_FAIL_FIXTURE="$REPO_ROOT/tests/fixtures/lr/local_fail"

# $1 workdir; the rest are the `env` arguments (VAR=value, -u VAR) the run is
# made under.
run_lr_remote_document() {
  local dir="$1" doc_rc
  shift
  # run_document.sh launches every service itself and has no
  # per-service environment, so a --chaos spec rides on ITS env line, as the
  # lane's own variables do; only the named fault's one site can fire.
  local -a chaos_env=()
  [ -n "$CHAOS_SPEC" ] && chaos_env=("PF_CHAOS=$CHAOS_SPEC")
  # The address options reach run_document.sh only when given.
  local -a address_opts=()
  [ "$INFOREPO_HOST" = localhost ] || address_opts+=(--inforepo-host "$INFOREPO_HOST")
  [ -z "$ADVERTISE" ] || address_opts+=(--advertise "$ADVERTISE")
  env "$@" "${chaos_env[@]}" "$REPO_ROOT/tests/e2e/run_document.sh" \
    --problem "$LR_LOCAL_FAIL_FIXTURE/remote_infeasible.problem.json" \
    --source-root "$LR_LOCAL_FAIL_FIXTURE" \
    --keep --timeout 180 \
    --domain "$DOMAIN" --inforepo-port "$INFOREPO_PORT" \
    "${address_opts[@]+"${address_opts[@]}"}" \
    --workdir "$dir" > "$dir/document.log" 2>&1
  doc_rc=$?

  local registered
  registered="$(/usr/bin/grep -a 'registered (' "$dir/summary.txt" 2>/dev/null)"
  {
    echo "=== run_document.sh summary.txt (its own verdict; NOT this lane's) ==="
    cat "$dir/summary.txt" 2>/dev/null
  } >> "$dir/document.log"

  : > "$dir/summary.txt"
  {
    echo "document      : $LR_LOCAL_FAIL_FIXTURE/remote_infeasible.problem.json"
    echo "environment   : $*"
    [ -n "$CHAOS_SPEC" ] && echo "chaos         : $CHAOS_SERVICE=$CHAOS_SPEC (on run_document.sh's env line)"
    echo "domain        : $DOMAIN"
    echo "inforepo port : $INFOREPO_PORT"
    echo "workdir       : $dir"
    echo "build dir     : $BUILD_DIR"
    echo "--- run_document.sh (exit $doc_rc; its own verdict is in document.log) ---"
    [ -n "$registered" ] && printf '%s\n' "$registered"
    echo "  app exit code: $(cat "$dir/app_exit_code" 2>/dev/null || echo '<none>')"
  } | tee -a "$dir/summary.txt"
}

lane_lr_remote_abort() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir lr-remote-abort)"
  echo "=== LANE lr-remote-abort (lr/local_fail remote arm; child 10058 infeasible; policy abort) ==="

  run_lr_remote_document "$dir" \
    "PF_SUBPROB_POLICY_10058=abort" "PF_SUBPROB_REPLY_TIMEOUT_SECONDS=15"

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  env "PF_SUBPROB_POLICY_10058=abort" "PF_SUBPROB_REPLY_TIMEOUT_SECONDS=15" \
    "$REPO_ROOT/tests/e2e/assert_lr_remote_abort.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  # Under --chaos the abort lane's verdict gains the knob's
  # own -- the fault fired, and the terminal event is consumed, not refused.
  if [ -n "$CHAOS_SPEC" ]; then
    "$REPO_ROOT/tests/e2e/assert_lr_remote_abort_chaos.sh" "$dir" "$CHAOS_SPEC" 2>&1 \
      | tee -a "$dir/summary.txt"
    [ "${PIPESTATUS[0]}" = 0 ] || rc=1
  fi
  elapsed=$(( $(date +%s) - start ))
  finish lr-remote-abort "$rc" "$elapsed" "$dir"
}

lane_lr_remote_substitute() {
  local start dir rc elapsed
  start=$(date +%s)
  dir="$(new_workdir lr-remote-substitute)"
  echo "=== LANE lr-remote-substitute (lr/local_fail remote arm; child 10058 infeasible; default policy) ==="

  # -u: the DEFAULT policy means no per-block policy at all, even one the
  # invoking shell happens to carry.
  run_lr_remote_document "$dir" -u PF_SUBPROB_POLICY_10058 "PF_SUBPROB_REPLY_TIMEOUT_SECONDS=15"

  echo "--- asserting ---" | tee -a "$dir/summary.txt"
  env -u PF_SUBPROB_POLICY_10058 "PF_SUBPROB_REPLY_TIMEOUT_SECONDS=15" \
    "$REPO_ROOT/tests/e2e/assert_lr_remote_substitute.sh" "$dir" 2>&1 | tee -a "$dir/summary.txt"
  rc="${PIPESTATUS[0]}"
  elapsed=$(( $(date +%s) - start ))
  finish lr-remote-substitute "$rc" "$elapsed" "$dir"
}

OVERALL=0
case "$LANE" in
  pfe001)             lane_pfe001             || OVERALL=1 ;;
  pfe004h)            lane_pfe004h            || OVERALL=1 ;;
  pfe-mixed)          lane_pfe_mixed          || OVERALL=1 ;;
  pfe-cuopt-refusal)  lane_pfe_cuopt_refusal  || OVERALL=1 ;;
  pfe-cuopt-stub)     lane_pfe_cuopt_stub     || OVERALL=1 ;;
  pfe-certify)        lane_pfe_certify        || OVERALL=1 ;;
  pfe-fallback)       lane_pfe_fallback       || OVERALL=1 ;;
  pfe006-k1)          lane_pfe006_k1          || OVERALL=1 ;;
  pfe006-farm)        lane_pfe006_farm        || OVERALL=1 ;;
  pfe006-debt)        lane_pfe006_debt        || OVERALL=1 ;;
  pfe006-sampled)     lane_pfe006_sampled     || OVERALL=1 ;;
  pfe006-escalate)    lane_pfe006_escalate    || OVERALL=1 ;;
  pfe006-farm-cuopt)  lane_pfe006_farm_cuopt  || OVERALL=1 ;;
  pfe006-debt-cuopt)  lane_pfe006_debt_cuopt  || OVERALL=1 ;;
  pfe006-sampled-cuopt) lane_pfe006_sampled_cuopt || OVERALL=1 ;;
  pfe004h-cuopt)      lane_pfe004h_cuopt      || OVERALL=1 ;;
  pfe006-rider-fail)      lane_pfe006_rider_fail      || OVERALL=1 ;;
  pfe006-rider-recover)   lane_pfe006_rider_recover   || OVERALL=1 ;;
  pfe006-rider-departed)  lane_pfe006_rider_departed  || OVERALL=1 ;;
  pfe006-mixed-policy)    lane_pfe006_mixed_policy    || OVERALL=1 ;;
  pfe006-rider-unsettled)       lane_pfe006_rider_unsettled       || OVERALL=1 ;;
  pfe006-rider-unsettled-false) lane_pfe006_rider_unsettled_false || OVERALL=1 ;;
  pfe006-stale-caught)          lane_pfe006_stale_caught          || OVERALL=1 ;;
  pfe006-inline-unsettled)      lane_pfe006_inline_unsettled      || OVERALL=1 ;;
  pfe006-k1-fail)               lane_pfe006_k1_fail               || OVERALL=1 ;;
  pfe006-rider-drop)            lane_pfe006_rider_drop            || OVERALL=1 ;;
  pfe006-rider-stop)            lane_pfe006_rider_stop            || OVERALL=1 ;;
  pfe006-rider-update)          lane_pfe006_rider_update          || OVERALL=1 ;;
  pfe006-rider-candidate)       lane_pfe006_rider_candidate       || OVERALL=1 ;;
  lr-remote-abort)              lane_lr_remote_abort              || OVERALL=1 ;;
  lr-remote-substitute)         lane_lr_remote_substitute         || OVERALL=1 ;;
  cuopt-smoke)        lane_cuopt_smoke        || OVERALL=1 ;;
  cuopt-roles-smoke)  lane_cuopt_roles_smoke  || OVERALL=1 ;;
  all)
    # THE DEFAULT CPU MATRIX -- SEVEN lanes. NEITHER smoke lane is here and
    # neither may ever be added: they need a GPU and a cuOpt install, and `all`
    # runs on machines that have neither.
    lane_pfe001            || OVERALL=1
    lane_pfe004h           || OVERALL=1
    lane_pfe_mixed         || OVERALL=1
    lane_pfe_cuopt_refusal || OVERALL=1
    lane_pfe_cuopt_stub    || OVERALL=1
    lane_pfe_certify       || OVERALL=1
    lane_pfe_fallback      || OVERALL=1
    ;;
esac

exit "$OVERALL"
