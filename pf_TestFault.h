//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_TestFault.h -- THE FAULT HOOKS. TEST HOOKS, ONE-DIRECTIONAL AND NAMED.
//
// Each is a PF_TEST_FAULT_* variable read by ONE named service, that can only make that service's behaviour WORSE; none
// can improve a result. They are compiled into the product's own executables, because the fault matrix (tests/e2e/lfl,
// the suite `matrix`) runs against the product's binary and nothing else; they are inert unless set; and a release gate
// runs with every one of them unset. A run under any of them says so on every service's gate line (PF_TEST_FAULT gate
// ...), at each application of the fault (PF_TEST_FAULT event=...), and on the published envelope (the diagnostic
// `fault=<kind>@<service>`), so an answer made under a hook cannot be taken for one that is not. (pf_Config.h's retired-names table names the
// switches these hooks replace; those names are not read.)
//
//   PF_TEST_FAULT_DELAY_READER_MS=<ms>   The asking client of an update (pf_App --update) creates its answer
//       DataReader <ms> AFTER it has sent the update, instead of before: the race a plain test never fires.
//       The distribution service's one VOLATILE answer waits for the named DataReader (the one-shot sample rule,
//       pf_OneshotWait.h); without that rule the answer would be written to no DataReader and lost. Record:
//       PF_TEST_FAULT event=delay_reader.
//
//   THE FAULT MATRIX (A4). <S> is a service id; the hook acts in the process whose own id is <S> and nowhere else.
//   PF_TEST_FAULT_MODEL=relax@<S>     The mid <S> SHIPS a gathered model with one of its OWN rows dropped (its parent's
//       fused LP is a relaxation of the truth). The model it holds, prices and checks against stays true.
//   PF_TEST_FAULT_MODEL=tighten@<S>   The mid <S> SHIPS a gathered model with one bound of that row tightened by
//       PF_TEST_FAULT_AMOUNT (a >= row's floor raised, a <= row's ceiling lowered), so the true optimum is cut off in
//       its parent's fused LP. The model it holds stays true.
//   PF_TEST_FAULT_MODEL=stale@<S>     The mid <S> ships its TRUE model, and THEN moves that same bound in its own model
//       (the app it holds and every campaign's fresh one): the parent holds a model that is no longer the child's.
//   PF_TEST_FAULT_MODEL=stale_loose@<S>   the same, the other way -- after shipping its true model
//       the mid moves that bound OUTWARD in its own model, so the model its parent holds is then TIGHTER than the
//       child's (from the parent's side this is `tighten`, but by an honest child whose model changed).
//       The row: the mid's own (core) row with the most nonzeros, the first on ties -- on the f4 families its cost
//       row -- or the own row PF_TEST_FAULT_PICK=<index> names.
//       On a LEAF <S> (a price child, which ships no model of its own): stale@ | stale_loose@ move the leaf's live
//       model -- the container its pricing and its confirmations read -- at its first load (the moment `ship`) or at
//       the moment PF_TEST_FAULT_STALE_AFTER names, and again after each later load in the process; the row is the
//       leaf's with the most nonzeros, or PF_TEST_FAULT_PICK's; an equality row moves as a whole (its right-hand
//       side up for stale, down for stale_loose). With PF_TEST_FAULT_COLUMN=<full name> the leaf holds that column at
//       its lower bound instead: its live model is then a part of its parent's copy, and a point of the copy that uses
//       the column is no longer its own. Its parent's copy of the leaf's model stays true.
//   PF_TEST_FAULT_PLAN=corrupt@<S>    The child <S>, in a CONFIRM exchange, alters one coordinate of the plan AFTER
//       checking it, in the copy it returns (a leaf's reply carries the point as sent) or keeps (a mid returns no
//       plan: its copy is its ledger's seed entry). The largest coordinate, lowered by PF_TEST_FAULT_AMOUNT.
//   PF_TEST_FAULT_PLAN=corrupt_seed@<S>   A confirmation returns only a verdict and the parent seeds its own copy,
//       so the corruption is the PARENT's: <S> seeds the first plan a child confirmed with one coordinate altered
//       (the costliest under its objective, made PF_TEST_FAULT_AMOUNT cheaper). What it seeds is not what is checked.
//   PF_TEST_FAULT_CONFIRM=lie@<S>     The child <S> answers CONFIRMED to a slice, plan or candidate that FAILS its own
//       check; the record names the row it lied about and by how much.
//   PF_TEST_FAULT_STALE_AFTER=plan_confirm | price_reply[:<n>]   stale@ | stale_loose@<S> is applied at another moment
//       than a model ship: after the mid <S> has CONFIRMED its first plan or slice (its model moves before the
//       certificate's trust-price round, whose probe then meets it), or after its n-th PRICE REPLY (n = 1 where none
//       is given: its model moves after the trust-price round and before the candidate is asked about; a larger n
//       moves it in the middle of its parent's pricing rounds, after bounds were filed over the model it held).
//   PF_TEST_FAULT_PRICE=truncate@<S>  The child <S> answers a price it PROVED as `inner_truncated`, its proved minimum
//       beside it as its bound (`;lb=<v>`): it claims less than it earned, as a child cut by a cap does.
//   PF_TEST_FAULT_PRICE=blank@<S>     The child <S> sends its price reply's proof token EMPTY: a claim nobody stamped.
//   PF_TEST_FAULT_PRICE=figure@<S>    The leaf <S>'s engine reports each solved round's objective PF_TEST_FAULT_AMOUNT
//       above the value of the point it returns, as a figure carried over from an earlier solve stands; the leaf
//       publishes the point's value under the round's costs whatever the figure. Record: PF_TEST_FAULT
//       event=price_figure ... engine_figure= point_value= published= published_is_point=0|1 (the leaf's stdout).
//   PF_TEST_FAULT_WARM=corrupt@<S>   The root <S>, where its GPU engine is given its last answer's point
//       (pf.oracle.root_warm=on, pf_RootStart.h), moves the WARM solve's point before the row check judges it: the first
//       column with a finite bound is put outside that bound by max(1, |bound|), beyond any contract. The check refuses it
//       and the GPU engine solves again without the point, as a cold start does, its answer judged as a cold one is;
//       nothing else is touched. Record: PF_TEST_FAULT event=warm_corrupt (the root's stdout).
//   PF_TEST_FAULT_MIP_POINT=fractional@<S> | row@<S>   The root <S>, where its fused MIP is handed to the GPU engine
//       (pf.oracle.engine_gpu_mip, pf_OracleMipEngine.h), alters the engine's point before the product's check judges
//       it: `fractional` moves the first integer column that can move by a half within its bounds by a half; `row`
//       moves the first column whose move by one within its bounds puts a row beyond its tolerance by one. The check
//       refuses the point and CBC answers the same model; nothing else is touched. Record: PF_TEST_FAULT
//       event=mip_point_fractional | mip_point_row (the root's stdout).
//   PF_TEST_FAULT_STAGE=corrupt@<S>   The conductor or launcher staging the service <S> from its template alters one
//       byte of the copy's binary (the middle one) after copying it: the copy that would run is not the template's.
//       Read at each staging, not once, so a test may set it between two stagings. Record: PF_TEST_FAULT
//       event=stage_corrupt service=<S> byte=<n> (stderr of the staging process).
//   Records: PF_TEST_FAULT gate (every RMP and leaf process); PF_TEST_FAULT event=model_relax | model_tighten |
//   model_stale | plan_corrupt | seed_corrupt | lie | price_truncate | price_blank | price_figure | warm_corrupt |
//   mip_point_fractional | mip_point_row; the envelope's diagnostic `fault=<kind>@<service>[,...]`, which names
//   PF_TEST_FAULT_WARM as `warm_corrupt@<S>`, PF_TEST_FAULT_MIP_POINT as `mip_point_<kind>@<S>`, and also the two association
//   hooks a process carries (PF_TEST_FAULT_PAIR as `pair@<child>[:always]`, PF_TEST_FAULT_RESULTS as
//   `results@<master>[:always]`).
//---------------------------------------------------------------------------

