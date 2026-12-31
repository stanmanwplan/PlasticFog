//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_Config.h -- THE CONFIGURATION KEYS OF A PROCESS.
//
// A key is `pf.<group>.<name>`. Each has ONE default, and a process that is
// given nothing runs under every default. A process is given keys through ONE
// door, the environment variable PF_CONFIG:
//
//   PF_CONFIG='pf.hosting.model_wait_s=900;pf.transport.discovery=repository'
//   PF_CONFIG=@/etc/plasticfog/keys.cfg        (one key=value per line, # comments)
//
// and a child inherits it as it inherits its environment, so a conductor, a
// launcher or a harness that is given keys hands them to every process it
// starts. An unknown key, or a value its key does not take, is REFUSED BY NAME
// on the process's own stream (`PF_CONFIG refused ...`) and the key keeps the
// value it had: its default, unless an earlier item set it.
//
// WHY THIS FILE EXISTS. A process-level setting kept as an environment
// variable of its own, read once through a function-local static beside the
// code that uses it is a setting no one can list, refuse or record in one place;
// here every process-level setting is a key, and every key is
// listed. A document's own settings travel differently -- a field of the
// problem document becomes a module attribute `pf.limits.*`, `pf.execution.*`
// or `pf.results.*` (pf_ProblemGraph_Builder.cpp), and a parent's request
// carries options of the same spelling (`pf.oracle.confirm_exact`) -- and they
// still do: where a document has a word of its own (limits.readinessSeconds)
// that word rules its binding, and the key below is the default behind it.
//
// THE KEYS OF THIS FILE are the transport, hosting and gate settings, each
// with its measured default (docs/configuration/transport_and_hosting.md has
// the measurement behind each default):
//
//   pf.transport.discovery            rtps | repository                 rtps
//   pf.transport.peers                <file>: `<address> <participants>` per host   (none: multicast SPDP)
//   pf.transport.domain_gain          RTPS DG (PG = 2 goes with it)     2
//   pf.transport.resend_period_s      SPDP's resend period, seconds     1
//   pf.transport.data                 tcp (rtps_udp is refused)         tcp
//   pf.gate.results_match_wait_s      the submission gate's wait        60   (0 = the compile-time probe)
//   pf.hosting.pair_preflight_wait_s  an incomplete pair's wait         15
//   pf.hosting.pair_preflight_repair_s  the wait after a child restart  60
//   pf.hosting.gather_chunk_bytes     a gathered model's chunk          2097152
//   pf.hosting.model_wait_s           a parent's wait for a child's model   900
//   pf.hosting.ready_timeout_s        the readiness window's default    1200
//   pf.hosting.host_map               <file>: `host <name> address=<A>` and `place <service|id:N> <host>`   (none)
//   pf.hosting.module_match_wait_s    the distribution service's wait for a module's reader   30   (0 = write blind)
//   pf.hosting.pair_repair            on | off: repair an unmatched pair before aborting       on
//   pf.hosting.pair_wait_s            the repair's wait per step                               30
//   pf.hosting.match_gate_s           the match gate where the repair is off                   30   (0 = no gate)
//   pf.hosting.restart_dir            <directory> a launcher watches for restart requests      (none)
//   pf.hosting.pair_preflight_result  <file>: the pair pre-flight's result                     (none)
//
// and THE CORRECTNESS CONTRACT's (pf_Contract.h; docs/configuration/correctness_contract.md):
//
//   pf.contract.row_tol               a row's violation against this x max(1, |side|)     1e-9
//   pf.contract.stop_tol              the guards' stop tolerance, relative                1e-6
//   pf.contract.window_bound_source   gathered | copies | both | none                     gathered
//   pf.contract.copies_are_relaxations  the document's declaration, 0 | 1                 0
//   pf.contract.model_probe           on | off                                            on
//   pf.contract.model_probe_tol       the probe's tolerance, relative                     1e-6
//   pf.contract.model_probe_cap_s     the probe's own MIP cap, seconds (0: the oracle's)  0
//
// and THE ORACLE's and THE ENGINES' (pf_Oracle.h; docs/configuration/oracle_and_engines.md):
//
//   pf.oracle.placement               all | mids | frontier | none                        all
//   pf.oracle.dual_step               on | off                                            on
//   pf.oracle.confirm                 recursive | one_level | off                         recursive
//   pf.oracle.confirm_wait_ms         a mid's wait for a mid child's confirmation         5000
//   pf.oracle.confirm_route           auto | hull | recursive                             auto
//   pf.oracle.subtree_model           gather | copy                                       gather
//   pf.oracle.dump_dir                <directory> for the root's fused LP                 (none)
//   pf.oracle.mid_full_point          off | on                                            off
//   pf.oracle.mid_warm                auto | on | off (auto: at an integer node)          auto
//   pf.oracle.mid_warm_topk           pooled points a block the warm seed takes           4
//   pf.oracle.mid_compress            auto | on | off (auto: off at an integer node)      auto
//   pf.oracle.mid_budget              auto | adaptive | window (auto: by the node's arm)  auto
//   pf.oracle.integer                 mip_nodes | mip                                     mip_nodes
//   pf.oracle.mip_s                   the fused MIP's cap at a node, seconds              10
//   pf.oracle.mip_gap                 the relative gap at which it may stop               0
//   pf.oracle.mip_s_mid               its cap at a mid (0: mip_s)                         0
//   pf.oracle.mip_no_point            warm | plan                                         warm
//   pf.oracle.root_exact              on | node0 | off                                    on
//   pf.oracle.root_compress           on | off (DIP's column compression at the root)     off
//   pf.oracle.root_margin_s           the root's budget is W less this (0: the mids' margin)   0
//   pf.oracle.root_budget_guard_s     the least slack before the root's budget            60
//   pf.oracle.root_round_budget       the root's budget in pricing rounds (0: none)       0
//   pf.oracle.engine                  auto | clp | highs                                  auto
//   pf.oracle.engine_exact            auto | clp | highs (auto: by the LP's rows)         auto
//   pf.oracle.engine_exact_min_rows   rows at or above which the exact engine is highs    50000
//   pf.oracle.engine_gpu              none | cuopt_pdlp | cuopt_barrier                   none
//   pf.oracle.engine_gpu_min_rows     rows at or above which auto takes the GPU engine    250000
//   pf.oracle.engine_gpu_mip          none | cuopt | cuopt_heuristics (the root's MIP)    none
//   pf.oracle.engine_tol              the GPU engine's optimality tolerances              1e-9
//   pf.oracle.engine_pcr              on | off (PDLP's per-constraint residual)           on
//   pf.oracle.engine_s                an engine solve's limit, seconds (0: the rule)      0
//   pf.oracle.point_contract          the application contract's tolerance (0: strict)    0
//   pf.oracle.gpu_lock                <file>: the host's GPU lock                         /tmp/pf_gpu.lock
//   pf.oracle.dual_zero               the dual repair's band, relative to max(1, max|c|)  1e-7
//   pf.oracle.root_warm               on | exact | off (the root's start across revisions)  on
//
// THE RULES WITH NO KEY (hard-wired; each has its record):
//   transport priority 0 at every writer            cfg.transport.priority=0
//   a one-shot sample waits for its own reader      PF_ONESHOT_WAIT event=oneshot_wait
//   the association record is always written        phase=matchtimeline, phase=modulematch, PF_RC_COUNT
//   a master numbers its blocks by ascending service id   PF_BLOCK_ORDER master_service= ... blocks=
//
// THE RECORD. pf_Config::announce() prints one line per process,
//   PF_CONFIG role=<role> source=<default|inline|file:PATH> cfg.<group>.<name>=<value> ...
// which names every key by `cfg.` + its name without the `pf.` (so
// `cfg.hosting.model_wait_s=900`), and one `PF_CONFIG refused retired=...` line
// for each variable of the table below that it finds in its environment: such
// a variable is NOT read; the line names what replaced it and its default. A
// document that names one is refused by that name the same way.
//
// DDS-free: the standard library and nothing else, so the planner, the
// launcher and the unit tests include it as it is.

