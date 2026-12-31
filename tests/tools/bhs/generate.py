#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# generate.py -- THE LADDER'S GENERATOR.
#
# It manufactures schema-valid pf.problem_definition.v1 documents the fixtures
# never contained: decomposition trees of depth 2 through 6, with the
# coordination method and the solver engine of every node drawn from the
# system's OWN capability table, and with the expected answer -- an objective,
# a refusal code, or an envelope status -- computed rather than asserted.
#
# DETERMINISTIC. One integer seed reproduces the whole corpus byte for byte.
# The seed is written into every document's metadata and into COVERAGE.md.
#
# WHAT IT DOES NOT DO. It emits no shape it believes to be supported without
# saying WHY it believes so, and it emits no refusal expectation that is not
# read off a published table:
#
#   * supported/refused per (parent method, child method) comes from the
#     refusal inventory (tests/unit/pf_RefusalInventory_Tests.cpp's THE
#     INVENTORY, entries 1 and 12) and from pf_ProblemGraph_Builder.cpp's
#     resourceBoundaryIsExecutable() (DW-inside-Benders refused by design);
#   * supported/refused per (engine, role) comes from the schema's own role
#     table (pf_problem_input.schema.json $defs/solver) and from
#     docs/authoring/codes.md;
#   * the codes themselves come from docs/authoring/codes.md.
#
# THE RESULTING METHOD MATRIX, and it is the whole 2x2:
#
#            child DW              child Benders
#   parent DW    SUPPORTED             SUPPORTED (pure-feasibility recourse)
#   parent Ben   REFUSED (entry 1)     REFUSED (entry 12)
#
# So a Benders node can occur only at the LOWEST non-leaf level of a supported
# tree, or alone at depth 2. That is a fact about this build, not a choice of
# this generator, and it is what shapes the corpus.
#
# Usage:
#   tests/tools/bhs/generate.py [--seed N] [--out DIR] [--only ID]...

from __future__ import annotations

import argparse
import json
import os
import random
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import family                                                    # noqa: E402
import models                                                    # noqa: E402
from family import (MASTER_IDS, LEAF_SIBLING_ID, LEAF_A_ID, LEAF_B_ID,
                    LEAF_C_ID, OPTION_NAMES, master_id)          # noqa: E402

SCHEMA_VERSION = "pf.problem_definition.v1"

# The role default table, quoted from the schema's own $defs/solver description
# and from pf_ProblemInput.cpp's defaultSolverEngineFor().
ROLE_DEFAULT_ENGINE = {
    "priceMaster": "dip",
    "resourceMaster": "cbc",
    "priceSubproblem": "symphony",
    "resourceSubproblem": "clp",
}


# ===========================================================================
#  THE TREE
# ===========================================================================
class Tree(object):
    """One cascade instance, before it becomes a document."""

    def __init__(self, depth, bottom, p, wide_root=False, narrow_bottom=False,
                 boben_binary_root=False, boben_integer_mid=False,
                 staircase_root=False):
        self.depth = depth
        self.bottom = bottom              # "dw" | "benders" | "boben"
        self.p = p
        self.wide_root = wide_root
        # STAIRCASE ROOT: the depth >= 3 root's plain leaf offers
        # family.leaf_form_staircase() instead of two options, so the root's
        # relaxation needs more pricing rounds than an iteration cap can reach.
        # Only the iteration-limit configs set it.
        self.staircase_root = staircase_root
        # The two boben variants. The first is a legal composition (integrality
        # at the PARENT is never the problem, only at the certifying CHILD
        # master); the second is the twin that must stay refused forever.
        self.boben_binary_root = boben_binary_root
        self.boben_integer_mid = boben_integer_mid
        # NARROW BOTTOM: the deepest price mid has ONE leaf instead of two, so
        # that master has exactly ONE block. It exists to separate two things
        # that arrive together at depth 4 -- "a master with a single child
        # block" and "a mid pricing another MID" -- when the level-1 mid there
        # publishes an EMPTY reduced-cost vector. See the probe configs.
        self.narrow_bottom = narrow_bottom
        self.nodes = {}                   # nodeId -> dict
        self.boundaries = {}              # bId  -> dict
        self.models = {}                  # modelId -> (filename, text)
        self.data = {}                    # dataId -> (relpath, dist, text)
        self.build()

    # -- ids -------------------------------------------------------------
    def root_node(self):
        return "n0_root"

    def mid_node(self, level):
        return "n%d_mid" % level

    def leaf_sib(self):
        return "n1_leaf"

    def leaf_a(self):
        return "nb_leaf_a"

    def leaf_b(self):
        return "nb_leaf_b"

    def leaf_c(self):
        return "nb_leaf_c"

    # -- construction ----------------------------------------------------
    def build(self):
        if self.bottom == "boben":
            self.build_boben()
        elif self.depth == 2 and self.bottom == "benders":
            self.build_resource_root()
        elif self.depth == 2:
            self.build_flat_price()
        else:
            self.build_cascade()

    # ---- depth 2, price ------------------------------------------------
    def build_flat_price(self):
        p = self.p
        children = [
            (LEAF_A_ID, [("x1", p["a1"], p["use_a"][0]),
                         ("x2", p["a2"], p["use_a"][1]),
                         ("x3", p["a3"], p["use_a"][2])]),
            (LEAF_B_ID, [("y1", p["b1"], p["use_b"][0]),
                         ("y2", p["b2"], p["use_b"][1])]),
        ]
        if self.wide_root:
            children.append((LEAF_C_ID, [("z1", p["b1"] + 1, 1),
                                         ("z2", p["b2"] + 1, 0)]))
        self.flat_children = children

        self.models["root_master"] = ("Pf.zpl", None)      # text filled by caller
        self.models["tmpl_l0"] = ("L0_sub.zpl", None)
        self.data["lev0_subprobs"] = ("subprobs.data", "per_service_id",
                                      "".join("%d\n" % sid for (sid, _) in children))

        self.add_node(self.root_node(), 0, "master",
                      {"priceMaster": ("root_master", MASTER_IDS[0], [])})
        for i, (sid, _) in enumerate(children):
            nid = [self.leaf_a(), self.leaf_b(), self.leaf_c()][i]
            self.add_node(nid, 1, "subproblem",
                          {"priceSubproblem": ("tmpl_l0", sid, ["lev0_subprobs"])})
            self.add_boundary("b_root_to_%s" % nid, self.root_node(), nid,
                              "price_directed", "dantzig_wolfe", None)

    # ---- depth 2, resource ---------------------------------------------
    def build_resource_root(self):
        self.models["root_master"] = ("Pf.zpl", None)
        self.models["leaf_a_model"] = ("Leaf_A.zpl", None)
        self.models["leaf_b_model"] = ("Leaf_B.zpl", None)

        self.add_node(self.root_node(), 0, "master",
                      {"resourceMaster": ("root_master", MASTER_IDS[0], [])})
        self.add_node(self.leaf_a(), 1, "subproblem",
                      {"resourceSubproblem": ("leaf_a_model", LEAF_A_ID, [])})
        self.add_node(self.leaf_b(), 1, "subproblem",
                      {"resourceSubproblem": ("leaf_b_model", LEAF_B_ID, [])})

        self.add_boundary("b_root_to_a", self.root_node(), self.leaf_a(),
                          "resource_directed", "benders",
                          [("slot_1", "y1", "g1", self.root_node(), "binary"),
                           ("slot_2", "y2", "g2", self.root_node(), "binary"),
                           ("epigraph", "pf_theta", "pf_theta", self.root_node(),
                            "continuous")])
        self.add_boundary("b_root_to_b", self.root_node(), self.leaf_b(),
                          "resource_directed", "benders",
                          [("slot_1", "z1", "g1", self.root_node(), "binary"),
                           ("slot_2", "z2", "g2", self.root_node(), "binary")])

    # ---- depth 3, BENDERS OVER BENDERS -----------------------------------
    def build_boben(self):
        """A resource ROOT over a resource MID over two continuous leaves.

        THE MID CARRIES ONE MODEL UNDER TWO ROLES, and that is the shape rather
        than an economy. Its `resourceSubproblem` half is the face its PARENT
        pins g1 on; its `resourceMaster` half is the face that allocates g1
        and g2 to the leaves. They are the same columns of the same model --
        unlike a mid under a PRICE parent, whose upward face is the parent's
        generated stub and is genuinely a different file.

        This differs from `_make_benders_over()`, which turns the price
        cascade's boundary resource-directed and leaves the MODELS describing a
        price problem: that fixture is topology-only by construction and
        cannot be solved as the document describes it. This
        one is coherent, and family.oracle_boben() is its monolith optimum.
        """
        self.models["root_master"] = ("Pf.zpl", None)
        self.models["mid_master"] = ("B1_master.zpl", None)
        self.models["leaf_a_model"] = ("Leaf_A.zpl", None)
        self.models["leaf_b_model"] = ("Leaf_B.zpl", None)

        own = master_id(1)
        self.add_node(self.root_node(), 0, "master",
                      {"resourceMaster": ("root_master", MASTER_IDS[0], [])})
        self.add_node(self.mid_node(1), 1, "mid", {
            "resourceSubproblem": ("mid_master", own, []),
            "resourceMaster": ("mid_master", own, []),
        })
        self.add_node(self.leaf_a(), 2, "subproblem",
                      {"resourceSubproblem": ("leaf_a_model", LEAF_A_ID, [])})
        self.add_node(self.leaf_b(), 2, "subproblem",
                      {"resourceSubproblem": ("leaf_b_model", LEAF_B_ID, [])})

        # THE UPWARD BOUNDARY. The valueType of the allocation column is what
        # the family is named for: a CONTINUOUS linking column is the case that
        # can be certified. The twin is refused for the MID'S OWN MODEL and not
        # for this declaration, which is why the declaration does not change
        # between the buildable case and the twin.
        link_kind = "binary" if self.boben_binary_root else "continuous"
        self.add_boundary("b_root_to_mid", self.root_node(), self.mid_node(1),
                          "resource_directed", "benders",
                          [("capacity_1", "g1", "g1", self.root_node(), link_kind),
                           ("epigraph", "pf_theta", "pf_theta", self.root_node(),
                            "continuous")])

        self.add_boundary("b_mid_to_a", self.mid_node(1), self.leaf_a(),
                          "resource_directed", "benders",
                          [("capacity_1", "g1", "g1", self.mid_node(1), "continuous"),
                           ("epigraph", "pf_theta", "pf_theta", self.mid_node(1),
                            "continuous")])
        self.add_boundary("b_mid_to_b", self.mid_node(1), self.leaf_b(),
                          "resource_directed", "benders",
                          [("capacity_2", "g2", "g2", self.mid_node(1), "continuous")])

    # ---- depth >= 3 ------------------------------------------------------
    def build_cascade(self):
        D = self.depth
        p = self.p
        deepest = D - 2                    # the lowest NON-leaf level

        # --- root ---------------------------------------------------------
        self.models["root_master"] = ("Pf.zpl", None)
        self.models["tmpl_l0"] = ("L0_sub.zpl", None)
        sibling = (family.leaf_form_staircase() if self.staircase_root
                   else [("y1", p["b1"], p["use_b"][0]),
                         ("y2", p["b2"], p["use_b"][1])])
        self.flat_children = [
            (master_id(1), [("x1", p["a1"], p["use_a"][0]),
                            ("x2", p["a2"], p["use_a"][1]),
                            ("x3", p["a3"], p["use_a"][2])]),
            (LEAF_SIBLING_ID, sibling),
        ]
        self.data["lev0_subprobs"] = ("subprobs.data", "per_service_id",
                                      "%d\n%d\n" % (master_id(1), LEAF_SIBLING_ID))
        self.add_node(self.root_node(), 0, "master",
                      {"priceMaster": ("root_master", MASTER_IDS[0], [])})
        self.add_node(self.leaf_sib(), 1, "subproblem",
                      {"priceSubproblem": ("tmpl_l0", LEAF_SIBLING_ID,
                                           ["lev0_subprobs"])})
        self.add_boundary("b_root_to_leaf", self.root_node(), self.leaf_sib(),
                          "price_directed", "dantzig_wolfe", None)

        # --- the chain of mids --------------------------------------------
        for k in range(1, deepest + 1):
            own = master_id(k)
            parent_level = k - 1
            up_refs = (["lev0_subprobs"] if parent_level == 0
                       else ["lev%d_subprobs" % parent_level,
                             "lev%d_ids" % parent_level])
            up_tmpl = "tmpl_l%d" % parent_level

            is_bottom = (k == deepest)
            if is_bottom and self.bottom == "benders":
                self.models["master_l%d" % k] = ("B%d_master.zpl" % k, None)
                self.add_node(self.mid_node(k), k, "mid", {
                    "priceSubproblem": (up_tmpl, own, up_refs),
                    "resourceMaster": ("master_l%d" % k, own, []),
                })
                self.add_boundary("b_l%d_to_mid" % parent_level,
                                  self.parent_of(k), self.mid_node(k),
                                  "price_directed", "dantzig_wolfe", None)
                # the two resource leaves
                self.models["leaf_a_model"] = ("Leaf_A.zpl", None)
                self.models["leaf_b_model"] = ("Leaf_B.zpl", None)
                self.add_node(self.leaf_a(), k + 1, "subproblem",
                              {"resourceSubproblem": ("leaf_a_model", LEAF_A_ID, [])})
                self.add_node(self.leaf_b(), k + 1, "subproblem",
                              {"resourceSubproblem": ("leaf_b_model", LEAF_B_ID, [])})
                self.add_boundary("b_mid_to_a", self.mid_node(k), self.leaf_a(),
                                  "resource_directed", "benders",
                                  [("capacity_1", "g1", "g1", self.mid_node(k),
                                    "binary"),
                                   ("epigraph", "pf_theta", "pf_theta",
                                    self.mid_node(k), "continuous")])
                self.add_boundary("b_mid_to_b", self.mid_node(k), self.leaf_b(),
                                  "resource_directed", "benders",
                                  [("capacity_2", "g2", "g2", self.mid_node(k),
                                    "binary")])
                continue

            # a PRICE master mid
            self.models["master_l%d" % k] = ("L%d_master.zpl" % k, None)
            self.models["tmpl_l%d" % k] = ("L%d_sub.zpl" % k, None)
            self.add_node(self.mid_node(k), k, "mid", {
                "priceSubproblem": (up_tmpl, own, up_refs),
                "priceMaster": ("master_l%d" % k, own, []),
            })
            self.add_boundary("b_l%d_to_mid" % parent_level,
                              self.parent_of(k), self.mid_node(k),
                              "price_directed", "dantzig_wolfe", None)

            if is_bottom:
                kids = [LEAF_A_ID] if self.narrow_bottom else [LEAF_A_ID, LEAF_B_ID]
            else:
                kids = [master_id(k + 1)]
            self.data["lev%d_subprobs" % k] = (
                "l%d/subprobs.data" % k, "all_nodes",
                "".join("%d\n" % s for s in kids))
            self.data["lev%d_ids" % k] = (
                "l%d_ids.data" % k, "per_service_id",
                "".join("%d\n" % s for s in kids))

            if is_bottom:
                self.add_node(self.leaf_a(), k + 1, "subproblem",
                              {"priceSubproblem": ("tmpl_l%d" % k, LEAF_A_ID,
                                                   ["lev%d_subprobs" % k,
                                                    "lev%d_ids" % k])})
                self.add_boundary("b_mid_to_a", self.mid_node(k), self.leaf_a(),
                                  "price_directed", "dantzig_wolfe", None)
                if not self.narrow_bottom:
                    self.add_node(self.leaf_b(), k + 1, "subproblem",
                                  {"priceSubproblem": ("tmpl_l%d" % k, LEAF_B_ID,
                                                       ["lev%d_subprobs" % k,
                                                        "lev%d_ids" % k])})
                    self.add_boundary("b_mid_to_b", self.mid_node(k),
                                      self.leaf_b(), "price_directed",
                                      "dantzig_wolfe", None)

    def parent_of(self, level):
        return self.root_node() if level == 1 else self.mid_node(level - 1)

    # -- helpers ---------------------------------------------------------
    def add_node(self, nid, level, role, services):
        svc = {}
        for role_name, (model_ref, sid, refs) in services.items():
            svc[role_name] = {
                "modelRef": model_ref,
                "placement": {"explicit": {"serviceIds": [sid]}},
                "dataRefs": list(refs),
                "metadata": {},
            }
        self.nodes[nid] = {"role": role, "level": level, "services": svc,
                           "metadata": {}}

    # NO CONFIG CARRIES `onMissingSubproblem` UNLESS THE KEY IS ITS SUBJECT.
    # Nothing in the build reads it at runtime (measured): the policy
    # comes from PF_SUBPROB_POLICY_<serviceId>, then PF_MISSING_SUBPROB_POLICY,
    # then the resource-child default, and the codec warns
    # `boundary.option_not_applied` wherever a document sets it. A corpus that
    # set it on every resource boundary would be 26 fixtures teaching a policy the
    # product does not read. The ONE config that still sets it is
    # `d2-ref-substitute-on-resource`, whose mutate writes "substitute"
    # because the REFUSAL IT DRAWS IS THE FIXTURE.
    def add_boundary(self, bid, parent, child, paradigm, binding, decls,
                     options=None):
        coupling = ({"mode": "authoring_convention", "declarations": []}
                    if decls is None else
                    {"mode": "side_declaration",
                     "declarations": [
                         {"couplingKey": k, "kind": "variable",
                          "parentSymbol": ps, "childSymbol": cs,
                          "ownerNodeId": own, "valueType": vt, "metadata": {}}
                         for (k, ps, cs, own, vt) in decls]})
        self.boundaries[bid] = {
            "parentNodeId": parent, "childNodeId": child,
            "paradigm": paradigm, "binding": binding,
            "coupling": coupling, "options": (options or {}), "metadata": {},
        }