#ifndef PF_TEST_FAULT_H
#define PF_TEST_FAULT_H

#include <atomic>
#include <cstdlib>
#include <string>

/** PF_TEST_FAULT_DELAY_READER_MS (A3): 0 when unset or malformed. */
inline long pf_TestFaultDelayReaderMs()
{
    static const long ms = []() -> long
    {
        const char* const raw = std::getenv("PF_TEST_FAULT_DELAY_READER_MS");
        if (raw == nullptr || *raw == '\0') return 0L;
        char* end = nullptr;
        const long v = std::strtol(raw, &end, 10);
        return (end != nullptr && *end == '\0' && v > 0L) ? v : 0L;
    }();
    return ms;
}

/** One hook's value, `<kind>@<service id>`. */
struct pf_TestFaultSpec
{
    bool set = false;      // the variable is set at all
    bool valid = false;    // it parsed, and the kind is one of the hook's own
    std::string raw;
    std::string kind;
    unsigned long long service = 0ULL;
};
inline pf_TestFaultSpec pf_TestFaultParse(const char* variable, const char* kinds)
{
    pf_TestFaultSpec s;
    const char* const raw = std::getenv(variable);
    if (raw == nullptr || *raw == '\0') return s;
    s.set = true;
    s.raw = raw;
    const std::string::size_type at = s.raw.find('@');
    if (at == std::string::npos || at == 0U || at + 1U >= s.raw.size()) return s;
    s.kind = s.raw.substr(0, at);
    char* end = nullptr;
    s.service = std::strtoull(s.raw.c_str() + at + 1U, &end, 10);
    if (end == nullptr || *end != '\0' || s.service == 0ULL) return s;
    const std::string all = std::string("|") + kinds + "|";
    s.valid = all.find("|" + s.kind + "|") != std::string::npos;
    return s;
}
inline const pf_TestFaultSpec& pf_TestFaultModel()
{
    static const pf_TestFaultSpec s = pf_TestFaultParse("PF_TEST_FAULT_MODEL", "relax|tighten|stale|stale_loose");
    return s;
}
inline const pf_TestFaultSpec& pf_TestFaultPlan()
{
    static const pf_TestFaultSpec s = pf_TestFaultParse("PF_TEST_FAULT_PLAN", "corrupt|corrupt_seed");
    return s;
}
inline const pf_TestFaultSpec& pf_TestFaultConfirm()
{
    static const pf_TestFaultSpec s = pf_TestFaultParse("PF_TEST_FAULT_CONFIRM", "lie");
    return s;
}
inline const pf_TestFaultSpec& pf_TestFaultPrice()
{
    static const pf_TestFaultSpec s = pf_TestFaultParse("PF_TEST_FAULT_PRICE", "truncate|blank|figure");
    return s;
}
inline const pf_TestFaultSpec& pf_TestFaultWarm()
{
    static const pf_TestFaultSpec s = pf_TestFaultParse("PF_TEST_FAULT_WARM", "corrupt");
    return s;
}
inline const pf_TestFaultSpec& pf_TestFaultMipPoint()
{
    static const pf_TestFaultSpec s = pf_TestFaultParse("PF_TEST_FAULT_MIP_POINT", "fractional|row");
    return s;
}
/** PF_TEST_FAULT_STAGE, read on each call (a staging reads it each time it stages). */
inline pf_TestFaultSpec pf_TestFaultStage()
{
    return pf_TestFaultParse("PF_TEST_FAULT_STAGE", "corrupt");
}
inline bool pf_TestFaultStageIs(const char* kind, unsigned long long service)
{
    const pf_TestFaultSpec s = pf_TestFaultStage();
    return s.valid && s.service == service && s.kind == kind;
}
inline bool pf_TestFaultModelIs(const char* kind, unsigned long long service)
{
    const pf_TestFaultSpec& s = pf_TestFaultModel();
    return s.valid && s.service == service && s.kind == kind;
}
inline bool pf_TestFaultPlanIs(const char* kind, unsigned long long service)
{
    const pf_TestFaultSpec& s = pf_TestFaultPlan();
    return s.valid && s.service == service && s.kind == kind;
}
inline bool pf_TestFaultConfirmIs(const char* kind, unsigned long long service)
{
    const pf_TestFaultSpec& s = pf_TestFaultConfirm();
    return s.valid && s.service == service && s.kind == kind;
}
inline bool pf_TestFaultPriceIs(const char* kind, unsigned long long service)
{
    const pf_TestFaultSpec& s = pf_TestFaultPrice();
    return s.valid && s.service == service && s.kind == kind;
}
inline bool pf_TestFaultWarmIs(const char* kind, unsigned long long service)
{
    const pf_TestFaultSpec& s = pf_TestFaultWarm();
    return s.valid && s.service == service && s.kind == kind;
}
inline bool pf_TestFaultMipPointIs(const char* kind, unsigned long long service)
{
    const pf_TestFaultSpec& s = pf_TestFaultMipPoint();
    return s.valid && s.service == service && s.kind == kind;
}
/** PF_TEST_FAULT_AMOUNT: how far a bound or a coordinate is moved (default 1). */
inline double pf_TestFaultAmount()
{
    static const double amount = []() -> double
    {
        const char* const raw = std::getenv("PF_TEST_FAULT_AMOUNT");
        if (raw == nullptr || *raw == '\0') return 1.0;
        char* end = nullptr;
        const double v = std::strtod(raw, &end);
        return (end != nullptr && *end == '\0' && v > 0.0) ? v : 1.0;
    }();
    return amount;
}
/** PF_TEST_FAULT_PICK: the own row a model fault acts on (-1 = the densest). */
inline long pf_TestFaultPick()
{
    static const long pick = []() -> long
    {
        const char* const raw = std::getenv("PF_TEST_FAULT_PICK");
        if (raw == nullptr || *raw == '\0') return -1L;
        char* end = nullptr;
        const long v = std::strtol(raw, &end, 10);
        return (end != nullptr && *end == '\0' && v >= 0L) ? v : -1L;
    }();
    return pick;
}
/** PF_TEST_FAULT_COLUMN=<full name>: on a leaf, stale@ holds that column of its live model at its lower bound instead
 *  of moving a row (empty = a row). */