#pragma once

#include "pf_BoundedInputFile.h"

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

/** One key: its name, its default, what a value must be, and one sentence. */
struct pf_ConfigKeyInfo
{
    const char* key;
    const char* defaultValue;
    /** "enum:a|b", "int:<min>:<max>", "real:<min>:<max>", "file" or "text". */
    const char* form;
    const char* meaning;
};

/** A variable an exploratory pass read and this tree no longer does. */
struct pf_ConfigRetired
{
    const char* variable;
    /** The key that replaced it, or the words that say what became of it. */
    const char* replacedBy;
    /** The default it has, or empty. */
    const char* defaultValue;
};

namespace pf_ConfigDetail
{

inline const std::vector<pf_ConfigKeyInfo>& keys()
{
    static const std::vector<pf_ConfigKeyInfo> table = {
        {"pf.transport.discovery", "rtps", "enum:rtps|repository",
         "the discovery form: RTPS (peer to peer) or the central repository (DCPSInfoRepo)"},
        {"pf.transport.peers", "", "file",
         "the peers file, one `<address> <participants>` line per host; none means multicast SPDP on one host"},
        {"pf.transport.domain_gain", "2", "int:1:250",
         "RTPS discovery's domain gain DG (the participant gain PG = 2 goes with it)"},
        {"pf.transport.resend_period_s", "1", "int:1:3600",
         "the period, in seconds, at which a participant announces itself (SPDP ResendPeriod)"},
        {"pf.transport.data", "tcp", "enum:tcp",
         "the data transport; tcp is the only built value"},
        {"pf.gate.results_match_wait_s", "60", "int:0:3600",
         "the submission gate's wait for every master's result channel; 0 is the compile-time probe"},
        {"pf.hosting.pair_preflight_wait_s", "15", "int:0:3600",
         "how long an incomplete parent-and-child pair is waited for before its child is restarted"},
        {"pf.hosting.pair_preflight_repair_s", "60", "int:0:3600",
         "how long the pairs are read again after a child was restarted"},
        {"pf.hosting.gather_chunk_bytes", "2097152", "int:1024:1000000000",
         "the chunk a gathered model's text travels in"},
        {"pf.hosting.model_wait_s", "900", "int:1:86400",
         "a parent's wait for a child's model before its first campaign"},
        {"pf.hosting.ready_timeout_s", "1200", "int:1:86400",
         "the readiness window's default: a master's wait for its children to adopt the campaign's module"},
        {"pf.hosting.host_map", "", "file",
         "the host map: `host <name> address=<A>` and `place <service|id:N> <host>` lines"},
        {"pf.hosting.module_match_wait_s", "30", "int:0:3600",
         "the distribution service's wait for a child's module reader before it names transport.module_unmatched; 0 writes blind"},
        {"pf.hosting.pair_repair", "on", "enum:on|off",
         "a master that finds a child of a campaign unmatched repairs before it aborts: the writer again, then the child's restart"},
        {"pf.hosting.pair_wait_s", "30", "int:1:600",
         "the pair repair's wait per step, seconds"},
        {"pf.hosting.match_gate_s", "30", "int:0:600",
         "where the pair repair is off: a master's wait for every child among its writer's matched subscriptions; 0 is no gate"},
        {"pf.hosting.restart_dir", "", "file",
         "the directory a launcher watches for restart requests (req.<id>, answered done|refused|failed); none: no restart is asked for"},
        {"pf.hosting.pair_preflight_result", "", "file",
         "the pair pre-flight's result, where the launcher wrote one: the distribution service's gate names what it found"},
        // THE CORRECTNESS CONTRACT's keys (pf_Contract.h; docs/configuration/correctness_contract.md)
        {"pf.contract.row_tol", "1e-9", "real:1e-15:1e-3",
         "the row tolerance of the contract's checks: a row's violation in its own units against this x max(1, |side|)"},
        {"pf.contract.stop_tol", "1e-6", "real:1e-15:1e-2",
         "the guards' stop tolerance, relative to max(1, |value|)"},
        {"pf.contract.window_bound_source", "gathered", "enum:gathered|copies|both|none",
         "what stands behind a root's kept bound at a limit: the gathered relaxation, the document-copy relaxation, both, or nothing"},
        {"pf.contract.copies_are_relaxations", "0", "enum:0|1",
         "the document declares its copies of mid children to be relaxations of them: arms every copy row, allows the copies source"},
        {"pf.contract.model_probe", "on", "enum:on|off",
         "the model probe: a mid child's shipped model against its own exact price (a detector, not a proof of the model)"},
        {"pf.contract.model_probe_tol", "1e-6", "real:1e-15:1e-2",
         "the model probe's tolerance, relative to max(1, |shipped_min|, |value|)"},
        {"pf.contract.model_probe_cap_s", "0", "real:0:86400",
         "the time cap, in seconds, of the model probe's shipped-side MIP; 0 is the oracle's cap at the node"},
        // THE ORACLE AND THE ENGINES (pf_Oracle.h; docs/configuration/oracle_and_engines.md): O, the subtree oracle
        {"pf.oracle.placement", "all", "enum:all|mids|frontier|none",
         "which masters solve the fused model of their subtree before a campaign: every mid and the root; every mid (the masters over leaves where the dual step is on); the masters over leaves; or none"},
        {"pf.oracle.dual_step", "on", "enum:on|off",
         "the first round after seeding is priced at the fused optimum's duals and its Lagrangian bound filed (where a master is placed)"},
        {"pf.oracle.confirm", "recursive", "enum:recursive|one_level|off",
         "a slice for a child is seeded only once the child has confirmed it against its own live model (a leaf by one point check against the model it prices with); recursive: a mid asked to confirm also asks its leaf children and its mid children; one_level: a mid checks its leaf children's parts by its copies and declines where its children include mids; off: slices are seeded unconfirmed"},
        {"pf.oracle.confirm_wait_ms", "5000", "int:1:3600000",
         "how long a mid waits for a mid child's answer to a confirmation it sent one level down, milliseconds"},
        {"pf.oracle.confirm_route", "auto", "enum:auto|hull|recursive",
         "how a candidate's part is confirmed at a mid whose children include mids: the ledger of replied points, the children, or the ledger then the children"},
        {"pf.oracle.subtree_model", "gather", "enum:gather|copy",
         "the fused model is built from the children's own models, gathered up the tree, or from the document's local copies of them"},
        {"pf.oracle.dump_dir", "", "file",
         "the directory the root's fused LP is written to, once per process; none: no dump; a missing directory is made"},
        {"pf.oracle.mid_full_point", "off", "enum:off|on",
         "a mid's reply carries every column of its recomposed point, not its interface columns alone"},
        {"pf.oracle.mid_warm", "auto", "enum:auto|on|off",
         "each new campaign of a mid is seeded with the best pooled points of its children; auto: at a node whose subtree holds an integer column"},
        {"pf.oracle.mid_warm_topk", "4", "int:0:100000",
         "how many pooled points a block the warm seed takes; 0 is every pooled point"},
        {"pf.oracle.mid_compress", "auto", "enum:auto|on|off",
         "DIP's column compression at a mid; auto: off at a node whose subtree holds an integer column, DIP's own elsewhere"},
        {"pf.oracle.mid_budget", "auto", "enum:auto|adaptive|window",
         "a mid campaign's budget: adaptive (the call budget from its own history and a third of its parent's wait) or its window alone; auto: adaptive at an integer node"},
        // I, the integer oracle
        {"pf.oracle.integer", "mip_nodes", "enum:mip_nodes|mip",
         "the fused MIP at a placed node whose subtree holds an integer column (mip_nodes), or at every placed node (mip)"},
        {"pf.oracle.mip_s", "10", "real:0.001:86400",
         "the fused MIP's time cap at a node, seconds"},
        {"pf.oracle.mip_gap", "0", "real:0:1",
         "the relative gap at which the fused MIP may stop"},
        {"pf.oracle.mip_s_mid", "0", "real:0:86400",
         "the fused MIP's time cap at a mid, seconds; 0 is pf.oracle.mip_s"},
        {"pf.oracle.mip_no_point", "warm", "enum:warm|plan",
         "what a node does when its capped fused MIP leaves no point: its campaign starts as one without the integer oracle does, or from the seeded plans"},
        {"pf.oracle.root_exact", "on", "enum:on|node0|off",
         "the root of a tree that holds an oracle prices every node to its end (node0: node 0 alone; off: DIP's own tail-off and gap limit)"},
        {"pf.oracle.root_compress", "off", "enum:on|off",
         "DIP's column compression at the root of a tree that holds an oracle: off files it 0, on leaves DIP's own"},
        {"pf.oracle.root_margin_s", "0", "real:0:86400",
         "the root's budget is the campaign's window less this, seconds; 0 is the mids' own margin, 2 x max(W/10, 5)"},
        {"pf.oracle.root_budget_guard_s", "60", "real:0:86400",
         "the least slack the root's stop rule leaves before its budget, seconds"},
        {"pf.oracle.root_round_budget", "0", "int:0:1000000000",
         "the root's search ends honestly after this many pricing rounds; 0 is none"},
        // E, the engines and the GPU lane
        {"pf.oracle.engine", "auto", "enum:auto|clp|highs",
         "the engine of a placed node's fused LP: the planner's first rule, or that exact engine at every placed node"},
        {"pf.oracle.engine_exact", "auto", "enum:auto|clp|highs",
         "the exact engine auto takes and the way back solves with; auto: clp below pf.oracle.engine_exact_min_rows, highs at or above it"},
        {"pf.oracle.engine_exact_min_rows", "50000", "int:1:2000000000",
         "the fused LP's rows at or above which the exact engine is highs"},
        {"pf.oracle.engine_gpu", "none", "enum:none|cuopt_pdlp|cuopt_barrier",
         "the GPU engine auto may take; none: no GPU is used"},
        {"pf.oracle.engine_gpu_min_rows", "250000", "int:1:2000000000",
         "the fused LP's rows at or above which auto takes the GPU engine"},
        {"pf.oracle.engine_gpu_mip", "none", "enum:none|cuopt|cuopt_heuristics",
         "the engine of the root's fused MIP: none, CBC; cuopt, cuOpt's mixed-integer solve, its point checked and polished and CBC answering where it is refused or none comes; cuopt_heuristics, the same with cuOpt's primal heuristics alone"},
        {"pf.oracle.engine_tol", "1e-9", "real:1e-12:1e-2",
         "the GPU engine's six optimality tolerances"},
        {"pf.oracle.engine_pcr", "on", "enum:on|off",
         "PDLP stops on each constraint's own residual"},
        {"pf.oracle.engine_s", "0", "real:0:864000",
         "the time limit of an engine solve, seconds; 0 is the rule: the exact engine's scales with the rows, a GPU engine's is 300"},
        {"pf.oracle.point_contract", "0", "real:0:1e-2",
         "the application contract's tolerance: an inexact engine's point is admitted when every row and bound is within it x max(1, |side|); 0 is strict"},
        {"pf.oracle.gpu_lock", "/tmp/pf_gpu.lock", "file",
         "the host's GPU lock: every GPU solve holds an exclusive lock on this file"},
        {"pf.oracle.dual_zero", "1e-7", "real:1e-12:1e-3",
         "up to this, relative to max(1, max|c|), a free master-only column's reduced cost is repaired by moving one dual of its support"},
        {"pf.oracle.root_warm", "on", "enum:on|exact|off",
         "what the root starts a revision's solve from where the revision changed its fused LP's data alone: on, the exact engine from its last basis and the GPU engine from its last answer's point; exact, the exact engine alone; off, nothing (every solve cold)"},
    };
    return table;
}

inline const std::vector<pf_ConfigRetired>& retired()
{
    // The variables of the transport, hosting and gates group that the
    // exploratory passes read. None of them is read here: this list exists so
    // that a process which still finds one in its environment says so once.
    static const std::vector<pf_ConfigRetired> table = {
        // RETIRED NAMES BEGIN
        {"PF_EXP_TRANSPORT_PRIORITY", "nothing: transport priority 0 is hard-wired", "0"},
        {"PF_EXP_ONESHOT_WAIT", "nothing: a one-shot sample always waits for its own reader", "1"},
        {"PF_EXP_RESULTS_MATCH_WAIT_S", "pf.gate.results_match_wait_s", "60"},
        {"PF_EXP_GATHER_CHUNK_BYTES", "pf.hosting.gather_chunk_bytes", "2097152"},
        {"PF_EXP_MODEL_WAIT_S", "pf.hosting.model_wait_s", "900"},
        {"PF_SUBPROB_READY_TIMEOUT_SECONDS", "pf.hosting.ready_timeout_s", "1200"},
        {"PF_EXP_RTPS", "pf.transport.discovery", "rtps"},
        {"PF_EXP_RTPS_SETTLE", "PF_E2E_RTPS_SETTLE (a harness option)", "0"},
        {"PF_EXP_RTPS_DEBUG", "PF_E2E_RTPS_DEBUG (a harness option)", ""},
        {"PF_EXP_RTPS_UDP_MMS", "nothing: RTPS/UDP data is not built (pf.transport.data=tcp)", ""},
        {"PF_EXP_SUBMIT_TWICE", "PF_E2E_SUBMIT_TWICE (a harness option of the application)", ""},
        {"PF_EXP_SUBMIT_TWICE_DOC", "PF_E2E_SUBMIT_TWICE_DOC", ""},
        {"PF_EXP_SUBMIT_TWICE_ROOT", "PF_E2E_SUBMIT_TWICE_ROOT", ""},
        {"PF_EXP_SUBMIT_TWICE_OUT", "PF_E2E_SUBMIT_TWICE_OUT", ""},
        {"PF_EXP_SUBMIT_TWICE_AFTER_S", "PF_E2E_SUBMIT_TWICE_AFTER_S", ""},
        {"PF_EXP_RESUBMIT", "PF_E2E_RESUBMIT (a harness option)", ""},
        {"PF_EXP_LAUNCH_PARALLEL", "PF_E2E_LAUNCH_PARALLEL (a harness option)", "8"},
        // The association gates.
        {"PF_EXP_MODULE_MATCH_WAIT_S", "pf.hosting.module_match_wait_s", "30"},
        {"PF_EXP_PAIR_REPAIR", "pf.hosting.pair_repair", "on"},
        {"PF_EXP_PAIR_WAIT_S", "pf.hosting.pair_wait_s", "30"},
        {"PF_EXP_RESTART_DIR", "pf.hosting.restart_dir", ""},
        {"PF_EXP_ASSOC_RECORD", "nothing: the association record is always written", "1"},
        {"PF_EXP_CANONICAL_ORDER", "nothing: a master numbers its blocks by ascending service id", "1"},
        {"PF_EXP_MATCH_GATE", "pf.hosting.match_gate_s (0 is no gate)", "30"},
        {"PF_EXP_MATCH_GATE_SECONDS", "pf.hosting.match_gate_s", "30"},
        {"PF_EXP_SUBMIT_SETTLE", "PF_E2E_SUBMIT_SETTLE (a harness option)", "0"},
        {"PF_EXP_PAIR_REPAIR_TEST", "PF_TEST_FAULT_PAIR (a test hook)", ""},
        {"PF_EXP_RESULTS_REPAIR_TEST", "PF_TEST_FAULT_RESULTS (a test hook)", ""},
        // The correctness contract's group (pf_Contract.h): each a switch once, each a rule.
        {"PF_EXP_POINT_ACCEPT", "nothing: the point check at admission is a rule (pf_Contract.h)", "2"},
        {"PF_EXP_REASK_EXACT", "nothing: the exact re-ask is a rule wherever a re-ask exists", "1"},
        {"PF_EXP_CERT_GAP_CHECK", "nothing: the certificate's gap check is a rule", "1"},
        {"PF_EXP_MID_REFUSED_TRUNCATES", "nothing: a mid's honest refusal is a rule", "1"},
        {"PF_EXP_UNKNOWN_CARRIES_BOUND", "nothing: an unknown carries its valid bound, by rule", "1"},
        {"PF_EXP_REFUSED_GAP_UNPROVEN", "nothing: a refused close is unproven, by rule", "1"},
        {"PF_EXP_OVERRIDE_STOP_GUARD", "nothing: the override guard is a rule, on the absolute gap", "1"},
        {"PF_EXP_BOUND_REFUTES", "nothing: the refutation guard is a rule", "1"},
        {"PF_EXP_STATUS_OBEYS_GAP", "nothing: the status word obeys the gap, by rule", "1"},
        {"PF_EXP_LEDGER_LEAST_DEVIATION", "nothing: the ledger's least-deviation reading is a rule", "1"},
        {"PF_EXP_TERMINAL_CLAIM", "nothing: a terminal claim is settled at the node, by rule", "node"},
        {"PF_EXP_BUDGET_ENDS_NODE", "nothing: a budget's held rounds end the node, by rule", "1"},
        {"PF_EXP_HELD_ROUND_STOP", "nothing: 1000 held rounds at one node end the campaign, by rule", "1000"},
        {"PF_EXP_MIP_TRUST", "nothing: a certificate names what it trusts and L(u*) is filed beside it, by rule", "1"},
        {"PF_EXP_COPY_ROW_TOL", "nothing: the copy row's tolerance is 1e-6 on the block's scale", "1e-6"},
        {"PF_EXP_WINDOW_BOUND", "nothing: the window's bound is a rule wherever the window exit is", "1"},
        {"PF_EXP_WINDOW_BOUND_SOURCE", "pf.contract.window_bound_source", "gathered"},
        {"PF_EXP_WINDOW_BOUND_RELAX", "pf.contract.copies_are_relaxations (the document's declaration)", "0"},
        {"PF_EXP_WINDOW_BOUND_WORDING", "nothing: an unprobed gathered relaxation is valid_if=shipped_models, by rule", "1"},
        {"PF_EXP_WINDOW_PROBE", "nothing: the window's probe is a rule where pf.contract.model_probe is on", "1"},
        {"PF_EXP_MODEL_REVISION", "nothing: the revision stamp, from the document's revision, is a rule", "2"},
        {"PF_EXP_COPY_ROW_RULE", "nothing: the copy-row rule is a rule", "1"},
        {"PF_EXP_MODEL_PROBE", "pf.contract.model_probe", "on"},
        {"PF_EXP_MODEL_PROBE_TOL", "pf.contract.model_probe_tol", "1e-6"},
        {"PF_EXP_MODEL_PROBE_CAP_S", "pf.contract.model_probe_cap_s", "0"},
        {"PF_EXP_MODEL_PROBE_PARALLEL", "nothing: the probe's comparisons run together, by rule", "1"},
        {"PF_EXP_PROBE_FIRST", "nothing: the probe runs before the seed, by rule (its requests asked together)", "1"},
        {"PF_EXP_GATHER_MARKS", "nothing: the gather ships the integer marks where the probe is on, by rule", "1"},
        // The fault hooks are TEST HOOKS (pf_TestFault.h): the old names are not read.
        {"PF_EXP_FAULT_MODEL", "PF_TEST_FAULT_MODEL (a test hook)", ""},
        {"PF_EXP_FAULT_PLAN", "PF_TEST_FAULT_PLAN (a test hook)", ""},
        {"PF_EXP_FAULT_CONFIRM", "PF_TEST_FAULT_CONFIRM (a test hook)", ""},
        {"PF_EXP_FAULT_DELAY_READER_MS", "PF_TEST_FAULT_DELAY_READER_MS (a test hook)", ""},
        {"PF_EXP_FAULT_AMOUNT", "PF_TEST_FAULT_AMOUNT (a test hook's parameter)", "1"},
        {"PF_EXP_FAULT_PICK", "PF_TEST_FAULT_PICK (a test hook's parameter)", ""},
        {"PF_EXP_FAULT_STALE_SHIP", "PF_TEST_FAULT_STALE_SHIP (a test hook's parameter)", "1"},
        // The subtree oracle and the rules it stands on (pf_Oracle.h).
        {"PF_EXP_ORACLE", "pf.oracle.placement", "all"},
        {"PF_EXP_ORACLE_DUALS", "pf.oracle.dual_step", "on"},
        {"PF_EXP_ORACLE_RESOLVE", "nothing: the fused LP is re-solved by the primal simplex, by rule", "primal"},
        {"PF_EXP_ORACLE_CONFIRM", "pf.oracle.confirm", "recursive"},
        {"PF_EXP_CONFIRM_WAIT_MS", "pf.oracle.confirm_wait_ms", "5000"},
        {"PF_EXP_CONFIRM_ROUTE", "pf.oracle.confirm_route", "auto"},
        {"PF_EXP_SUBTREE_MODEL", "pf.oracle.subtree_model", "gather"},
        {"PF_EXP_ORACLE_DUMP", "pf.oracle.dump_dir", ""},
        {"PF_EXP_MID_FULL_POINT", "pf.oracle.mid_full_point", "off"},
        {"PF_EXP_MID_POOL", "nothing: a mid keeps the pool of its children's points, by rule", "1"},
        {"PF_EXP_HONEST_MID", "nothing: honest mids are a rule", "1"},
        {"PF_EXP_INEXACT_GUARD", "nothing: the guard over inexact rounds is a rule", "1"},
        {"PF_EXP_REASK_LIMIT", "nothing: a parent re-asks at most 3 times inside one pricing call", "3"},
        {"PF_EXP_REMOTE_NO_FALLBACK", "nothing: DIP's built-in fallback never prices a remote block, by rule", "1"},
        {"PF_EXP_WINDOW_EXIT", "nothing: the window exit is a rule", "1"},
        {"PF_EXP_TRUE_BOUND", "nothing: the published bestBound is the search's true bound, by rule", "1"},
        {"PF_EXP_EXACT_GAP", "nothing: the two gap rules are absolute-only at the root and at mids, by rule", "both"},
        {"PF_EXP_EXACT_ROUND", "nothing: a round is exact only when every reply is proven, by rule", "1"},
        {"PF_EXP_EXACT_INCUMBENT", "nothing: the root's candidate value is recomputed from its column selection beyond noise, by rule", "2"},
        {"PF_EXP_ZERO_OPTIMUM", "nothing: a zero optimum is an optimum, by rule", "1"},
        {"PF_EXP_VERIFY_POINT", "nothing: every outgoing point is checked against its sender's own rows, by rule", "1"},
        {"PF_EXP_STOP_RESOLVABLE", "nothing: the resolvable stop is a rule", "1"},
        {"PF_EXP_REASK_LOOP_STOP", "nothing: twenty identical inexact answers end the campaign (protocol.reask_loop), by rule", "20"},
        {"PF_EXP_USTAR_PARALLEL", "nothing: the prices at the fused duals are asked together, by rule", "1"},
        {"PF_EXP_WARM_MIDS", "pf.oracle.mid_warm", "auto"},
        {"PF_EXP_WARM_TOPK", "pf.oracle.mid_warm_topk", "4"},
        {"PF_EXP_MID_COMPRESS", "pf.oracle.mid_compress", "auto"},
        {"PF_EXP_MID_BUDGET_CALLS_AUTO", "pf.oracle.mid_budget", "auto"},
        {"PF_EXP_MID_BUDGET_S_AUTO", "pf.oracle.mid_budget", "auto"},
        {"PF_EXP_MID_BUDGET_S", "pf.oracle.mid_budget (window: the campaign's window is the mid's seconds budget)", "auto"},
        {"PF_EXP_MID_BUDGET_CALLS", "nothing: a named call budget is not a setting (pf.oracle.mid_budget=adaptive derives one)", ""},
        {"PF_EXP_BRANCH_IN_MASTER", "nothing: DIP's branching is enforced in the master, by rule", "1"},
        {"PF_EXP_ERROR_BOUND", "nothing: an error carries the root's running valid bound, by rule", "1"},
        {"PF_EXP_EVAL_FATHOM_RECORD", "nothing: the eval-fathom with its record is a rule", "1"},
        // I, the integer oracle.
        {"PF_EXP_ORACLE_INTEGER", "pf.oracle.integer (mip_nodes | mip; dual_only, skip and plan are not modes of it)", "mip_nodes"},
        {"PF_EXP_ORACLE_MIP_S", "pf.oracle.mip_s", "10"},
        {"PF_EXP_ORACLE_MIP_GAP", "pf.oracle.mip_gap", "0"},
        {"PF_EXP_ORACLE_MIP_S_MID", "pf.oracle.mip_s_mid (0 is pf.oracle.mip_s)", "0"},
        {"PF_EXP_MIP_NO_POINT", "pf.oracle.mip_no_point", "warm"},
        {"PF_EXP_ROOT_EXACT", "pf.oracle.root_exact", "on"},
        {"PF_EXP_EXACT_NODE", "pf.oracle.root_exact (the root's; there is no setting for a mid)", "on"},
        {"PF_EXP_ROOT_BUDGET_S", "nothing: the root's budget is the campaign's window less pf.oracle.root_margin_s", ""},
        {"PF_EXP_ROOT_BUDGET_GUARD_S", "pf.oracle.root_budget_guard_s", "60"},
        {"PF_EXP_ROOT_ROUND_BUDGET", "pf.oracle.root_round_budget", "0"},
        {"PF_EXP_STOP_TOL", "nothing: not a setting (the guards' stop tolerance is pf.contract.stop_tol)", ""},
        // E, the engines and the GPU lane.
        {"PF_EXP_ORACLE_ENGINE", "pf.oracle.engine (auto | clp | highs; a GPU engine is named by pf.oracle.engine_gpu)", "auto"},
        {"PF_EXP_ORACLE_ENGINE_AUTO", "pf.oracle.engine_gpu", "none"},
        {"PF_EXP_ORACLE_ENGINE_MIN_ROWS", "pf.oracle.engine_gpu_min_rows", "250000"},
        {"PF_EXP_ORACLE_ENGINE_TOL", "pf.oracle.engine_tol", "1e-9"},
        {"PF_EXP_ORACLE_ENGINE_PCR", "pf.oracle.engine_pcr", "on"},
        {"PF_EXP_ORACLE_ENGINE_S", "pf.oracle.engine_s (0 is the rule)", "0"},
        {"PF_EXP_ENGINE_POINT_ACCEPT", "pf.oracle.point_contract (0 is strict)", "0"},
        {"PF_EXP_ENGINE_POINT_CLOSE", "nothing: under the contract the close reads its scale, by rule", "app"},
        {"PF_EXP_ENGINE_SEED_FIX", "nothing: DIP's TolZero is filed at 1e-12 where a GPU engine is named, by rule", "1"},
        {"PF_EXP_CONTRACT_PROOF_WORD", "nothing: a proof under the contract says proven_under_contract, by rule", "1"},
        {"PF_EXP_ENGINE_REFUSED_FALLBACK", "nothing: a refused or failed GPU solve is solved again by the exact engine (pf.oracle.engine_exact), by rule", ""},
        {"PF_EXP_GPU_LOCK", "pf.oracle.gpu_lock", "/tmp/pf_gpu.lock"},
        {"PF_EXP_ENGINE_TRACE", "PF_TEST_ENGINE_TRACE (a test hook)", ""},
        {"PF_EXP_BLOCK_ORDER_SEED", "PF_TEST_BLOCK_ORDER_SEED (a test hook)", ""},
        // The last environment switches: each a test hook under its own name, or a rule at the value every run
        // used.
        {"PF_EXP_ALPS_MSGLEVEL", "PF_TEST_ALPS_MSG_LEVEL (a test hook)", ""},
        {"PF_EXP_BOUNDTRACE", "PF_TEST_BOUND_TRACE (a test hook)", ""},
        {"PF_EXP_BRANCH_TRACE", "PF_TEST_BRANCH_TRACE (a test hook)", ""},
        {"PF_EXP_BT_RELTOL", "PF_TEST_BRANCH_TRACE_RELTOL (a test hook's parameter)", ""},
        {"PF_EXP_BUDGET_STOP_PRIMAL", "PF_TEST_BUDGET_STOP_PRIMAL (a test hook)", ""},
        {"PF_EXP_CAPTURE", "PF_TEST_CAPTURE_DIR (a test hook)", ""},
        {"PF_EXP_CHILD_FARM", "PF_TEST_CHILD_FARM (a test hook)", ""},
        {"PF_EXP_CHILD_FARM_ALIGN", "PF_TEST_CHILD_FARM_ALIGN (a test hook's parameter)", ""},
        {"PF_EXP_CHILD_FARM_THREADS", "PF_TEST_CHILD_FARM_THREADS (a test hook's parameter)", ""},
        {"PF_EXP_DIP_DUALSTAB", "PF_TEST_DIP_DUAL_STAB (a test hook)", ""},
        {"PF_EXP_DIRECTED_FARM", "PF_TEST_DIRECTED_FARM (a test hook)", ""},
        {"PF_EXP_DUALTRACE", "PF_TEST_DUAL_TRACE (a test hook)", ""},
        {"PF_EXP_DUMP_REQUEST", "PF_TEST_DUMP_REQUEST (a test hook)", ""},
        {"PF_EXP_EMPTY_REPLY", "PF_TEST_EMPTY_REPLY_ORIGIN (a test hook)", ""},
        {"PF_EXP_EVAL_FATHOM", "PF_TEST_EVAL_FATHOM (a test hook)", ""},
        {"PF_EXP_FARMPOOL_LOG", "PF_TEST_FARM_POOL_TRACE (a test hook)", ""},
        {"PF_EXP_FARM_SUPPLIER", "PF_TEST_FARM_SUPPLIER (a test hook)", ""},
        {"PF_EXP_FARM_WHEN_POOL_DRY", "PF_TEST_FARM_WHEN_POOL_DRY (a test hook)", ""},
        {"PF_EXP_FATHOM_ABS_TOL", "nothing: the inexact guard's absolute tolerance is 1e-6, by rule", "1e-6"},
        {"PF_EXP_FATHOM_REL_PCT", "nothing: ALPS's relative fathoming gap is 0.01 per cent, by rule", "0.01"},
        {"PF_EXP_GAP_TRACE", "PF_TEST_GAP_TRACE (a test hook)", ""},
        {"PF_EXP_HIGHS_PERSIST", "PF_TEST_HIGHS_PERSIST (a test hook)", ""},
        {"PF_EXP_INIT_VARS_LIMIT", "PF_TEST_INIT_VARS_LIMIT (a test hook)", ""},
        {"PF_EXP_INJECT_INFEASIBLE", "PF_TEST_FAULT_INFEASIBLE_POINT (a test hook)", ""},
        {"PF_EXP_INJECT_UNPROVEN", "PF_TEST_FAULT_UNPROVEN (a test hook)", ""},
        {"PF_EXP_LEAF_REFRESH", "PF_TEST_LEAF_REFRESH (a test hook)", ""},
        {"PF_EXP_LEDGER_DIAG", "PF_TEST_LEDGER_TRACE (a test hook)", ""},
        {"PF_EXP_MATCHAUDIT", "PF_TEST_MATCH_TRACE (a test hook)", ""},
        {"PF_EXP_MATCH_PROBE", "PF_TEST_MATCH_PROBE (a test hook)", ""},
        {"PF_EXP_MATCH_RECREATE", "PF_TEST_MATCH_RECREATE (a test hook)", ""},
        {"PF_EXP_MATCH_REPAIR", "PF_TEST_MATCH_REPAIR (a test hook)", ""},
        {"PF_EXP_MID_ALPHA", "PF_TEST_MID_ALPHA (a test hook)", ""},
        {"PF_EXP_MID_MASTER_AS_MIP", "PF_TEST_MID_MASTER_AS_MIP (a test hook)", ""},
        {"PF_EXP_NO_BRANCH", "PF_TEST_NO_BRANCH (a test hook)", ""},
        {"PF_EXP_NODE_LIMIT", "PF_TEST_NODE_LIMIT (a test hook)", ""},
        {"PF_EXP_NODE_REL_TOL", "nothing: a node's relative stop gap is 1e-4, by rule", "1e-4"},
        {"PF_EXP_ORACLE_DEEP", "PF_TEST_ORACLE_DEEP (a test hook)", ""},
        {"PF_EXP_ORACLE_ENGINE_CHECK_ROWS", "nothing: the engine's CLP cross-check runs on a fused LP of at most 20000 rows, by rule", "20000"},
        {"PF_EXP_PARENTTRACE", "PF_TEST_PARENT_TRACE (a test hook)", ""},
        {"PF_EXP_POINT_DIAG", "PF_TEST_POINT_TRACE (a test hook)", ""},
        {"PF_EXP_POOL_OFFER", "nothing: a mid's pool offers at most 8 points a block a round, by rule", "8"},
        {"PF_EXP_POOL_PERSIST", "PF_TEST_POOL_PERSIST (a test hook)", ""},
        {"PF_EXP_POOL_SELECT", "PF_TEST_POOL_SELECT (a test hook)", ""},
        {"PF_EXP_POOL_SELECT_EPS", "PF_TEST_POOL_SELECT_EPS (a test hook's parameter)", ""},
        {"PF_EXP_REDCOST_EPS", "PF_TEST_REDCOST_EPS (a test hook)", ""},
        {"PF_EXP_REPLY_DELAY_MS", "PF_TEST_FAULT_REPLY_DELAY_MS (a test hook)", ""},
        {"PF_EXP_ROOT_STOP_FLOOR", "PF_TEST_ROOT_STOP_FLOOR (a test hook)", ""},
        {"PF_EXP_WARM_KEEP_BASIS", "PF_TEST_WARM_KEEP_BASIS (a test hook)", ""},
        {"PF_EXP_WEDGE_FIX", "PF_TEST_REPLY_WAIT_SLICES (a test hook)", ""},
        {"PF_EXP_WIRETRACE", "PF_TEST_WIRE_TRACE (a test hook)", ""},
        {"PF_EXP_WIRETRACE_DIR", "PF_TEST_WIRE_TRACE_DIR (a test hook's parameter)", ""},
        // RETIRED NAMES END
    };
    return table;
}

inline std::string trim(const std::string& text)
{
    const std::string::size_type first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return std::string();
    const std::string::size_type last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1U);
}