# ===========================================================================
#  MODEL TEXTS FOR A TREE
# ===========================================================================
def emit_models(cfg, tree):
    cid = cfg["id"]
    p = tree.p
    D = tree.depth
    out = {}

    if tree.bottom == "boben":
        b = family.BOBEN
        out["Pf.zpl"] = models.boben_root_master(cid, b, tree.boben_binary_root)
        out["B1_master.zpl"] = models.boben_mid_master(
            cid, master_id(1), b, tree.boben_integer_mid)
        out["Leaf_A.zpl"] = models.boben_leaf(cid, "a", b)
        out["Leaf_B.zpl"] = models.boben_leaf(cid, "b", b)
        return out

    if D == 2 and tree.bottom == "benders":
        out["Pf.zpl"] = models.resource_root_master(
            cid, p, unbounded=(cfg.get("defect") == "unbounded"))
        out["Leaf_A.zpl"] = models.resource_root_leaf(cid, "a", p)
        out["Leaf_B.zpl"] = models.resource_root_leaf(cid, "b", p)
        return out

    # The contradictory template belongs to the DEEPEST level,
    # the per-child template of the level whose children are the leaves --
    # L0 at depth 2, L{D-2} below. Gating it on D == 2 would leave every deeper
    # `infeasible_leaf` document feasible.
    infeasible_level = (D - 2) if cfg.get("defect") == "infeasible_leaf" else -1

    out["Pf.zpl"] = models.root_price_master(cid, p, tree.flat_children)
    if infeasible_level == 0:
        out["L0_sub.zpl"] = models.infeasible_template(
            cid, 0, "subprob_ids", "choices", "P0")
    else:
        out["L0_sub.zpl"] = models.price_template(
            cid, 0, "subprob_ids", "choices", "P0")

    if D == 2:
        return out

    deepest = D - 2
    for k in range(1, deepest + 1):
        own = master_id(k)
        is_bottom = (k == deepest)
        # The ancestor interface symbols this level's master half must also
        # declare: P0 .. P{k-2}, each over the option set its own owner
        # declares it over. See models.ancestor_block().
        ancestors = [("P%d" % j, master_id(j + 1)) for j in range(0, k - 1)]

        if is_bottom and tree.bottom == "benders":
            out["B%d_master.zpl" % k] = models.resource_mid_master(
                cid, k, own, p,
                epigraph_costed=(cfg.get("defect") == "recourse_cost"),
                ancestors=ancestors)
            out["Leaf_A.zpl"] = models.resource_leaf(cid, "a", p)
            out["Leaf_B.zpl"] = models.resource_leaf(cid, "b", p)
            continue

        if is_bottom and tree.narrow_bottom:
            # ONE leaf. The coupling row forbids p1 outright (use 1, capacity
            # 0), so x1 is unreachable for the same reason and the oracle is
            # unchanged; what differs is that this master has ONE block.
            child_choices = [(LEAF_A_ID, "p1"), (LEAF_A_ID, "p2")]
            realize = [(own, "x1", LEAF_A_ID, "p1"),
                       (own, "x2", LEAF_A_ID, "p2"),
                       (own, "x3", LEAF_A_ID, "p2")]
            # the deliberate native cost sits on p2, which every deliverable mode uses (models.py, the deep master)
            costs = [(LEAF_A_ID, "p1", 0), (LEAF_A_ID, "p2", p["native_deep"])]
            uses = [(LEAF_A_ID, "p1", 1), (LEAF_A_ID, "p2", 0)]
            cap = 0
        elif is_bottom:
            child_choices = [(LEAF_A_ID, "p1"), (LEAF_A_ID, "p2"),
                             (LEAF_B_ID, "q1"), (LEAF_B_ID, "q2")]
            realize = [(own, "x1", LEAF_A_ID, "p1"), (own, "x1", LEAF_B_ID, "q1"),
                       (own, "x2", LEAF_A_ID, "p2"), (own, "x2", LEAF_B_ID, "q1"),
                       (own, "x3", LEAF_A_ID, "p2"), (own, "x3", LEAF_B_ID, "q2")]
            # the deliberate native cost sits on p2, which every deliverable mode uses (models.py, the deep master)
            costs = [(LEAF_A_ID, "p1", 0), (LEAF_A_ID, "p2", p["native_deep"]),
                     (LEAF_B_ID, "q1", 0), (LEAF_B_ID, "q2", 0)]
            uses = [(LEAF_A_ID, "p1", 1), (LEAF_A_ID, "p2", 0),
                    (LEAF_B_ID, "q1", 1), (LEAF_B_ID, "q2", 0)]
            cap = 1
        else:
            kid = master_id(k + 1)
            child_choices = [(kid, o) for o in OPTION_NAMES]
            realize = [(own, o, kid, o) for o in OPTION_NAMES]
            costs = [(kid, "x1", 0), (kid, "x2", p["native_mid"]), (kid, "x3", 0)]
            uses = [(kid, o, 1) for o in OPTION_NAMES]
            cap = 1

        out["L%d_master.zpl" % k] = models.price_mid_master(
            cid, k, own, OPTION_NAMES, child_choices, realize, costs, uses,
            cap, is_bottom, ancestors=ancestors)
        template = (models.infeasible_template if k == infeasible_level
                    else models.price_template)
        out["L%d_sub.zpl" % k] = template(
            cid, k, "lv%d_ids" % k, "lv%d_ch" % k, "P%d" % k)
    return out


