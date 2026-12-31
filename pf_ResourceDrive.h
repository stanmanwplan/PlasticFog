//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ResourceDrive -- the DDS-free half of the resource-directed service
// wiring: reading a module's boundary attributes, and resolving a model's own
// variable spellings through its Zimpl .tbl.
//
// WHY THIS IS NOT IN THE TWO SOLVER MANAGERS. Both managers are legacy
// ISO-8859 translation units that the encoding rule (R2) says may only be
// edited by byte-exact splice, and both are already thousands of lines long.
// Everything here is decidable without a constellation -- an attribute list in,
// a configuration out -- so putting it in its own ASCII unit is what lets it be
// unit-tested at all, and keeps the splices into the managers down to the parts
// that genuinely need DDS and service state.
//
// It deliberately knows nothing about pf_BendersMaster, OpenDDS or the
// solvers: it maps STRINGS to STRUCTS.

#ifndef PF_RESOURCE_DRIVE_H
#define PF_RESOURCE_DRIVE_H

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

/**
 * One resource-directed boundary, as a runtime module carries it.
 *
 * This is the projection of pf.boundary.<id>.* onto something the managers can
 * act on. A module may carry several -- a master with two resource children
 * carries two -- and the boundary id is kept because it is what a structured
 * log line has to name for a reader to find the boundary in the document.
 */
struct pf_ResourceBoundaryView
{
    std::string boundaryId;
    std::string binding;            // "benders"
    std::string couplingMode;       // "side_declaration" | "authoring_convention"
    std::string childNodeId;        // master side only
    std::string parentNodeId;       // child side only
    std::string epigraphSymbol;     // master side, empty when the model declares it

    /** The coupling, in the MASTER's vocabulary. */
    std::vector<std::string> masterNames;

    /** The same coupling, in the CHILD's vocabulary, index-aligned. */
    std::vector<std::string> childNames;

    std::vector<std::uint64_t> childServiceIds;   // master side only
    std::uint64_t childSubprobId = 0ULL;          // master side only
};

/** Attribute lists arrive from the modules in this shape. */
typedef std::vector<std::pair<std::string, std::string> > pf_AttributeList;

/**
 * True when ANY boundary on this module is resource_directed.
 *
 * This is the single predicate both services branch on, so that "is this a
 * resource run" cannot be answered one way in the RMP and another way in the
 * subproblem.
 */
bool pf_AttributesSayResourceDirected(const pf_AttributeList& attributes);

/**
 * Every resource_directed boundary the attributes describe, in boundary-id
 * order so that a child's index is stable across processes and restarts.
 *
 * Price boundaries are skipped entirely: a module that carries both (a mid
 * under a price parent with resource children, the factory shape) yields
 * only the resource ones here.
 */
std::vector<pf_ResourceBoundaryView> pf_ReadResourceBoundaries(
    const pf_AttributeList& attributes);

/**
 * full model name -> the spelling that model's MPS actually uses.
 *
 * Zimpl abbreviates a long variable name in the MPS it emits (PATH_LENGTHS$10058
 * becomes PATH_L@0) and records the pairing in the .tbl. Every cut this binding
 * installs is resolved BY NAME against the master's columns, and every
 * allocation is applied by name against the child's, so without this map a
 * coupling whose name happens to exceed the abbreviation threshold would
 * resolve to no column -- and the failure would look like a coupling
 * disagreement rather than like a naming one.
 *
 * Lines that are not variable records are ignored. A .tbl that cannot be parsed
 * yields an empty map rather than an error: the map is an ALIAS table, and a
 * model whose names are already short is correct with no aliases at all.
 */
std::map<std::string, std::string> pf_TblFullNameToMpsName(const std::string& tblContents);

/**
 * Splits a '|'-separated attribute value; empty input yields no entries.
 *
 * '|' AND NOT ',', because pf_GraphMap serializes the distributed graph as a
 * CSV: entries are split on ',' and each entry's two tokens on whitespace, so a
 * comma or a space inside a VALUE terminates the entry and the loader fails
 * mid-module rather than mis-reading one field.
 */