/** The retired table's row for \p name, or null: a retired name given in a document is refused by that name. */
inline const pf_ConfigRetired* retiredNamed(const std::string& name)
{
    for (const pf_ConfigRetired& gone : retired())
    {
        if (name == gone.variable) return &gone;
    }
    return nullptr;
}

inline const pf_ConfigKeyInfo* find(const std::string& key)
{
    for (const pf_ConfigKeyInfo& info : keys())
    {
        if (key == info.key) return &info;
    }
    return nullptr;
}

/** Empty when \p value is one \p info takes; else why it is not. */
inline std::string refusalOf(const pf_ConfigKeyInfo& info, const std::string& value)
{
    const std::string form(info.form);
    if (form.compare(0U, 5U, "enum:") == 0)
    {
        std::istringstream words(form.substr(5U));
        std::string word;
        while (std::getline(words, word, '|'))
        {
            if (value == word) return std::string();
        }
        // The one value that is asked for and not built, said with its reason.
        if (std::string(info.key) == "pf.transport.data" && (value == "rtps_udp" || value == "udp"))
        {
            return "rtps_udp_not_built (RTPS/UDP data filters at the reader: every reader takes every "
                   "REDUCED_COSTS sample, and a message must stay under the MTU; tcp is the only built value)";
        }
        return "not_one_of_" + form.substr(5U);
    }
    if (form.compare(0U, 4U, "int:") == 0)
    {
        const std::string::size_type colon = form.find(':', 4U);
        const long long low = std::atoll(form.substr(4U, colon - 4U).c_str());
        const long long high = std::atoll(form.substr(colon + 1U).c_str());
        if (value.empty() || value.find_first_not_of("0123456789") != std::string::npos || value.size() > 12U)
        {
            return "not_a_whole_number";
        }
        const long long parsed = std::atoll(value.c_str());
        if (parsed < low || parsed > high)
        {
            return "outside_" + std::to_string(low) + "_to_" + std::to_string(high);
        }
        return std::string();
    }
    if (form.compare(0U, 5U, "real:") == 0)
    {
        const std::string::size_type colon = form.find(':', 5U);
        const double low = std::strtod(form.substr(5U, colon - 5U).c_str(), nullptr);
        const double high = std::strtod(form.substr(colon + 1U).c_str(), nullptr);
        char* end = nullptr;
        const double parsed = value.empty() ? 0.0 : std::strtod(value.c_str(), &end);
        if (value.empty() || end == nullptr || *end != '\0' || !std::isfinite(parsed)) return "not_a_number";
        if (parsed < low || parsed > high) return "outside_" + form.substr(5U, colon - 5U) + "_to_" + form.substr(colon + 1U);
        return std::string();
    }
    if (value.find_first_of(";\n\r") != std::string::npos) return "carries_a_separator";
    return std::string();
}

} // namespace pf_ConfigDetail