# ===========================================================================
#  THE DOCUMENT
# ===========================================================================
def build_document(cfg, tree, seed):
    resources_models = {}
    for mid, (fname, _) in tree.models.items():
        resources_models[mid] = {
            "language": "zimpl",
            "source": {"file": fname},
            "metadata": {},
        }
    resources_data = {}
    for did, (rel, dist, _) in tree.data.items():
        resources_data[did] = {
            "format": "zimpl_data",
            "distribution": dist,
            "source": {"file": rel},
            "metadata": {},
        }

    doc = {
        "schemaVersion": SCHEMA_VERSION,
        "problem": {
            "id": cfg["id"].replace("-", "_"),
            "version": "1.0.0",
            "revision": 0,
            "description": cfg["covers"],
            "metadata": {
                "generator": "tests/tools/bhs/generate.py",
                "generatorSeed": str(seed),
                "bhsConfigId": cfg["id"],
                "bhsDepth": str(tree.depth),
                "bhsBottom": tree.bottom,
                "bhsKind": cfg.get("doc_kind", cfg["kind"]),
            },
        },
        "resources": {"models": resources_models, "data": resources_data},
        "topology": {
            "rootNodeId": tree.root_node(),
            "nodes": tree.nodes,
            "boundaries": tree.boundaries,
        },
        "execution": {
            "maxIterations": cfg.get("maxIterations", 0),
            "timeLimitSeconds": 0.0,
            "convergenceTolerance": 1e-06,
            "innerSolvePolicy": "converged",
            "results": {
                "return": "overall",
                "output": "results.json",
                "waitSeconds": 900,
                "variableFilter": [],
                "interimProgress": False,
                "returnScopes": cfg.get("returnScopes", ["overall"]),
            },
            "metadata": {},
        },
    }
    apply_engines(doc, cfg)
    if cfg.get("mutate"):
        cfg["mutate"](doc, tree)
    if cfg.get("placement") == "spawn":
        to_spawn(doc)
    if cfg.get("local_leaves"):
        to_local(doc, tree, cfg["local_leaves"])
    return doc


def apply_engines(doc, cfg):
    """Write `solver` on every service the config names an engine for.

    `engines` maps a role to an engine, optionally qualified by level:
    "priceSubproblem" or "priceSubproblem@2". A role default is left ABSENT --
    the codec materializes it, so an omitted solver and a stated role default
    are the same document.
    """
    eng = cfg.get("engines") or {}
    for nid, node in doc["topology"]["nodes"].items():
        lvl = node["level"]
        for role, svc in node["services"].items():
            pick = eng.get("%s@%d" % (role, lvl), eng.get(role))
            if pick is None:
                continue
            svc["solver"] = {"kind": cfg.get("kind_gpu_on") == role and "gpu" or "cpu",
                             "engine": pick, "options": {}}


def to_spawn(doc):
    for node in doc["topology"]["nodes"].values():
        for svc in node["services"].values():
            svc["placement"] = {"spawn": {"count": 1, "options": {}}}


def to_local(doc, tree, which):
    """Re-place the named LEAVES with placement.local.

    A local block is priced IN THE PARENT'S PROCESS: its staged unit rides to
    the parent's RMP_MODULE on pf.local.* and is compiled and solved there,
    inside the window the round would otherwise spend waiting for a remote
    reply.  The document changes in ONE place -- the child's placement -- which
    is exactly the property the corpus is being asked to hold on to: the models,
    the data, the boundaries and the oracle are the remote config's.

    THE BLOCK ID IS THE SERVICE ID THE LEAF ALREADY HAD.  A block id and a
    service id are one namespace (pf_ProblemInput.cpp's uniqueness rule), and
    the master's subprobs.data already lists that number, so reusing it is what
    keeps the master's compile identical to the all-remote twin's.

    NOT A `placement` VALUE OF ITS OWN for the whole document, deliberately:
    the shape worth covering is the MIXED one -- one local child and one remote
    child under the same master -- because that is the case that can go wrong
    quietly, and an all-local document would exercise no coexistence at all.
    """
    sel = {"a": tree.leaf_a(), "b": tree.leaf_b(), "c": tree.leaf_c(),
           "sib": tree.leaf_sib()}
    for key in which:
        nid = sel[key]
        node = doc["topology"]["nodes"][nid]
        for role, svc in node["services"].items():
            sids = (svc.get("placement") or {}).get("explicit", {}) \
                       .get("serviceIds") or []
            if not sids:
                raise SystemExit("to_local: %s/%s has no explicit id to reuse"
                                 % (nid, role))
            svc["placement"] = {"local": {"blockId": sids[0]}}


def effective_engines(doc):
    """The engine@role@level triples the reviewer derives, role defaults applied."""
    out = set()
    for nid, node in doc["topology"]["nodes"].items():
        lvl = node["level"]
        for role, svc in node["services"].items():
            e = ((svc.get("solver") or {}).get("engine")
                 or ROLE_DEFAULT_ENGINE.get(role, "dip"))
            out.add("%s@%s@%d" % (e, role, lvl))
    return sorted(out)


# ===========================================================================
#  THE ORACLE FOR ONE CONFIG
# ===========================================================================
def expected_for(cfg, tree):
    p = tree.p
    if cfg["kind"] == "refuse":
        return {
            "kind": "refuse",
            "gate": cfg["refuse_gate"],           # "codec" | "reviewer" | "note"
            "code": cfg.get("refuse_code"),
            "noteFragment": cfg.get("note_fragment"),
            "source": cfg["refuse_source"],
        }
    if cfg["kind"] == "probe":
        # A PROBE has no oracle. It measures whether the RECIPE -- pf_App's own
        # placement resolution, and the --deep gate the monolith oracle needs --
        # can express this document at all. Both refusals are already recorded
        # in the tree: tests/e2e/run_workbench.sh's WHY THE CAMPAIGN LANES DO
        # NOT SPAWN ("this build stages exactly ONE RMP directory, so a NESTED
        # topology cannot be spawned at all") and
        # tests/tools/monolith_oracle.sh's WHAT IS ABSENT ("--monolith requires
        # --deep, and --deep refuses an unresolved placement"). The probe
        # measures them rather than citing them.
        return {"kind": "probe",
                "why": "does this build's submission path accept a spawn "
                       "placement at this depth, and can the oracle reach it?"}
    if cfg["kind"] == "state":
        exp = {"kind": "state", "status": cfg["expect_status"],
               "why": cfg["state_why"]}
        # the application's exit and a fragment one of the envelope's
        # diagnostics carries, where the status alone does not say the case
        if cfg.get("expect_exit") is not None:
            exp["exit"] = cfg["expect_exit"]
        if cfg.get("expect_note"):
            exp["noteFragment"] = cfg["expect_note"]
        return exp

    # THE B-OVER-B FAMILY'S OWN ORACLE.
    #
    # These three configs are the only ones in the corpus whose coefficients
    # are CONSTANT rather than seeded (see family.py's BOBEN header), because the
    # certificate's unit proof and the fixture oracle must stand on the SAME
    # numbers. The generic price-tree oracle below describes a different
    # problem entirely and would silently produce a number for a shape it does
    # not model, so the family answers for itself.
    if tree.bottom == "boben":
        val, at = family.oracle_boben(tree.boben_binary_root,
                                      tree.boben_integer_mid)
        if tree.boben_binary_root or tree.boben_integer_mid:
            # g1 in {0, 1} (a binary root, or an integer mid whose x2 + x3 = g1): g1 = 0 is unserveable, so the
            # optimum is the endpoint g1 = 1, where z_mid has no kink
            detail = ("the three-level instance with g1 integral: z_mid(y) = y + "
                      "max(0,2-3y) + max(0,1-2y) on [1/3,1] and g1 in {0, 1}; g1 = 0 is "
                      "unserveable, so the optimum is %s at the endpoint g1 = %s. Its LP "
                      "relaxation is 2.5 at g1 = 1/2: a root that took the relaxation's "
                      "multipliers as the mid's answer would report that 2.5."
                      % (val, at["g1"]))
        else:
            detail = ("the three-level continuous instance: z_mid(y) = y + "
                      "max(0,2-3y) + max(0,1-2y) on [1/3,1], and the root solves "
                      "min 3y + z_mid(y). The optimum is %s at g1 = %s -- reached "
                      "only if the mid's CERTIFICATE carries its whole subtree's "
                      "value function up to the root, so a root that saw only the "
                      "mid's own model, or that took a constant cut, would not "
                      "find it: the optimum sits at a KINK of z_mid (1/2), strictly "
                      "inside its domain [1/3, 1]."
                      % (val, at["g1"]))
        return {"kind": "solve", "objective": float(val), "tolerance": 0.005,
                "status": "optimal", "assignment": at, "why": detail}

    if tree.depth == 2 and tree.bottom == "benders":
        val, at = family.oracle_resource_root(p)
        detail = ("the resource ROOT pays for its recourse: master costs plus the "
                  "two leaves' recourse at the optimal allocation %s" % (at,))
    else:
        val, at = family.oracle_price_tree(p, tree.depth, tree.bottom,
                                            getattr(tree, "flat_children", None))
        if tree.depth == 2:
            detail = ("flat price: one option per leaf under the shared row; "
                      "optimum at %s" % (at,))
        else:
            reach = (family.reachable_options_benders_bottom(p)
                     if tree.bottom == "benders"
                     else family.reachable_options_dw_bottom())
            naive = p["a1"] + p["b2"]
            detail = ("the bottom leaves the reachable set %s, so the root's cheap "
                      "option x1 is unavailable and the optimum is %s at %s. A "
                      "composition that lost the deep subtree would report %s."
                      % (reach, val, at, naive))
    return {"kind": "solve", "objective": float(val), "tolerance": 0.005,
            "status": "optimal", "assignment": at, "why": detail}