inline const std::string& pf_TestFaultColumn()
{
    static const std::string column = []() -> std::string
    {
        const char* const raw = std::getenv("PF_TEST_FAULT_COLUMN");
        return (raw != nullptr) ? std::string(raw) : std::string();
    }();
    return column;
}
/** PF_TEST_FAULT_STALE_SHIP=<n> (the revision stamp's test): stale@ | stale_loose@ is applied after the named mid's n-th model ship (default 1). */
inline unsigned long pf_TestFaultStaleShip()
{
    static const unsigned long n = []() -> unsigned long
    {
        const char* const raw = std::getenv("PF_TEST_FAULT_STALE_SHIP");
        if (raw == nullptr || *raw == '\0') return 1UL;
        char* end = nullptr;
        const unsigned long v = std::strtoul(raw, &end, 10);
        return (end != nullptr && *end == '\0' && v >= 1UL) ? v : 1UL;
    }();
    return n;
}
/** The stale fault's moment and count, read from a value: `plan_confirm`, `price_reply` or `price_reply:<n>` (n >= 1);
 *  anything else is `ship`. The count is 1 where none is given. */
inline std::string pf_TestFaultStaleMomentOf(const std::string& value, unsigned long& nthReply)
{
    nthReply = 1UL;
    if (value == "plan_confirm" || value == "price_reply") return value;
    const std::string counted("price_reply:");
    if (value.compare(0, counted.size(), counted) == 0 && value.size() > counted.size())
    {
        char* end = nullptr;
        const unsigned long n = std::strtoul(value.c_str() + counted.size(), &end, 10);
        if (end != nullptr && *end == '\0' && n >= 1UL)
        {
            nthReply = n;
            return "price_reply";
        }
    }
    return "ship";
}
/** PF_TEST_FAULT_STALE_AFTER: the stale fault's moment -- `ship` (unset, or any other value), `plan_confirm` or `price_reply`. */
inline const std::string& pf_TestFaultStaleMoment()
{
    static const std::string moment = []() -> std::string
    {
        const char* const raw = std::getenv("PF_TEST_FAULT_STALE_AFTER");
        unsigned long ignored = 1UL;
        return pf_TestFaultStaleMomentOf((raw != nullptr) ? raw : "", ignored);
    }();
    return moment;
}
/** PF_TEST_FAULT_STALE_AFTER=price_reply:<n>: the price reply after which the model moves (1 where none is given). */
inline unsigned long pf_TestFaultStaleReply()
{
    static const unsigned long nth = []() -> unsigned long
    {
        const char* const raw = std::getenv("PF_TEST_FAULT_STALE_AFTER");
        unsigned long n = 1UL;
        (void)pf_TestFaultStaleMomentOf((raw != nullptr) ? raw : "", n);
        return n;
    }();
    return nth;
}
/** stale@<S>: set once the named mid has shipped its model; from then on its own model carries the moved bound. */
inline std::atomic<bool>& pf_TestFaultStaleArmed()
{
    static std::atomic<bool> armed{false};
    return armed;
}
/** PF_TEST_FAULT_PAIR and PF_TEST_FAULT_RESULTS as this process's environment has them (their readers are the
 *  association's and the application's own): empty when unset. */