// the most a configuration file (PF_CONFIG=@<file>) or a pair pre-flight result file may hold: a hard-wired ceiling,
// no key; a larger file is unreadable
inline constexpr std::size_t pf_ConfigFileMaxBytes = 16U * 1024U * 1024U;

/**
 * The keys of one process: every default, overlaid by what PF_CONFIG named.
 * Built once (instance()); the unit tests build their own with parse().
 */
class pf_Config
{
public:
    /** Every key at its default. */
    pf_Config()
    {
        for (const pf_ConfigKeyInfo& info : pf_ConfigDetail::keys()) m_Values[info.key] = info.defaultValue;
    }

    /**
     * Overlay \p text: `@<file>` reads the file (one key=value per line, `#`
     * comments), anything else is `key=value` pairs separated by `;` or
     * newlines. Every refusal is appended to refusals() and leaves its key at
     * the value it had.
     */
    void parse(const std::string& text)
    {
        std::string body = pf_ConfigDetail::trim(text);
        if (body.empty()) return;
        // in a file a # runs to the end of its line: a ; inside a comment starts no item
        const bool fromFile = body[0] == '@';
        if (body[0] == '@')
        {
            const std::string path = pf_ConfigDetail::trim(body.substr(1U));
            // a regular file of at most pf_ConfigFileMaxBytes, opened without waiting; anything else is unreadable
            std::string fileText;
            if (pf_ReadBoundedInputFile(path, pf_ConfigFileMaxBytes, fileText) != pf_InputFileOutcome::Read)
            {
                m_Refusals.push_back("file=" + path + " why=unreadable");
                m_Source = "file:" + path + "(unreadable)";
                return;
            }
            body.swap(fileText);
            m_Source = "file:" + path;
        }
        else
        {
            m_Source = "inline";
        }
        std::string item;
        bool comment = false;
        // a refusal names an item by its size and, in a file, its line -- never by its text, which may be anything the
        // named file held
        std::size_t lineNumber = 1U;
        std::size_t itemLine = 1U;
        for (std::string::size_type at = 0U; at <= body.size(); ++at)
        {
            const char c = at < body.size() ? body[at] : '\n';
            const std::size_t charLine = lineNumber;
            if (c == '\n') ++lineNumber;
            if (comment && c != '\n') continue;
            if (fromFile && c == '#')
            {
                comment = true;
                continue;
            }
            if (c != ';' && c != '\n')
            {
                if (item.empty()) itemLine = charLine;
                item.push_back(c);
                continue;
            }
            comment = false;
            std::string line = item;
            item.clear();
            const std::string::size_type hash = line.find('#');
            if (hash != std::string::npos) line.erase(hash);
            line = pf_ConfigDetail::trim(line);
            if (line.empty()) continue;
            const std::string where = fromFile ? " line=" + std::to_string(itemLine) : std::string();
            const std::string::size_type equals = line.find('=');
            if (equals == std::string::npos)
            {
                m_Refusals.push_back("item_bytes=" + std::to_string(line.size()) + where + " why=no_equals_sign");
                continue;
            }
            const std::string key = pf_ConfigDetail::trim(line.substr(0U, equals));
            const std::string value = pf_ConfigDetail::trim(line.substr(equals + 1U));
            const pf_ConfigKeyInfo* info = pf_ConfigDetail::find(key);
            if (info == nullptr)
            {
                // a retired name is refused by its own name, with the name that replaced it
                if (const pf_ConfigRetired* gone = pf_ConfigDetail::retiredNamed(key))
                {
                    m_Refusals.push_back(std::string("retired=") + gone->variable + where + " replaced_by=\"" + gone->replacedBy
                                         + "\"");
                    continue;
                }
                // an unknown key is named only where it reads as a key: pf., at most 128 bytes, letters, digits, _ and .
                const bool namedKey = key.size() <= 128U && key.compare(0U, 3U, "pf.") == 0
                    && key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.")
                        == std::string::npos;
                m_Refusals.push_back("key=" + (namedKey ? key : std::string("<invalid>")) + " key_bytes="
                                     + std::to_string(key.size()) + where + " why=unknown_key");
                continue;
            }
            const std::string refusal = pf_ConfigDetail::refusalOf(*info, value);
            if (!refusal.empty())
            {
                m_Refusals.push_back("key=" + key + " value_bytes=" + std::to_string(value.size()) + where + " why="
                                     + refusal + " default=" + info->defaultValue);
                continue;
            }
            m_Values[key] = value;
            m_Set[key] = true;
        }
    }