# ===========================================================================
#  THE CORPUS
# ===========================================================================
def make_configs(seed, cuopt_ok):
    rng = random.Random(seed)
    cfgs = []

    def add(**kw):
        kw.setdefault("kind", "solve")
        kw.setdefault("placement", "explicit")
        kw.setdefault("engines", {})
        cfgs.append(kw)

    # ---------------------------------------------------------------- D2 --
    # (1) every engine at a price LEAF, each run rather than assumed.
    #
    #     clp is REFUSED here, at the reviewer: clp has no MIP solve and every
    #     leaf template is integral, so each pricing request would fail with
    #     "Engine 'clp' does not solve a MIP." and the campaign would answer
    #     4.0 by SUBSTITUTION (dip_cbc_fallback, pricing mixed) -- a wrong
    #     configuration answered by degradation (measured). The refusal is the
    #     reviewer's verdict on the same definition, so `doc_kind` keeps the
    #     definition's bhsKind metadata byte-identical to the one the ladder
    #     recorded.
    for eng in ["symphony", "highs", "clp", "cbc"]:
        extra = {}
        if eng == "clp":
            extra = dict(
                kind="refuse", refuse_gate="reviewer", doc_kind="solve",
                refuse_code="solver.engine_mip_capability_required",
                refuse_source="pf_DeepCheck.cpp checkPriceLeafEngineCapability; "
                              "docs/authoring/codes.md solver.*")
        add(id="d2-dw-leaf-%s" % eng, depth=2, bottom="dw",
            engines={"priceSubproblem": eng},
            covers="depth2 | price_directed:dantzig_wolfe | %s@priceSubproblem@1 "
                   "| explicit" % eng, **extra)
    add(id="d2-dw-wide", depth=2, bottom="dw", wide_root=True,
        engines={"priceSubproblem": "symphony"},
        covers="depth2 | price_directed:dantzig_wolfe over THREE leaves | "
               "symphony@priceSubproblem@1 | explicit")

    # (1b) THE MIXED PLACEMENT. One leaf priced IN THE MASTER'S
    #      PROCESS through placement.local, its sibling priced REMOTELY on its
    #      own service, under the same DW master and over the same models, data
    #      and oracle as the all-remote configs above.
    #
    #      The mixed shape and not an all-local one: an all-local document
    #      proves the mark and nothing about COEXISTENCE, and coexistence is
    #      where a local block can go wrong quietly -- the master's compile, its
    #      subprobs.data and its block plan must come out identical to the
    #      all-remote twin's while one of its children no longer has a service.
    #
    #      highs at BOTH leaves, stated rather than defaulted, so the local and
    #      the remote block are priced by the SAME engine and a difference
    #      between them cannot be an engine's tie-breaking. It is also the only
    #      engine a local binding defaults to; symphony is refused at a local
    #      binding (placement.local_engine_unsupported) and cbc/clp are
    #      admitted but integrality-restricted, so highs is the one engine that
    #      can stand on both sides of this comparison.
    #
    #      added_after_record: see the draw loop at the end of this function.
    add(id="d2-dw-mixed-local", depth=2, bottom="dw",
        placement="mixed_local", local_leaves=["a"], added_after_record=True,
        engines={"priceSubproblem": "highs"},
        covers="depth2 | price_directed:dantzig_wolfe | highs@priceSubproblem@1 "
               "| MIXED placement: leaf A LOCAL (placement.local, priced in the "
               "master's process), leaf B REMOTE (placement.explicit)")
    if cuopt_ok:
        add(id="d2-dw-leaf-cuopt", depth=2, bottom="dw",
            engines={"priceSubproblem": "cuopt"},
            covers="depth2 | price_directed:dantzig_wolfe | cuopt@priceSubproblem@1 "
                   "| explicit (cuOpt probe passed)")

    # (2) the resource root, over the engine pairs the role table allows.
    for me, se in [("cbc", "clp"), ("highs", "highs"), ("cbc", "highs"),
                   ("clp", "clp"), ("highs", "clp")]:
        add(id="d2-ben-%s-%s" % (me, se), depth=2, bottom="benders",
            engines={"resourceMaster": me, "resourceSubproblem": se},
            covers="depth2 | resource_directed:benders | %s@resourceMaster@0, "
                   "%s@resourceSubproblem@1 | explicit" % (me, se),
            **({"dist_is": "the cost of the published plan at its columns' bounds -- the executed plan's cost at "
                           "the snapped allocation, the master's part and the children's part both"}
               if (me, se) == ("clp", "clp") else {}))

    # (5) the solve-state variants at depth 2.
    add(id="d2-state-infeasible", depth=2, bottom="dw", kind="state",
        defect="infeasible_leaf", expect_status="infeasible",
        engines={"priceSubproblem": "symphony"},
        state_why="every child's own compiled model carries two contradictory "
                  "per-child rows, so each leaf is INFEASIBLE and the envelope "
                  "must say so rather than report an objective",
        covers="depth2 | STATE infeasible | status propagation from a leaf")
    # The resource path ends `unknown` (exit 7) when its cut master is unbounded
    # before its cuts bound it: an unbounded relaxation proves nothing about the
    # problem (pf_ResourceEndStatus, pf_ResourceRules.h). So the release does not
    # tell an unbounded resource-directed model from a bounded one whose first cut
    # master is unbounded, and this config holds the `unknown` and its note.
    add(id="d2-state-unbounded", depth=2, bottom="benders", kind="state",
        defect="unbounded", expect_status="unknown", expect_exit=7,
        expect_note="the cut master was unbounded before its cuts bounded it",
        engines={"resourceMaster": "clp", "resourceSubproblem": "clp"},
        state_why="the resource master carries a free continuous column with a "
                  "negative objective coefficient and no upper bound, so its first "
                  "cut master is unbounded; the resource path ends `unknown`, exit "
                  "7, with the note that the cut master was unbounded before its "
                  "cuts bounded it -- the release does not tell an unbounded "
                  "resource-directed model from this case",
        covers="depth2 | STATE unknown | resource master with a ray: the first "
               "cut master is unbounded, and the release does not tell an "
               "unbounded resource-directed model from this case")
    add(id="d2-state-iterlimit", depth=2, bottom="dw", kind="state",
        maxIterations=1, expect_status="iteration_limit",
        engines={"priceSubproblem": "symphony"},
        keys={"pf.oracle.placement": "mids"},
        state_why="execution.maxIterations = 1 on a document that needs more "
                  "pricing rounds than that, so the campaign must stop and the "
                  "envelope must say `iteration_limit`. With nothing set "
                  "(pf.oracle.placement=all) the root closes at its round zero "
                  "on the fused MIP's certificate, before its first pricing "
                  "round, and the answer is `optimal` (`proven`); "
                  "pf.oracle.placement=mids leaves the root unplaced, so it "
                  "prices and the limit of rounds is met",
        nothing_set="the root closes at its round zero and the answer is "
                    "`optimal` 4.0, `proven`",
        readme_note="rounds: " + ROUNDS_RULE + "; measured here, 2 rounds "
                    "against the cap of 1",
        covers="depth2 | STATE iteration_limit | execution.maxIterations = 1, "
               "pf.oracle.placement=mids (with nothing set, "
               "pf.oracle.placement=all, the root closes at its round zero, "
               "before its first pricing round, and the answer is `optimal` "
               "4.0, `proven`)")

    # (2) the REFUSED (engine, role) pairs and the document-level refusals.
    add(id="d2-ref-engrole-cbc-at-pricemaster", depth=2, bottom="dw",
        kind="refuse", refuse_gate="codec",
        refuse_code="solver.engine_role_incompatible",
        refuse_source="pf_problem_input.schema.json $defs/solver: 'dip only on "
                      "priceMaster'; docs/authoring/codes.md solver.*",
        engines={"priceMaster": "cbc"},
        covers="depth2 | REFUSED (engine,role) | cbc@priceMaster")
    add(id="d2-ref-engrole-symphony-at-resmaster", depth=2, bottom="benders",
        kind="refuse", refuse_gate="codec",
        refuse_code="solver.engine_role_incompatible",
        refuse_source="pf_problem_input.schema.json $defs/solver: 'cbc or clp on "
                      "resourceMaster'",
        engines={"resourceMaster": "symphony"},
        covers="depth2 | REFUSED (engine,role) | symphony@resourceMaster")
    add(id="d2-ref-engrole-dip-at-pricesub", depth=2, bottom="dw",
        kind="refuse", refuse_gate="codec",
        refuse_code="solver.engine_role_incompatible",
        refuse_source="pf_problem_input.schema.json $defs/solver: 'symphony, clp, "
                      "or cbc on priceSubproblem'",
        engines={"priceSubproblem": "dip"},
        covers="depth2 | REFUSED (engine,role) | dip@priceSubproblem")
    add(id="d2-ref-integer-recourse-cbc", depth=2, bottom="benders",
        kind="refuse", refuse_gate="codec",
        refuse_code="problem.integer_resource_recourse",
        refuse_source="docs/authoring/codes.md problem.*: 'cbc, symphony and dip "
                      "are refused here; clp and highs are not'; refusal "
                      "inventory entry 4",
        engines={"resourceMaster": "cbc", "resourceSubproblem": "cbc"},
        covers="depth2 | REFUSED (engine,role) | cbc@resourceSubproblem")
    # THE ONE CONFIG THAT KEEPS `onMissingSubproblem`. The key is its SUBJECT:
    # "substitute" on a resource child is what draws
    # boundary.substitute_invalid_for_resource at the codec, and that code is
    # this config's expected verdict. Dropping the key would delete the
    # fixture. Every other config drops it.
    add(id="d2-ref-substitute-on-resource", depth=2, bottom="benders",
        kind="refuse", refuse_gate="codec",
        refuse_code="boundary.substitute_invalid_for_resource",
        refuse_source="docs/authoring/codes.md boundary.*; refusal inventory entry 5",
        mutate=lambda d, t: d["topology"]["boundaries"]["b_root_to_a"]
        ["options"].update({"onMissingSubproblem": "substitute"}),
        covers="depth2 | REFUSED | substitute on a resource child")
    add(id="d2-ref-scope-not-master", depth=2, bottom="dw",
        kind="refuse", refuse_gate="codec",
        refuse_code="results.scope_not_master",
        refuse_source="docs/authoring/codes.md results.*; refusal inventory entry 10",
        returnScopes=["overall", "nb_leaf_a"],
        covers="depth2 | REFUSED | returnScopes naming a non-master")
    add(id="d2-ref-binding-mismatch", depth=2, bottom="benders",
        kind="refuse", refuse_gate="codec",
        refuse_code="boundary.binding_mismatch",
        refuse_source="docs/authoring/codes.md boundary.*: 'resource_directed "
                      "takes benders or primal_subgradient'",
        mutate=lambda d, t: d["topology"]["boundaries"]["b_root_to_a"].update(
            {"binding": "dantzig_wolfe"}),
        covers="depth2 | REFUSED | a price binding on a resource boundary")
    add(id="d2-ref-lagrangian-note", depth=2, bottom="dw",
        kind="refuse", refuse_gate="note",
        note_fragment="does not execute this boundary binding",
        refuse_source="refusal inventory entry 2 (NOTE): "
                      "tests/unit/pf_RefusalInventory_Tests.cpp:588",
        mutate=lambda d, t: [b.update({"binding": "lagrangian"})
                             for b in d["topology"]["boundaries"].values()],
        covers="depth2 | REFUSED (note) | lagrangian binding")

    # ---------------------------------------------------------------- D3 --
    for eng in ["symphony", "highs"]:
        add(id="d3-dwdw-%s" % eng, depth=3, bottom="dw",
            engines={"priceSubproblem": eng},
            covers="depth3 | DW>DW | %s@priceSubproblem | explicit" % eng)
    for me, se in [("cbc", "clp"), ("highs", "highs"), ("clp", "highs"),
                   ("cbc", "highs")]:
        add(id="d3-dwben-%s-%s" % (me, se), depth=3, bottom="benders",
            engines={"resourceMaster": me, "resourceSubproblem": se,
                     "priceSubproblem": "symphony"},
            covers="depth3 | DW>Benders | %s@resourceMaster@1, "
                   "%s@resourceSubproblem@2 | explicit" % (me, se))
    add(id="d3-ref-benders-over-dw", depth=3, bottom="dw",
        kind="refuse", refuse_gate="note",
        note_fragment="The current OverallProblem listener implements only "
                      "price-directed",
        refuse_source="refusal inventory entry 1 (resource-over-price mid, NOTE); "
                      "pf_ProblemGraph_Builder.cpp's runtime note",
        mutate=lambda d, t: _make_benders_over(d, t, child_method="dw"),
        covers="depth3 | REFUSED PAIR | (Benders parent, DW child)")
    add(id="d3-ref-benders-over-benders", depth=3, bottom="benders",
        kind="refuse", refuse_gate="note",
        note_fragment="The current OverallProblem listener implements only "
                      "price-directed",
        refuse_source="refusal inventory entry 12 (nested-RESOURCE tree, NOTE); "
                      "pf_ProblemGraph_Builder.cpp's runtime note",
        mutate=lambda d, t: _make_benders_over(d, t, child_method="benders"),
        covers="depth3 | REFUSED PAIR | (Benders parent, Benders child)")
    add(id="d3-ref-recourse-cost", depth=3, bottom="benders",
        kind="refuse", refuse_gate="codec",
        refuse_code="boundary.recourse_cost_not_supported",
        refuse_source="docs/authoring/codes.md boundary.*; refusal inventory "
                      "entry 11",
        defect="recourse_cost",
        covers="depth3 | REFUSED | costed epigraph under a price parent")
    # ------------------------------ THE BENDERS-OVER-BENDERS FAMILY (boben) --
    # THE COHERENT ONE. `d3-ref-benders-over-benders` above is topology-only:
    # it turns the price cascade's top boundary resource-directed and leaves
    # the MODELS describing a price problem, so it can prove a refusal and
    # nothing else. These three describe ONE problem across three levels, and
    # their monolith optimum is computed rather than asserted -- with cbc, on
    # the flattened instance.
    #
    # added_after_record: see the draw loop at the end of this function. Their
    # ids sort after `d2-dw-mixed-local`, which is the only other member of the
    # second draw pass, so no recorded config's coefficients move.
    #
    # THE REFUSAL SPLIT. A topology refusal ("the current OverallProblem
    # listener implements only price-directed RMP/subproblem execution") would
    # refuse every Benders-over-Benders document alike, whatever its models
    # said. It is lifted for a continuous-linked child master and kept, on a
    # different and permanent ground, for an integer-linked one:
    #
    #   the two CONTINUOUS configs are kind=solve, and their monolith blocks
    #   -- written down before anything could run -- are the numbers the run
    #   is measured against;
    #
    #   d3-boben-int stays kind=refuse at the REVIEWER. Its refusal is not
    #   about topology: the codec admits its shape, and the reviewer's
    #   zimpl.integer_recourse_column refuses it on its COMPILED model's integer
    #   columns. The reviewer gate is the point of the
    #   fixture -- the same document, refused for the reason that will still be
    #   true when every topology limit has been lifted.
    _BOBEN_INT_SOURCE = ("the reviewer's zimpl.integer_recourse_column over the "
                         "mid's own compiled master (its upward face is a "
                         "resourceSubproblem role, so the rule reaches it and "
                         "names its four integer columns); and at runtime "
                         "pf_BendersMaster::canCertify(), which is the "
                         "authoritative predicate and is asked before any "
                         "campaign. NOT a topology refusal: the codec admits "
                         "this document's SHAPE")
    add(id="d3-boben-clp-clp", depth=3, bottom="boben",
        kind="solve", added_after_record=True,
        engines={"resourceMaster@0": "clp", "resourceMaster@1": "clp",
                 "resourceSubproblem": "clp"},
        monolith={
            "objective": 2.5, "at": {"g1": 0.5}, "tolerance": 0.005,
            "how": "cbc on the flattened three-level instance, and "
                   "independently by family.oracle_boben(False, False)",
            "why": "the CONTINUOUS-linked case -- the one a converged "
                   "continuous child master can certify. z_mid(y) = y + "
                   "max(0,2-3y) + max(0,1-2y) on [1/3,1]; min 3y + z_mid(y) "
                   "is 2.5 at y = 0.5, strictly inside the domain and at a "
                   "kink, so a certificate that were constant or accidentally "
                   "tight would not reach it",
        },
        covers="depth3 | COHERENT Benders-over-Benders, CONTINUOUS-linked | "
               "clp@resourceMaster@0, clp@resourceMaster@1, "
               "clp@resourceSubproblem@2 | monolith 2.5 | SOLVES end to end: "
               "the mid answers its parent's allocations with a certificate "
               "read off its own converged master, and the root reaches the "
               "monolith optimum")
    add(id="d3-boben-cbc-clp", depth=3, bottom="boben", boben_binary_root=True,
        kind="solve", added_after_record=True,
        engines={"resourceMaster@0": "cbc", "resourceMaster@1": "clp",
                 "resourceSubproblem": "clp"},
        monolith={
            "objective": 4.0, "at": {"g1": 1.0}, "tolerance": 0.005,
            "how": "cbc on the flattened instance with g1 binary at the ROOT, "
                   "and independently by family.oracle_boben(True, False)",
            "why": "INTEGRALITY AT THE PARENT IS NEVER THE PROBLEM. The root "
                   "is a MIP and the child master is still continuous, so the "
                   "certificate is still valid; only the CHILD master's "
                   "integrality is refused. Its LP relaxation is 2.5, so a "
                   "root that failed to branch would report the other "
                   "config's answer",
        },
        covers="depth3 | COHERENT Benders-over-Benders, BINARY root over a "
               "CONTINUOUS-linked mid | cbc@resourceMaster@0, "
               "clp@resourceMaster@1 | monolith 4.0 | SOLVES end to end. "
               "Integrality at the PARENT is never the problem: the root "
               "branches and the child master still certifies")
    add(id="d3-boben-int", depth=3, bottom="boben", boben_integer_mid=True,
        kind="refuse", refuse_gate="reviewer", added_after_record=True,
        refuse_code="zimpl.integer_recourse_column",
        refuse_source=_BOBEN_INT_SOURCE,
        engines={"resourceMaster@0": "clp", "resourceMaster@1": "clp",
                 "resourceSubproblem": "clp"},
        monolith={
            "objective": 4.0, "at": {"g1": 1.0}, "tolerance": 0.005,
            "relaxation": 2.5,
            "how": "cbc on the flattened instance with the mid's options "
                   "binary, and independently by family.oracle_boben(False, True)",
            "why": "THE PERMANENT REFUSAL, and the reason it is permanent. "
                   "This shape must NEVER be executed: the child master's "
                   "model has integer columns, so its multipliers certify its "
                   "RELAXATION -- whose optimum is 2.5 -- and a parent fed "
                   "them reports 2.5 as `optimal` against this true 4.0, with "
                   "the recourse-cost identity passing. Measured, in "
                   "tests/unit/pf_BendersCertificate_Tests.cpp's T5. The codec "
                   "admits its topology; the REVIEWER refuses it on "
                   "zimpl.integer_recourse_column -- the same document, "
                   "refused for the reason that is permanent",
        },
        covers="depth3 | THE INTEGER TWIN, which must stay REFUSED FOREVER | "
               "the mid's option columns binary, so its linking column g1 is "
               "integer-valued and its value function is a MIP value function "
               "| monolith 4.0, relaxation 2.5 | REFUSED AT THE REVIEWER on "
               "zimpl.integer_recourse_column, and at runtime by canCertify() "
               "-- both on the COMPILED model's flags, never on the engine")

    add(id="d3-ref-mixed-downward", depth=3, bottom="dw",
        kind="refuse", refuse_gate="codec",
        refuse_code="topology.mixed_downward_paradigms",
        refuse_source="docs/authoring/codes.md topology.*; refusal inventory entry 9",
        mutate=_mix_downward,
        covers="depth3 | REFUSED | one node mastering price and resource children")
    add(id="d3-state-infeasible-mid", depth=3, bottom="dw", kind="state",
        defect="infeasible_leaf", expect_status="infeasible",
        engines={"priceSubproblem": "symphony"},
        state_why="the MID's own per-child template is contradictory, so both of "
                  "the mid's leaves are infeasible one level down and the "
                  "envelope must say `infeasible` rather than time out",
        covers="depth3 | STATE infeasible | status propagation through a mid")
    # BOTH depth >= 3 iteration-limit configs stand on a
    # STAIRCASE ROOT. DIP does not compare the cap in Phase I and always prices
    # one Phase II round, so a cap of N prices max(N, phaseIRounds + 1) rounds;
    # on the two-option root these documents converge in 3 rounds capped or
    # not, and optimal is the correct answer to a question the row does not
    # ask. The staircase root needs more rounds than that (measured),
    # so the cap binds and iteration_limit is the correct outcome, as it is for
    # d2-state-iterlimit. The mids and leaves below the root are untouched.
    add(id="d3-state-iterlimit", depth=3, bottom="dw", kind="state",
        maxIterations=1, expect_status="iteration_limit", staircase_root=True,
        keys={"pf.oracle.placement": "mids"},
        engines={"priceSubproblem": "symphony"},
        state_why="execution.maxIterations = 1 on a nested document whose root "
                  "prices a six-option staircase leaf and so needs more pricing "
                  "rounds than the cap allows. With nothing set "
                  "(pf.oracle.placement=all) the root closes at its round zero "
                  "on the fused MIP's certificate, before its first pricing "
                  "round, and the answer is `optimal` (`proven_under_contract`, "
                  "`shipped_models`); pf.oracle.placement=mids leaves the root "
                  "unplaced, so it prices and the limit of rounds is met",
        nothing_set="the root closes at its round zero and the answer is "
                    "`optimal` 4.0, `proven_under_contract` (`shipped_models`)",
        readme_note="rounds: " + ROUNDS_RULE + "; measured here, 3 rounds "
                    "against the cap of 1",
        covers="depth3 | STATE iteration_limit | nested, staircase root, "
               "pf.oracle.placement=mids (with nothing set, "
               "pf.oracle.placement=all, the root closes at its round zero, "
               "before its first pricing round, and the answer is `optimal` "
               "4.0, `proven_under_contract` (`shipped_models`))")

    # ------------------------------------------------------------- D4..D6 --
    for D in (4, 5, 6):
        for eng in ["symphony", "highs"]:
            add(id="d%d-dwdw-%s" % (D, eng), depth=D, bottom="dw",
                engines={"priceSubproblem": eng},
                covers="depth%d | DW>DW chain | %s@priceSubproblem | explicit"
                       % (D, eng))
        for me, se in [("cbc", "clp"), ("highs", "highs")]:
            add(id="d%d-dwben-%s-%s" % (D, me, se), depth=D, bottom="benders",
                engines={"resourceMaster": me, "resourceSubproblem": se,
                         "priceSubproblem": "symphony"},
                covers="depth%d | DW>...>DW>Benders | %s@resourceMaster@%d, "
                       "%s@resourceSubproblem@%d | explicit"
                       % (D, me, D - 2, se, D - 1))
        add(id="d%d-dwdw-mixedleaf" % D, depth=D, bottom="dw",
            engines={"priceSubproblem@%d" % (D - 1): "highs",
                     "priceSubproblem@1": "symphony"},
            covers="depth%d | DW>DW chain | engines differing by LEVEL "
                   "(symphony at the mid's sub half, highs at the bottom leaves)"
                   % D)

    # THE DEEP FIXTURES' KEY: their mids' campaigns start cold, so the deepest
    # mid runs more than 64 rounds and the round requirement (EVIDENCE GATES)
    # is met. With nothing set it runs fewer, to the same answer.
    for cfg in cfgs:
        if cfg["id"] in DEEPEST_ROUNDS_WITH_NOTHING_SET:
            fewer = DEEPEST_ROUNDS_WITH_NOTHING_SET[cfg["id"]]
            cfg["keys"] = {"pf.oracle.mid_warm": "off"}
            cfg["covers"] += (", pf.oracle.mid_warm=off, set so that the deepest mid runs more than 64 rounds "
                              "(with nothing set, pf.oracle.mid_warm=auto, it runs %d, measured, to the same "
                              "answer)" % fewer)
            cfg["nothing_set"] = "the deepest mid runs %d rounds (measured), to the same answer" % fewer

    add(id="d4-ref-benders-over-dw", depth=4, bottom="dw",
        kind="refuse", refuse_gate="note",
        note_fragment="The current OverallProblem listener implements only "
                      "price-directed",
        refuse_source="refusal inventory entry 1",
        mutate=lambda d, t: _make_benders_over(d, t, child_method="dw"),
        covers="depth4 | REFUSED PAIR | (Benders parent, DW child) at depth 4")
    add(id="d4-state-iterlimit", depth=4, bottom="dw", kind="state",
        maxIterations=2, expect_status="iteration_limit", staircase_root=True,
        keys={"pf.oracle.placement": "mids"},
        engines={"priceSubproblem": "symphony"},
        state_why="execution.maxIterations = 2 at depth 4, on a root that prices "
                  "a six-option staircase leaf and so needs more pricing rounds "
                  "than the cap allows. With nothing set "
                  "(pf.oracle.placement=all) the root closes at its round zero "
                  "on the fused MIP's certificate, before its first pricing "
                  "round, and the answer is `optimal` (`proven_under_contract`, "
                  "`shipped_models`); pf.oracle.placement=mids leaves the root "
                  "unplaced, so it prices and the limit of rounds is met",
        nothing_set="the root closes at its round zero and the answer is "
                    "`optimal` 4.0, `proven_under_contract` (`shipped_models`)",
        readme_note="rounds: " + ROUNDS_RULE + "; measured here, 3 rounds "
                    "against the cap of 2",
        covers="depth4 | STATE iteration_limit | depth 4, staircase root, "
               "pf.oracle.placement=mids (with nothing set, "
               "pf.oracle.placement=all, the root closes at its round zero, "
               "before its first pricing round, and the answer is `optimal` "
               "4.0, `proven_under_contract` (`shipped_models`))")

    # ------------------------------------------------------------- SPAWN --
    # The placement dimension, probed rather than assumed: run_workbench.sh's
    # own header records that this build stages
    # exactly ONE RMP directory, so a NESTED topology cannot be spawned,
    # and monolith_oracle.sh records that --deep refuses an
    # unresolved placement, so a spawned document has no oracle either.
    add(id="d2-spawn-dw", depth=2, bottom="dw", placement="spawn", kind="probe",
        engines={"priceSubproblem": "symphony"},
        covers="depth2 | price_directed:dantzig_wolfe | SPAWN placement PROBE")
    add(id="d3-spawn-dwdw", depth=3, bottom="dw", placement="spawn", kind="probe",
        engines={"priceSubproblem": "symphony"},
        covers="depth3 | DW>DW | SPAWN placement PROBE (a nested topology "
               "cannot be spawned in this build)")

    # ---------------------------------------------------- THE NARROW PROBE --
    # Depth 4 fails with the level-1 mid publishing an EMPTY reduced-cost
    # vector. TWO things become true at once there and only one of them can be
    # the cause: that mid has exactly ONE child block, and that child is itself
    # a MID. These two configs separate them -- at depth 3 the single-block
    # master's child is a LEAF, at depth 4 it is a MID.
    #
    # THEIR IDS SORT AFTER EVERY OTHER CONFIG'S, and that is deliberate: the
    # seeded draw walks the configs in id order, so an id inserted anywhere
    # earlier would move every later config's coefficients and invalidate
    # results already on disk.
    add(id="probe-d3-narrow-bottom", depth=3, bottom="dw", narrow_bottom=True,
        engines={"priceSubproblem": "symphony"},
        covers="depth3 | DW>DW with a SINGLE-BLOCK mid over ONE LEAF | isolates "
               "'one child block' from 'the child is a mid'")
    add(id="probe-d4-narrow-bottom", depth=4, bottom="dw", narrow_bottom=True,
        engines={"priceSubproblem": "symphony"},
        covers="depth4 | DW>DW>DW with a SINGLE-BLOCK mid over ONE LEAF | the "
               "same isolation one level deeper")

    # The seeded coefficients, drawn once per config in id order so the corpus
    # is a pure function of the seed.
    #
    # IN TWO PASSES, and the reason is the same one the probe- configs' comment
    # above gives: the draw walks the configs in id order, so an id inserted
    # anywhere but the end would move every later config's coefficients and
    # invalidate results already on disk. The probe- configs solved that with a
    # NAME that sorts last, which works exactly once. A config added after the
    # corpus is recorded is marked `added_after_record` instead and draws in a
    # SECOND pass, after every recorded config has drawn -- so it may be named
    # for what it covers rather than for where it must sort, and the corpus is
    # still a pure function of the seed.
    recorded = [c for c in cfgs if not c.get("added_after_record")]
    later = [c for c in cfgs if c.get("added_after_record")]
    for cfg in sorted(recorded, key=lambda c: c["id"]):
        cfg["params"] = family.seeded_params(rng)
    for cfg in sorted(later, key=lambda c: c["id"]):
        cfg["params"] = family.seeded_params(rng)

    # THE STAIRCASE ROOT'S CAPACITY, set AFTER the draw so that no config's
    # coefficients move: the draw above is untouched, and only the two configs
    # that stand on the staircase see a different cap0. Both invariants are
    # checked, not assumed -- a seed that broke either would stop here.
    for cfg in cfgs:
        if cfg.get("staircase_root"):
            cfg["params"]["cap0"] = family.STAIRCASE_CAP0
            if not family.staircase_is_sound(cfg["params"],
                                             family.reachable_options_dw_bottom()):
                raise SystemExit("%s: the staircase root's optimum is not unique "
                                 "or its relaxation ties at the margin"
                                 % cfg["id"])
    return cfgs