inline const std::string& pf_TestFaultPairRaw()
{
    static const std::string raw = []() -> std::string { const char* const v = std::getenv("PF_TEST_FAULT_PAIR"); return (v != nullptr) ? v : ""; }();
    return raw;
}
inline const std::string& pf_TestFaultResultsRaw()
{
    static const std::string raw = []() -> std::string { const char* const v = std::getenv("PF_TEST_FAULT_RESULTS"); return (v != nullptr) ? v : ""; }();
    return raw;
}
/** Any fault hook set in this process's environment (whoever it names). */
inline bool pf_TestFaultAny()
{
    return pf_TestFaultModel().set || pf_TestFaultPlan().set || pf_TestFaultConfirm().set || pf_TestFaultPrice().set
        || pf_TestFaultWarm().set || pf_TestFaultMipPoint().set || pf_TestFaultStage().set || pf_TestFaultDelayReaderMs() > 0L
        || !pf_TestFaultPairRaw().empty()
        || !pf_TestFaultResultsRaw().empty();
}
/** The first hook whose value does not parse, as `VARIABLE=value`; empty when all do. */
inline std::string pf_TestFaultMalformed()
{
    if (pf_TestFaultModel().set && !pf_TestFaultModel().valid) return "PF_TEST_FAULT_MODEL=" + pf_TestFaultModel().raw;
    if (pf_TestFaultPlan().set && !pf_TestFaultPlan().valid) return "PF_TEST_FAULT_PLAN=" + pf_TestFaultPlan().raw;
    if (pf_TestFaultConfirm().set && !pf_TestFaultConfirm().valid) return "PF_TEST_FAULT_CONFIRM=" + pf_TestFaultConfirm().raw;
    if (pf_TestFaultPrice().set && !pf_TestFaultPrice().valid) return "PF_TEST_FAULT_PRICE=" + pf_TestFaultPrice().raw;
    if (pf_TestFaultWarm().set && !pf_TestFaultWarm().valid) return "PF_TEST_FAULT_WARM=" + pf_TestFaultWarm().raw;
    if (pf_TestFaultMipPoint().set && !pf_TestFaultMipPoint().valid) return "PF_TEST_FAULT_MIP_POINT=" + pf_TestFaultMipPoint().raw;
    if (pf_TestFaultStage().set && !pf_TestFaultStage().valid) return "PF_TEST_FAULT_STAGE=" + pf_TestFaultStage().raw;
    return std::string();
}
/** The run's fault, as every record names it: `<kind>@<service>[,...]`, or `none`. */
inline std::string pf_TestFaultTag()
{
    std::string tag;
    const auto add = [&tag](const std::string& part) { tag += (tag.empty() ? "" : ",") + part; };
    if (pf_TestFaultModel().set) add(pf_TestFaultModel().raw + ((pf_TestFaultStaleShip() > 1UL) ? (":ship" + std::to_string(pf_TestFaultStaleShip())) : std::string())
                                     + ((pf_TestFaultStaleMoment() != "ship") ? (":after_" + pf_TestFaultStaleMoment()) : std::string()));
    if (pf_TestFaultPlan().set) add(pf_TestFaultPlan().raw);
    if (pf_TestFaultConfirm().set) add(pf_TestFaultConfirm().raw);
    if (pf_TestFaultPrice().set) add(pf_TestFaultPrice().raw);
    if (pf_TestFaultWarm().set) add("warm_" + pf_TestFaultWarm().raw);   // apart from the plan hook's corrupt@<S>
    if (pf_TestFaultMipPoint().set) add("mip_point_" + pf_TestFaultMipPoint().raw);
    if (pf_TestFaultDelayReaderMs() > 0L) add("delay_reader_ms=" + std::to_string(pf_TestFaultDelayReaderMs()) + "@app");
    if (!pf_TestFaultPairRaw().empty()) add("pair@" + pf_TestFaultPairRaw());
    if (!pf_TestFaultResultsRaw().empty()) add("results@" + pf_TestFaultResultsRaw());
    return tag.empty() ? std::string("none") : tag;
}

#endif  // PF_TEST_FAULT_H