    /** The value of \p key; empty for a key this file does not define. */
    std::string get(const std::string& key) const
    {
        const std::map<std::string, std::string>::const_iterator found = m_Values.find(key);
        return found == m_Values.end() ? std::string() : found->second;
    }

    long getLong(const std::string& key) const { return std::atol(get(key).c_str()); }

    /** A `real` key's value. */
    double getDouble(const std::string& key) const { return std::strtod(get(key).c_str(), nullptr); }

    /** True when PF_CONFIG named \p key (and its value is taken). */
    bool isSet(const std::string& key) const { return m_Set.find(key) != m_Set.end(); }

    const std::vector<std::string>& refusals() const { return m_Refusals; }
    const std::string& source() const { return m_Source; }

    /** `cfg.transport.priority=0 cfg.<group>.<name>=<value> ...`: the rule with no key first, then every key in the table's order. */
    std::string recordText() const
    {
        std::string text = "cfg.transport.priority=0";
        for (const pf_ConfigKeyInfo& info : pf_ConfigDetail::keys())
        {
            const std::string value = get(info.key);
            text += " cfg." + std::string(info.key).substr(3U) + "=" + (value.empty() ? std::string("-") : value);
        }
        return text;
    }

    /** The keys PF_CONFIG named, as an inline list (`k=v;k=v`), in the table's order: what a launcher hands on. */
    std::string inlineText() const
    {
        std::string text;
        for (const pf_ConfigKeyInfo& info : pf_ConfigDetail::keys())
        {
            if (!isSet(info.key)) continue;
            if (!text.empty()) text += ";";
            text += std::string(info.key) + "=" + get(info.key);
        }
        return text;
    }