def _make_benders_over(doc, tree, child_method):
    """Turn the boundary ABOVE the mid resource-directed, and give the nodes the
    roles that paradigm needs -- so the document is refused for its SHAPE and
    not for a role mismatch it would hit first."""
    nodes = doc["topology"]["nodes"]
    bounds = doc["topology"]["boundaries"]
    root = tree.root_node()
    mid = tree.mid_node(1)

    for bid, b in list(bounds.items()):
        if b["parentNodeId"] == root and b["childNodeId"] == mid:
            b["paradigm"] = "resource_directed"
            b["binding"] = "benders"
            b["coupling"] = {"mode": "side_declaration", "declarations": [
                {"couplingKey": "capacity_1", "kind": "variable",
                 "parentSymbol": "g1", "childSymbol": "g1",
                 "ownerNodeId": root, "valueType": "binary", "metadata": {}},
                {"couplingKey": "epigraph", "kind": "variable",
                 "parentSymbol": "pf_theta", "childSymbol": "pf_theta",
                 "ownerNodeId": root, "valueType": "continuous", "metadata": {}}]}
            b["options"] = {}
        elif b["parentNodeId"] == root:
            # the root's other child would then be a price child of a resource
            # master -- a downward mix. Drop it; the shape under test is the
            # nesting, not the mix.
            del bounds[bid]
            del nodes[b["childNodeId"]]

    rootsvc = nodes[root]["services"]
    rootsvc["resourceMaster"] = rootsvc.pop("priceMaster")
    midsvc = nodes[mid]["services"]
    midsvc["resourceSubproblem"] = midsvc.pop("priceSubproblem")
    midsvc["resourceSubproblem"]["dataRefs"] = []
    if child_method == "benders" and "priceMaster" in midsvc:
        midsvc["resourceMaster"] = midsvc.pop("priceMaster")
        for b in bounds.values():
            if b["parentNodeId"] == mid:
                b["paradigm"] = "resource_directed"
                b["binding"] = "benders"
                b["coupling"] = {"mode": "side_declaration", "declarations": [
                    {"couplingKey": "capacity_1", "kind": "variable",
                     "parentSymbol": "g1", "childSymbol": "g1",
                     "ownerNodeId": mid, "valueType": "binary", "metadata": {}}]}
                b["options"] = {}
        for nid, n in nodes.items():
            for role in list(n["services"]):
                if role == "priceSubproblem" and n["level"] == 2:
                    n["services"]["resourceSubproblem"] = \
                        n["services"].pop("priceSubproblem")
                    n["services"]["resourceSubproblem"]["dataRefs"] = []