std::vector<std::string> pf_SplitAttributeList(const std::string& text);

/**
 * The base symbol of a Zimpl full name: everything before the first '$'.
 *
 * A declaration names a SYMBOL and the compiled model spells an indexed one
 * `SYM$idx$idx`, so every rule that relates a declared name to a compiled
 * column has to perform this reduction. It is spelled ONCE, here, because
 * pf_DeepCheck's coupling manifest decides `isCoupling` with it and
 * pf_UpwardInterfaceNames() below decides the upward reply set with it: two
 * spellings would let a manifest call a column coupling that the runtime does
 * not send.
 */
std::string pf_BaseSymbolOf(const std::string& fullName);

/**
 * The mid's UPWARD INTERFACE, by full name: every column of the compiled master
 * (as its .tbl lists them) whose base symbol is one of the symbols the builder
 * stamped as pf.upward_interface_symbols.
 *
 * WHY THE SET IS DECLARED AND NOT OBSERVED. A mid answers its parent
 * with a column over the parent's block, so the reply must be keyed on the set
 * of names that block HOLDS. A price mid gets that set structurally from
 * genBlockFile(); a resource-directed mid runs none, and keying its reply on
 * the names that ARRIVED loses the chosen column whenever its reduced cost is
 * zero (and loses everything in Phase I, where nothing arrives), while keying
 * it on the mid's own coupling names sends the names of its contract with its
 * CHILDREN -- names the parent has no column for at all, on which the parent's
 * mapping fails and the whole column is discarded.
 *
 * The declared set is neither: it is what the builder's interface-closure rule
 * validated at build time -- the symbols the parent's stub declares -- filtered
 * to the columns this master actually compiled. A symbol that compiled to no
 * column contributes nothing (a deeper mid's master half may declare a
 * grandparent's symbol that no row mentions, and Zimpl drops it); an absent
 * attribute yields an empty set, which the caller must treat as a refusal
 * rather than as an empty reply.
 */
std::set<std::string> pf_UpwardInterfaceNames(
    const pf_AttributeList& attributes,
    const std::string&      tblContents);

/**
 * The one refusal text for a price-over-resource mid whose inner recourse is
 * not pure feasibility (ruling D12).
 *
 * Spelled ONCE and shared by both levels that enforce the rule -- the document
 * check in pf_ProblemGraph_Builder and the authoritative compiled-model check
 * in the RMP solver manager -- so an operator cannot be told two different
 * stories about the same refusal depending on how far the definition got.
 *
 * It names the ROADMAP ITEM rather than merely declining, because the author of
 * such a document has not made a mistake: promoting a recourse cost into a
 * parent's pricing problem is a coherent thing to want, and the reason it is
 * refused is that nothing yet chooses the weight at which the mid's recourse
 * cost enters a column the parent is already paying for at its own prices.
 */
const char* pf_RecourseCostPromotionRefusalText();

/**
 * The DOCUMENT-LEVEL PROXY for the same rule: true when a model's objective
 * statement mentions the epigraph symbol.
 *
 * A PROXY, and the word is used in the sense pf_ProblemInput's integer-recourse
 * rule established. It reads the objective statement of a Zimpl model -- the
 * text from a `minimize`/`maximize` keyword to its terminating `;` -- and
 * answers whether epigraphSymbol appears in it as a whole token. That catches
 * the DECLARED case, which is the case an author writes on purpose, and it
 * catches nothing else: a model that reaches the epigraph through a set
 * expression, or an alias, passes here and is caught by the compiled-model
 * check at runtime, which is the authoritative one.
 *
 * Comments are stripped before the search so a `# pf_theta` note in the
 * objective cannot manufacture a refusal. An empty symbol yields false: there
 * is nothing to look for, not "nothing found".
 */
bool pf_ModelObjectiveMentionsEpigraph(
    const std::string& modelSource,
    const std::string& epigraphSymbol);

#endif // PF_RESOURCE_DRIVE_H