    /** `cfg.<group>.<name>=<value>` for one key (a record that names the key where it named a switch). */
    std::string recordOf(const std::string& key) const
    {
        const std::string value = get(key);
        return "cfg." + key.substr(3U) + "=" + (value.empty() ? std::string("-") : value);
    }

    /** The process's own keys: the defaults overlaid by PF_CONFIG, read once. */
    static const pf_Config& instance()
    {
        static const pf_Config config = []() -> pf_Config
        {
            pf_Config built;
            const char* const raw = std::getenv("PF_CONFIG");
            if (raw != nullptr) built.parse(raw);
            return built;
        }();
        return config;
    }

    /** The retired variables this process's environment still carries, each as one record's text. */
    static std::vector<std::string> retiredFound()
    {
        std::vector<std::string> lines;
        for (const pf_ConfigRetired& gone : pf_ConfigDetail::retired())
        {
            if (std::getenv(gone.variable) == nullptr) continue;
            std::string line = std::string("retired=") + gone.variable + " replaced_by=\"" + gone.replacedBy + "\"";
            if (gone.defaultValue[0] != '\0') line += std::string(" default=") + gone.defaultValue;
            lines.push_back(line);
        }
        return lines;
    }

    /**
     * The process's record, once: its keys, every refusal, and one line per
     * retired variable it found. \p role is `rmp`, `sub`, `ovr`, `reg`, `app`,
     * `conductor` or `launch`.
     */
    static void announce(const char* role)
    {
        static std::once_flag once;
        std::call_once(once, [role]()
        {
            std::cout << announcement(role);
            std::cout.flush();
        });
    }