def _mix_downward(doc, tree):
    """One node mastering some children price-directed and others
    resource-directed -- refusal inventory entry 9."""
    bounds = doc["topology"]["boundaries"]
    mid = tree.mid_node(1)
    kids = [bid for bid, b in bounds.items() if b["parentNodeId"] == mid]
    if not kids:
        return
    b = bounds[kids[0]]
    b["paradigm"] = "resource_directed"
    b["binding"] = "benders"
    b["coupling"] = {"mode": "side_declaration", "declarations": [
        {"couplingKey": "capacity_1", "kind": "variable",
         "parentSymbol": "g1", "childSymbol": "g1",
         "ownerNodeId": mid, "valueType": "binary", "metadata": {}}]}
    doc["topology"]["nodes"][mid]["services"]["resourceMaster"] = \
        dict(doc["topology"]["nodes"][mid]["services"]["priceMaster"])
    child = b["childNodeId"]
    cs = doc["topology"]["nodes"][child]["services"]
    cs["resourceSubproblem"] = cs.pop("priceSubproblem")
    cs["resourceSubproblem"]["dataRefs"] = []


# ===========================================================================
#  THE WORD OF PROOF
# ===========================================================================
#
# Every solving config states the word of proof its answer must carry
# (`proofStatus`, the results document's word) and, where the word is
# `proven_under_contract`, the contract term (`contract`). run_config.sh hands
# the word to the document asserter and compares the contract itself; nothing is
# left to a default.
#
# HOW THE RELEASE DECIDES THE WORD. The document reads `proven_under_contract`
# exactly when the root's envelope names a contract (pf_DocumentProofStatusWord,
# pf_Vocabulary.h). A price root names `shipped_models` when its own fused-MIP
# certificate is not closed by the live bound, or when a mid below answered a
# price it used `proven_under_contract` (pf_EnvelopeContractWord,
# pf_Vocabulary.h; the root's envelope in pf_RmpService_Solver_Manager.cpp). A
# price mid answers so when its own certificate is not closed
# (pf_MidUpwardProofWord). The live bound closes a certificate when L(u*) --
# the constant plus every child's exact minimum at the fused LP's duals u* --
# lies within the stop tolerance of the certified value (pf_LiveBoundCloses,
# pf_Contract.h).
#
# WHERE THAT FALLS IN THIS CORPUS:
#   * a resource ROOT (d2-ben-*, d3-boben-*): its envelope
#     (publishResourceResults) names no contract: `proven`;
#   * a price root over LEAVES (depth 2): the fused LP's optimum is the integer
#     optimum on every such config here, and L(u*) is at least the fused LP's
#     value (an exact integer minimum is at least its relaxation's), so the live
#     bound closes: `proven`;
#   * a price cascade whose bottom is a BENDERS mid (dwben): a resource mid has
#     no model to ship to its parent's fused model (it answers a gather request
#     `declined;no_model`), so no node above it forms a certificate: `proven`;
#   * a price cascade whose bottom mid prices TWO leaves (dwdw, mixedleaf): the
#     bottom mid's option x1 needs p1 from one leaf and q1 from the other, which
#     its coupling row forbids together, so x1 has no integer realization -- but
#     its relaxation takes x1 = 1/2 (p1 = q1 = 1/2). The mid's L(u*), formed
#     over its leaves, cannot pass that relaxation's value, which lies below its
#     integer optimum wherever the prices it is asked at make x1 worth taking --
#     and x1 is the root's cheapest option. The mid answers
#     `proven_under_contract`; every mid above it and the root carry the
#     contract up, and the root names `shipped_models`;
#   * the NARROW bottom (one leaf, capacity 0) forbids p1 in the relaxation too
#     (p1 <= 0, so x1 = 0): no gap, `proven`.
PROVEN = "proven"
UNDER_CONTRACT = "proven_under_contract"
SHIPPED_MODELS = "shipped_models"


def proof_for(cfg, tree):
    """The word of proof a solving config's answer must carry, and its contract term (None where it names none)."""
    if tree.bottom == "dw" and tree.depth >= 3 and not tree.narrow_bottom:
        return UNDER_CONTRACT, SHIPPED_MODELS
    return PROVEN, None


# ===========================================================================
#  EVIDENCE GATES
# ===========================================================================
#
# A config may carry "minDeepestRound": the deepest mid must complete MORE than
# that many Benders rounds for the run to count. run_config.sh enforces it and
# records SOLVE-UNPROVEN when the objective matches but the rounds do not.
#
# It is not a performance expectation. The wall is a lifetime write budget of
# max_samples_per_instance = 64 samples per (master, child) instance on every
# request/reply DataWriter -- KEEP_ALL history composed with TRANSIENT_LOCAL
# durability would never release an acknowledged sample, so the 65th write
# to an instance would block max_blocking_time and fail RETCODE_TIMEOUT. The
# deepest mid of a dwben config writes one RESOURCE_ALLOCATION per round per
# resource child, so "more than 64 rounds" is the direct evidence that no such
# budget is in force.
#
# The gate exists because the objective ALONE cannot distinguish the wall being
# REMOVED from the demand being REDUCED beneath it: a later change that cut the
# round count would still print the right number and would silently stop
# testing that wall. At the defaults the deepest mid of these two configs runs
# fewer than 64 rounds: every new campaign of a price mid over an integer subtree
# is seeded with its children's best pooled points (pf.oracle.mid_warm=auto), so
# the mids above ask the Benders mid fewer times. Under pf.oracle.mid_warm=off
# (their keys.cfg) every mid campaign starts cold and the deepest mid runs more
# than 64 rounds, to the same answer.
# The rounds a capped price root runs (pf_RmpService_Solver_Manager.cpp, THE ROOT'S OUTER CAP; DecompAlgo.cpp,
# phaseUpdate()): the cap is DIP's TotalPriceItersLimit, compared only in phase II.
ROUNDS_RULE = ("DIP does not compare execution.maxIterations in its phase I and always runs one phase-II "
               "round, so a cap of N stops the root after max(N, phase-I rounds + 1) pricing rounds")

# With nothing set, the deepest mid of each deep fixture runs these rounds (measured), to the same answer.
DEEPEST_ROUNDS_WITH_NOTHING_SET = {"d6-dwben-cbc-clp": 26, "d6-dwben-highs-highs": 20}

EVIDENCE_GATES = {
    "d6-dwben-cbc-clp": {"minDeepestRound": 64},
    "d6-dwben-highs-highs": {"minDeepestRound": 64},
}