    /** The record's text (announce() prints it on stdout; a process whose stdout is a protocol prints it elsewhere). */
    static std::string announcement(const char* role)
    {
        const pf_Config& config = instance();
        std::ostringstream out;
        out << "PF_CONFIG role=" << role << " source=" << config.source() << " " << config.recordText() << "\n";
        for (const std::string& refusal : config.refusals())
        {
            out << "PF_CONFIG refused " << refusal << "\n";
        }
        for (const std::string& line : retiredFound())
        {
            out << "PF_CONFIG refused " << line << "\n";
        }
        return out.str();
    }

private:
    std::map<std::string, std::string> m_Values;
    std::map<std::string, bool> m_Set;
    std::vector<std::string> m_Refusals;
    std::string m_Source = "default";
};

//---------------------------------------------------------------------------
// The typed readers the sites use. One read per process.
//---------------------------------------------------------------------------

/** THE RULE WITH NO KEY: every TRANSPORT_PRIORITY QoS PlasticFog sets is 0.
 *  OpenDDS's RTPS discovery advertises every remote publication at priority 0
 *  while its TCP transport keys a link by priority, so a writer at any other
 *  priority never completes an association under RTPS discovery with TCP data;
 *  under the repository, 0 removes the permanent pair miss. */
inline int pf_TransportPriority() { return 0; }

/**
 * THE DISCOVERY FORM a launcher is to use: the key pf.transport.discovery
 * when PF_CONFIG names it; else `repository` when the launcher is given an
 * InfoRepo port on its own command line (a port named IS the repository
 * form: it is the only thing a port can mean, and every launch line written
 * before this key existed carries one); else the key's default, `rtps`.
 */
inline std::string pf_DiscoveryFor(bool infoRepoPortNamed, const pf_Config& config = pf_Config::instance())
{
    if (config.isSet("pf.transport.discovery")) return config.get("pf.transport.discovery");
    if (infoRepoPortNamed) return "repository";
    return config.get("pf.transport.discovery");
}

/** pf.gate.results_match_wait_s: the submission gate's wait; 0 = the compile-time probe. */
inline long pf_ResultsMatchWaitSeconds()
{
    static const long seconds = pf_Config::instance().getLong("pf.gate.results_match_wait_s");
    return seconds;
}

/** pf.hosting.module_match_wait_s: the distribution service's wait for a child's module reader; 0 = write blind. */
inline long pf_ModuleMatchWaitSeconds()
{
    static const long seconds = pf_Config::instance().getLong("pf.hosting.module_match_wait_s");
    return seconds;
}

/** pf.hosting.pair_repair: a master repairs an unmatched pair before it aborts. */
inline bool pf_PairRepair()
{
    static const bool on = (pf_Config::instance().get("pf.hosting.pair_repair") == "on");
    return on;
}

/** pf.hosting.pair_wait_s: the pair repair's wait per step. */
inline long pf_PairWaitSeconds()
{
    static const long seconds = pf_Config::instance().getLong("pf.hosting.pair_wait_s");
    return seconds;
}

/** pf.hosting.match_gate_s: the match gate's bound where the pair repair is off; 0 = no gate. */
inline long pf_MatchGateSeconds()
{
    static const long seconds = pf_Config::instance().getLong("pf.hosting.match_gate_s");
    return seconds;
}

/** pf.hosting.restart_dir: the directory a launcher watches for restart requests; empty = none. */
inline const std::string& pf_RestartDir()
{
    static const std::string dir = pf_Config::instance().get("pf.hosting.restart_dir");
    return dir;
}

/**
 * pf.hosting.pair_preflight_result: what the launcher's pair pre-flight found for the pair whose child is \p child:
 * `complete`, `repaired` (its child is restarted and the pair then holds), `incomplete`, or `none` (no pre-flight left
 * a result, or it says nothing of that child). The file is `outcome <complete|incomplete>` then one
 * `child <id> <verdict>` line per child that is ever read incomplete; a child it does not name held from the first.
 */
inline std::string pf_PairPreflightVerdictIn(const std::string& path, unsigned long long child)
{
    if (path.empty()) return "none";
    // a regular file of at most pf_ConfigFileMaxBytes, opened without waiting; anything else says nothing
    std::string text;
    if (pf_ReadBoundedInputFile(path, pf_ConfigFileMaxBytes, text) != pf_InputFileOutcome::Read) return "none";
    std::istringstream file(text);
    std::string word, verdict = "none";
    bool haveOutcome = false;
    while (file >> word)
    {
        if (word == "outcome") { std::string o; file >> o; haveOutcome = true; if (verdict == "none") verdict = "complete"; (void)o; }
        else if (word == "child")
        {
            unsigned long long id = 0ULL; std::string v;
            file >> id >> v;
            if (id == child) return v.empty() ? std::string("incomplete") : v;
        }
    }
    return haveOutcome ? verdict : std::string("none");
}
inline std::string pf_PairPreflightVerdictFor(unsigned long long child)
{
    return pf_PairPreflightVerdictIn(pf_Config::instance().get("pf.hosting.pair_preflight_result"), child);
}

/** THE RULE WITH NO KEY: the association record (the match timelines, the module gate's record, the REDUCED_COSTS
 *  counters) is always written. */
inline bool pf_AssocRecord() { return true; }

/** THE RULE WITH NO KEY: a master numbers its children's blocks by ascending service id, the module id breaking a tie
 *  (the staging walk, pf_StagingPlan_Graph.cpp). A block's number is then a function of the document's own service
 *  ids and never of the problem's name. Record: PF_BLOCK_ORDER master_service= ... blocks= ... */
inline bool pf_HostingBlockOrderByServiceId() { return true; }

/** pf.hosting.gather_chunk_bytes. */
inline std::size_t pf_GatherChunkBytes()
{
    static const std::size_t bytes =
        static_cast<std::size_t>(pf_Config::instance().getLong("pf.hosting.gather_chunk_bytes"));
    return bytes;
}

/** pf.hosting.model_wait_s. */
inline long pf_ModelWaitSeconds()
{
    static const long seconds = pf_Config::instance().getLong("pf.hosting.model_wait_s");
    return seconds;
}

/** pf.hosting.ready_timeout_s. */
inline long pf_ReadyTimeoutSeconds()
{
    static const long seconds = pf_Config::instance().getLong("pf.hosting.ready_timeout_s");
    return seconds;
}

/**
 * THE FORM OF THE EXACT ENGINE'S DEFAULT TIME LIMIT (the key pf.oracle.engine_s
 * names another; at its default, 0, this form rules):
 *
 *     seconds(rows) = max(300, 2 x 236 x (rows / 266,964) ^ 2.768)
 *
 * from HiGHS's measured walls on the fused LP of a root: 5.4 s at 68,204
 * rows, 236 s at 266,964 and 1,388 s at 533,638. The exponent is the one the
 * two smaller sizes give (ln(236 / 5.4) / ln(266,964 / 68,204) = 2.768; the
 * two larger give 2.558), the anchor is the middle size and the factor of two
 * is the margin; 300 s, the limit every measured row up to 266,964 rows ran
 * under, is the floor. It gives 300 s at 68,204 rows, 472 s at 266,964 and
 * 3,210 s at 533,638 (2.3 times the measured wall there). A constant 300 s ended
 * the 533,638-row solve after 305,932 of 1,014,207 iterations.
 *
 * IT IS THE EXACT ENGINE'S AND NOT THE GPU ENGINES'. cuOpt's PDLP solves the
 * 266,964-row LP in 15 s and the 533,638-row one in 33 s: a GPU solve that
 * converges does so well inside 300 s. One that does NOT converge -- one
 * strict solve in thirteen did not -- spends its whole limit before the
 * fallback acts, so a longer limit only makes that cost more. The GPU engines
 * keep 300 s at every size (pf_OracleEngine.h).
 */
inline double pf_EngineSecondsDefaultFor(long rows)
{
    if (rows <= 0L) return 300.0;
    const double scaled = 2.0 * 236.0 * std::pow(static_cast<double>(rows) / 266964.0, 2.768);
    return scaled > 300.0 ? scaled : 300.0;
}