# ===========================================================================
#  EMISSION
# ===========================================================================
def emit(cfg, seed, outroot):
    tree = Tree(cfg["depth"], cfg["bottom"], cfg["params"],
                wide_root=cfg.get("wide_root", False),
                narrow_bottom=cfg.get("narrow_bottom", False),
                boben_binary_root=cfg.get("boben_binary_root", False),
                boben_integer_mid=cfg.get("boben_integer_mid", False),
                staircase_root=cfg.get("staircase_root", False))
    texts = emit_models(cfg, tree)
    doc = build_document(cfg, tree, seed)
    exp = expected_for(cfg, tree)
    if exp["kind"] == "solve":
        word, contract = proof_for(cfg, tree)
        exp["proofStatus"] = word
        if contract:
            exp["contract"] = contract

    d = os.path.join(outroot, cfg["id"])
    if os.path.isdir(d):
        shutil.rmtree(d)
    os.makedirs(d)

    for name, text in texts.items():
        path = os.path.join(d, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as h:
            h.write(text)
    for did, (rel, dist, text) in tree.data.items():
        path = os.path.join(d, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as h:
            h.write(text)

    with open(os.path.join(d, "definition.problem.json"), "w") as h:
        json.dump(doc, h, indent=2, sort_keys=True)
        h.write("\n")
    exp["configId"] = cfg["id"]
    exp["depth"] = cfg["depth"]
    exp["bottom"] = cfg["bottom"]
    exp["placement"] = cfg["placement"]
    exp["engines"] = effective_engines(doc)
    exp["seed"] = seed
    exp.update(EVIDENCE_GATES.get(cfg["id"], {}))
    # THE MONOLITH ORACLE ON A CONFIG THAT IS STILL REFUSED.
    #
    # A `refuse` expectation has no objective, so the value the corpus most
    # needs to record about a fixture it expects refused would have nowhere to
    # live. It lives here: the optimum of the flattened problem and how it is
    # obtained, written down BEFORE anything can run, so a build that admits
    # the document has a number to be measured against rather than one chosen
    # afterward.
    if cfg.get("monolith"):
        exp["monolith"] = cfg["monolith"]
    with open(os.path.join(d, "expected.json"), "w") as h:
        json.dump(exp, h, indent=2, sort_keys=True)
        h.write("\n")
    # THE RUN'S KEYS: keys.cfg, the PF_CONFIG=@<file> form (pf_Config.h), which
    # run_config.sh hands to every process of the run and to the gate.
    if cfg.get("keys"):
        with open(os.path.join(d, "keys.cfg"), "w") as h:
            h.write("# the configuration keys this config's runs are made under (docs/configuration/keys.md)\n")
            for k in sorted(cfg["keys"]):
                h.write("%s=%s\n" % (k, cfg["keys"][k]))
    with open(os.path.join(d, "README"), "w") as h:
        h.write("%s -- %s\n" % (cfg["id"], cfg["covers"]))
        # what the config's recorded objective (RESULTS.jsonl objective_dist) is, where the number needs saying
        if cfg.get("dist_is"):
            h.write("objective_dist: %s\n" % cfg["dist_is"])
        if cfg.get("readme_note"):
            h.write("%s\n" % cfg["readme_note"])
    return doc, exp, tree


def shape_of(doc):
    bounds = doc["topology"]["boundaries"]
    root = doc["topology"]["rootNodeId"]
    seq = []
    seen = set()

    def walk(n):
        if n in seen:
            return
        seen.add(n)
        for bid in sorted(bounds):
            b = bounds[bid]
            if b["parentNodeId"] != n:
                continue
            tok = "%s:%s" % (b["paradigm"], b["binding"])
            if tok not in seq:
                seq.append(tok)
            walk(b["childNodeId"])
    walk(root)
    return ">".join(seq) or "single_node"


def method_pairs(doc):
    """The adjacent (parent method, child method) pairs the document contains."""
    bounds = doc["topology"]["boundaries"]
    by_parent = {}
    for b in bounds.values():
        by_parent.setdefault(b["parentNodeId"], []).append(b)
    pairs = set()
    for b in bounds.values():
        for c in by_parent.get(b["childNodeId"], []):
            pairs.add((b["binding"], c["binding"]))
    if not pairs:
        pairs.add(("(root)", sorted(set(b["binding"] for b in bounds.values()))[0]
                   if bounds else "none"))
    return sorted(pairs)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seed", type=int, default=20260906)
    ap.add_argument("--out", default=None)
    ap.add_argument("--cuopt", action="store_true",
                    help="the cuOpt probe passed; emit the cuopt configs")
    ap.add_argument("--only", action="append", default=[])
    args = ap.parse_args()

    here = os.path.dirname(os.path.abspath(__file__))
    outroot = args.out or os.path.join(here, "..", "..", "fixtures", "bhs")
    outroot = os.path.abspath(outroot)
    os.makedirs(outroot, exist_ok=True)

    cfgs = make_configs(args.seed, args.cuopt)
    if args.only:
        cfgs = [c for c in cfgs if c["id"] in args.only]

    rows = []
    for cfg in cfgs:
        doc, exp, tree = emit(cfg, args.seed, outroot)
        rows.append({
            "id": cfg["id"], "depth": cfg["depth"], "kind": cfg["kind"],
            "shape": shape_of(doc), "pairs": method_pairs(doc),
            "engines": exp["engines"], "placement": cfg["placement"],
            "expect": (exp.get("objective") if exp["kind"] == "solve"
                       else exp.get("code") or exp.get("status")
                       or exp.get("noteFragment")),
            "covers": cfg["covers"],
        })
        if exp["kind"] == "solve":
            rows[-1]["proofStatus"] = exp["proofStatus"]
            if exp.get("contract"):
                rows[-1]["contract"] = exp["contract"]
        if exp["kind"] == "state":
            rows[-1]["expectExit"] = exp.get("exit")
            rows[-1]["expectNote"] = exp.get("noteFragment")
        if cfg.get("keys"):
            rows[-1]["keys"] = cfg["keys"]
            rows[-1]["withNothingSet"] = cfg.get("nothing_set")
        print("emitted %-34s depth=%d kind=%-6s %s"
              % (cfg["id"], cfg["depth"], cfg["kind"], rows[-1]["expect"]))

    write_coverage(outroot, args.seed, rows)
    with open(os.path.join(outroot, "MANIFEST.json"), "w") as h:
        json.dump({"seed": args.seed, "configs": rows}, h, indent=2,
                  sort_keys=True)
        h.write("\n")
    print("\n%d configs; coverage matrix at %s"
          % (len(rows), os.path.join(outroot, "COVERAGE.md")))


# The ladder's integer-contract configurations (the ic* folders), which
# tests/tools/bhs/intcontract.py writes. This page describes and counts only
# the configurations this generator writes, and says what the ladder holds.
INTCONTRACT_CONFIGS = 24


def write_coverage(outroot, seed, rows):
    lines = []
    lines.append("# THE LADDER'S CORPUS -- COVERAGE MATRIX\n")
    lines.append("*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*\n")
    lines.append("GENERATED by `tests/tools/bhs/generate.py --seed %d`. "
                 "One seed reproduces this corpus byte for byte.\n" % seed)
    lines.append("The ladder holds %d configurations: this generator writes "
                 "the %d this page describes and counts, and "
                 "`tests/tools/bhs/intcontract.py` writes the other %d "
                 "(the `ic*` folders).\n"
                 % (len(rows) + INTCONTRACT_CONFIGS, len(rows),
                    INTCONTRACT_CONFIGS))
    lines.append("")
    lines.append("## The method matrix this build actually has\n")
    lines.append("|              | child `dantzig_wolfe` | child `benders` |")
    lines.append("|---|---|---|")
    lines.append("| parent `dantzig_wolfe` | SUPPORTED | SUPPORTED "
                 "(pure-feasibility recourse only) |")
    # THE (Benders, Benders) CELL IS NOT A FLAT REFUSAL and must not be
    # written as one: the codec admits the nested-RESOURCE shape, and
    # `d3-boben-clp-clp` / `d3-boben-cbc-clp` SOLVE to their
    # monolith optima. What is still refused is named in the cell.
    lines.append("| parent `benders` | REFUSED -- inventory entry 1 | "
                 "SUPPORTED for a coherent nested-RESOURCE subtree whose "
                 "child master is CONTINUOUS; REFUSED otherwise -- "
                 "inventory entry 12 |")
    lines.append("")
    lines.append("A Benders node can therefore stand at the LOWEST non-leaf "
                 "level of a supported tree, alone at depth 2, or ABOVE "
                 "another Benders node where the subtree is one coherent "
                 "nested-RESOURCE problem and the child master is "
                 "CONTINUOUS -- `d3-boben-clp-clp` and `d3-boben-cbc-clp` "
                 "solve to their monolith optima. A Benders node above a DW "
                 "node is refused at every depth (inventory entry 1); so is "
                 "a nested-RESOURCE tree whose models still describe a price "
                 "problem (entry 12's note gate, `d3-ref-benders-over-benders`) "
                 "and one whose child master carries integer columns "
                 "(`zimpl.integer_recourse_column`, `d3-boben-int`). Sources: "
                 "`tests/unit/pf_RefusalInventory_Tests.cpp`'s inventory, "
                 "`pf_ProblemGraph_Builder.cpp`'s runtime note, "
                 "`tests/unit/pf_BendersCertificate_Tests.cpp`.\n")
    lines.append("## Configurations\n")
    lines.append("| id | depth | kind | shape | engines | placement | expects |")
    lines.append("|---|---|---|---|---|---|---|")
    for r in sorted(rows, key=lambda r: (r["depth"], r["id"])):
        lines.append("| `%s` | %d | %s | `%s` | `%s` | %s | %s |"
                     % (r["id"], r["depth"], r["kind"], r["shape"],
                        ",".join(r["engines"]), r["placement"], r["expect"]))
    lines.append("")
    # The ONE config in this corpus that sets `onMissingSubproblem`, and why
    # the other 57 do not. Emitted here because the corpus has no
    # hand-written file -- this IS where a reader is told a config's purpose.
    lines.append("`d2-ref-substitute-on-resource` is the only config that "
                 "sets `onMissingSubproblem`, and the key is its SUBJECT: "
                 "\"substitute\" on a resource child is what draws "
                 "`boundary.substitute_invalid_for_resource` at the codec, "
                 "which is this config's whole expected verdict. Every other "
                 "config leaves the key out -- nothing reads it at runtime "
                 "(the policy is resolved from "
                 "`PF_SUBPROB_POLICY_<serviceId>`, then "
                 "`PF_MISSING_SUBPROB_POLICY`, then the resource-child "
                 "default) and the codec warns "
                 "`boundary.option_not_applied` wherever a document sets "
                 "it.\n")

    # -- goal 1: supported adjacent pairs by depth ------------------------
    lines.append("## Goal 1 -- every SUPPORTED adjacent method pair, by depth\n")
    lines.append("| depth | `dw>dw` | `dw>benders` | flat `dw` | flat `benders` |")
    lines.append("|---|---|---|---|---|")
    for D in (2, 3, 4, 5, 6):
        got = {"dwdw": [], "dwben": [], "dw": [], "ben": []}
        for r in rows:
            if r["depth"] != D or r["kind"] != "solve":
                continue
            if ("dantzig_wolfe", "dantzig_wolfe") in [tuple(p) for p in r["pairs"]]:
                got["dwdw"].append(r["id"])
            if ("dantzig_wolfe", "benders") in [tuple(p) for p in r["pairs"]]:
                got["dwben"].append(r["id"])
            if D == 2 and r["shape"] == "price_directed:dantzig_wolfe":
                got["dw"].append(r["id"])
            if D == 2 and r["shape"] == "resource_directed:benders":
                got["ben"].append(r["id"])
        lines.append("| %d | %s | %s | %s | %s |"
                     % (D,
                        len(got["dwdw"]) or "-", len(got["dwben"]) or "-",
                        len(got["dw"]) or "-", len(got["ben"]) or "-"))
    lines.append("")

    # -- goal 2: refused pairs -------------------------------------------
    lines.append("## Goal 2 -- every REFUSED adjacent method pair\n")
    # A config carrying the pair is not evidence the pair is REFUSED: the
    # boben family carries (Benders, Benders) and two of its three SOLVE. The
    # refused ones are the kind=refuse ones; the rest are named as solving,
    # so the bullet stays a complete account of where the pair appears.
    for want, label in [(("benders", "dantzig_wolfe"), "(Benders, DW)"),
                        (("benders", "benders"), "(Benders, Benders)")]:
        carry = [r for r in rows if want in [tuple(p) for p in r["pairs"]]]
        hit = [r["id"] for r in carry if r["kind"] == "refuse"]
        solved = [r["id"] for r in carry if r["kind"] != "refuse"]
        text = ", ".join("`%s`" % h for h in hit) or "**NOT COVERED**"
        if solved:
            text += ("; the same pair SOLVES in %s -- the nested-RESOURCE "
                     "shape with a CONTINUOUS child master, which is not "
                     "refused" % ", ".join("`%s`" % s for s in solved))
        lines.append("* %s -- %s" % (label, text))
    lines.append("")

    # -- goal 3: engines at a leaf and at a mid ---------------------------
    lines.append("## Goal 3 -- every engine at a LEAF and at a MID\n")
    leafroles = ("priceSubproblem", "resourceSubproblem")
    midroles = ("priceMaster", "resourceMaster")
    seen_leaf, seen_mid = {}, {}
    for r in rows:
        maxlvl = max(int(e.split("@")[2]) for e in r["engines"])
        for e in r["engines"]:
            eng, role, lvl = e.split("@")
            lvl = int(lvl)
            if role in leafroles and lvl == maxlvl:
                seen_leaf.setdefault(eng, []).append(r["id"])
            if role in midroles and lvl > 0:
                seen_mid.setdefault(eng, []).append(r["id"])
            if role in midroles and lvl == 0:
                seen_mid.setdefault(eng + " (root)", []).append(r["id"])
    # A configuration counts once at a LEAF. At a MID/master it counts once for
    # each level that the engine masters, so that column gives the levels and the
    # configurations they stand in.
    lines.append("| engine | at a LEAF | at a MID/master |")
    lines.append("|---|---|---|")
    for eng in sorted(set(list(seen_leaf) + list(seen_mid))):
        mids = seen_mid.get(eng, [])
        lines.append("| `%s` | %d config(s) | %d level(s) in %d config(s) |"
                     % (eng, len(seen_leaf.get(eng, [])), len(mids), len(set(mids))))
    lines.append("")

    # -- goal 4 and 5 -----------------------------------------------------
    lines.append("## Goal 4 -- the matrix's harder places\n")
    lines.append("* **Depth 4 and deeper, executed end to end:** %d configs at "
                 "depth >= 4."
                 % len([r for r in rows if r["depth"] >= 4]))
    lines.append("* **An envelope status other than optimal or error:** "
                 "%d state configs (`infeasible`, `unknown`, `iteration_limit`)."
                 % len([r for r in rows if r["kind"] == "state"]))
    lines.append("* **clp/cbc at a priceSubproblem:** %d configs."
                 % len([r for r in rows
                        if any(e.startswith(("clp@priceSubproblem",
                                             "cbc@priceSubproblem"))
                               for e in r["engines"])]))
    lines.append("* **A nested resource shape over a price model:** emitted as "
                 "REFUSED, which is what the inventory says it is.")
    lines.append("* **The nested resource shape as a COHERENT problem "
                 "(`d3-boben-*`):** %d config(s). The two "
                 "CONTINUOUS-linked ones SOLVE end to end to their "
                 "monolith optima (2.5 and 4.0): the mid answers its parent's "
                 "allocation with an optimality or feasibility cut read off "
                 "its OWN converged Benders master. `d3-boben-int` is the "
                 "INTEGER TWIN and stays refused FOREVER -- at the reviewer on "
                 "`zimpl.integer_recourse_column`, and at runtime on "
                 "`pf_BendersMaster::canCertify()`, both reading the COMPILED "
                 "model and never the engine. Its child master's multipliers "
                 "certify a relaxation whose optimum (2.5) is not the model's "
                 "(4.0), which `tests/unit/pf_BendersCertificate_Tests.cpp` "
                 "measures directly."
                 % len([r for r in rows if r["id"].startswith("d3-boben-")]))
    lines.append("* **Spawn placement on a nested topology:** %d probe configs."
                 % len([r for r in rows if r["placement"] == "spawn"]))
    lines.append("* **Local placement (`placement.local`):** %d "
                 "config(s) price one leaf IN THE MASTER'S PROCESS while a "
                 "sibling is priced remotely, over the same models, data and "
                 "oracle as the all-remote configs."
                 % len([r for r in rows if r["placement"] == "mixed_local"]))
    lines.append("")
    lines.append("## Words of proof\n")
    lines.append("Every solving config states the word of proof its answer must "
                 "carry (`proofStatus`) and, under contract, the contract term "
                 "(`contract`); `run_config.sh` hands the word to the document "
                 "asserter and compares the contract. Why each config carries its "
                 "word is written beside `proof_for()` in the generator.\n")
    words = {}
    for r in rows:
        if r["kind"] == "solve":
            key = r["proofStatus"] + ("" if not r.get("contract") else " (%s)" % r["contract"])
            words.setdefault(key, []).append(r["id"])
    for key in sorted(words):
        lines.append("* `%s`: %d -- %s" % (key, len(words[key]),
                                           ", ".join("`%s`" % i for i in sorted(words[key]))))
    lines.append("")
    keyed = [r for r in rows if r.get("keys")]
    if keyed:
        lines.append("## Configuration keys\n")
        lines.append("A config whose folder holds `keys.cfg` runs under those keys "
                     "(docs/configuration/keys.md), at the gate and in every process "
                     "of the run.\n")
        for r in sorted(keyed, key=lambda r: r["id"]):
            lines.append("* `%s`: %s; with nothing set, %s" % (r["id"], ", ".join(
                "`%s=%s`" % (k, r["keys"][k]) for k in sorted(r["keys"])), r["withNothingSet"]))
        lines.append("")
    lines.append("## Evidence gates -- `minDeepestRound`\n")
    lines.append("A config carrying `minDeepestRound` in its `expected.json` "
                 "must show that its DEEPEST mid completed MORE than that many "
                 "Benders rounds. The right objective alone is not enough: "
                 "`run_config.sh` records **SOLVE-UNPROVEN** when the objective "
                 "matches and the round count does not.\n")
    lines.append("The 64 is not a depth or a runtime limit. A request/reply "
                 "DataWriter that composed KEEP_ALL history with TRANSIENT_LOCAL "
                 "durability and `max_samples_per_instance` = 64 would hold a "
                 "LIFETIME write budget of 64 per (master, child) instance -- the "
                 "65th write would block `max_blocking_time` and fail "
                 "`RETCODE_TIMEOUT` with the machine idle. The deepest mid writes "
                 "one RESOURCE_ALLOCATION per round per resource child, so passing "
                 "64 rounds IS the proof that no such budget is in force. Without "
                 "the gate, a change that merely reduced the round count would "
                 "print the same objective and silently stop testing for it.\n")
    gated = [r for r in rows if r["id"] in EVIDENCE_GATES]
    if gated:
        lines.append("| id | depth | requires more than | keys | with nothing set |")
        lines.append("|---|---|---|---|---|")
        for r in sorted(gated, key=lambda r: r["id"]):
            lines.append("| `%s` | %d | %d rounds | %s | %s |"
                         % (r["id"], r["depth"],
                            EVIDENCE_GATES[r["id"]]["minDeepestRound"],
                            ", ".join("`%s=%s`" % (k, v) for k, v in sorted((r.get("keys") or {}).items())) or "-",
                            r.get("withNothingSet") or "-"))
        lines.append("")
    else:
        lines.append("No config carries the gate: at the defaults no deepest mid "
                     "of this corpus runs more than 64 rounds, and no documented "
                     "key brings that back without changing the answer.\n")
    lines.append("## Goal 5 -- solve-state variants\n")
    for r in sorted(rows, key=lambda r: r["id"]):
        if r["kind"] == "state":
            extra = []
            if r.get("expectExit") is not None:
                extra.append("exit %s" % r["expectExit"])
            if r.get("expectNote"):
                extra.append("the note \"%s\"" % r["expectNote"])
            if r.get("keys"):
                extra.append("under " + ", ".join("`%s=%s`" % (k, v) for k, v in sorted(r["keys"].items())))
            lines.append("* `%s` (depth %d) expects `%s`%s"
                         % (r["id"], r["depth"], r["expect"],
                            (", " + ", ".join(extra)) if extra else ""))
    lines.append("")
    lines.append("## Counts\n")
    lines.append("* configs in the ladder: **%d** -- **%d** written by this "
                 "generator, which the counts below cover, and **%d** "
                 "(`ic*`) written by `tests/tools/bhs/intcontract.py`"
                 % (len(rows) + INTCONTRACT_CONFIGS, len(rows),
                    INTCONTRACT_CONFIGS))
    for k in ("solve", "refuse", "state", "probe"):
        lines.append("* kind `%s`: %d" % (k, len([r for r in rows
                                                  if r["kind"] == k])))
    for D in (2, 3, 4, 5, 6):
        lines.append("* depth %d: %d" % (D, len([r for r in rows
                                                 if r["depth"] == D])))
    lines.append("")
    with open(os.path.join(outroot, "COVERAGE.md"), "w") as h:
        h.write("\n".join(lines))


if __name__ == "__main__":
    main()
