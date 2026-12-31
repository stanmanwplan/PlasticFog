#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_ConfigKeysTable_Tests.py -- docs/configuration/keys.md is the one table of every pf.* key: one row per key of
# pf_Config.h's table (pf_ConfigDetail::keys()), in its order, with the kind and the default that table gives, the
# measurement behind the value named, and page sections that exist and name the key; each of the three configuration
# pages points at the table.
#   pf_ConfigKeysTable_Tests.py <source root>

from pathlib import Path as pf_Path
import re as pf_re
import sys as pf_sys

pf_root = pf_Path(pf_sys.argv[1]).resolve()
pf_pages = ("transport_and_hosting.md", "correctness_contract.md", "oracle_and_engines.md")


def pf_read(pf_name):
    return (pf_root / pf_name).read_text(encoding="utf-8")


def pf_cells(pf_line):
    return [pf_cell.strip() for pf_cell in pf_re.split(r"(?<!\\)\|", pf_line.strip())[1:-1]]


def pf_kind(pf_type):
    if pf_type.startswith("enum:"):
        return "one of " + ", ".join("`%s`" % pf_value for pf_value in pf_type[5:].split("|"))
    if pf_type.startswith("int:") or pf_type.startswith("real:"):
        pf_name, pf_low, pf_high = pf_type.split(":")
        return "%s, %s to %s" % ("integer" if pf_name == "int" else "real", pf_low, pf_high)
    if pf_type == "file":
        return "a file path"
    return "?" + pf_type


def pf_section(pf_text, pf_number):
    """The text of section pf_number: its heading to the next heading of the same or a higher level."""
    pf_lines = pf_text.split("\n")
    for pf_i, pf_line in enumerate(pf_lines):
        pf_m = pf_re.match(r"^(#{2,4})\s+(\d+(?:\.\d+)*)\.?\s", pf_line)
        if pf_m and pf_m.group(2) == pf_number:
            pf_level = len(pf_m.group(1))
            pf_body = [pf_line]
            for pf_next in pf_lines[pf_i + 1:]:
                pf_n = pf_re.match(r"^(#{1,4})\s", pf_next)
                if pf_n and len(pf_n.group(1)) <= pf_level:
                    break
                pf_body.append(pf_next)
            return "\n".join(pf_body)
    return None


def pf_names(pf_text, pf_key):
    """The section names the key in full, or by its last part beside a key of the same group named in full."""
    if "`%s`" % pf_key in pf_text:
        return True
    pf_group, pf_last = pf_key.rsplit(".", 1)
    pf_parts = pf_last.split("_")
    pf_tails = ["`_%s`" % "_".join(pf_parts[pf_i:]) for pf_i in range(1, len(pf_parts) - 1)]
    return any(pf_tail in pf_text for pf_tail in pf_tails) and ("`%s." % pf_group) in pf_text


pf_header = pf_read("pf_Config.h")
pf_body = pf_header[pf_header.index("inline const std::vector<pf_ConfigKeyInfo>& keys()"):
                    pf_header.index("} // namespace pf_ConfigDetail")]
pf_keys = pf_re.findall(r'\{"(pf\.[a-z0-9_.]+)", "([^"]*)", "([^"]*)",', pf_body)

pf_table = pf_read("docs/configuration/keys.md").split("\n")
pf_at = pf_table.index("| key | kind | default | where its value is measured | explained on |")
pf_rows = []
for pf_line in pf_table[pf_at + 2:]:
    if not pf_line.startswith("|"):
        break
    pf_rows.append(pf_cells(pf_line))

pf_page_text = {pf_page: pf_read("docs/configuration/" + pf_page) for pf_page in pf_pages}
pf_bad_sections = []
for pf_row in pf_rows:
    pf_cites = pf_re.findall(r"\[[^\]]+\]\(([a-z_]+\.md)\), section (\d+(?:\.\d+)*)", pf_row[4]) if len(pf_row) == 5 else []
    if not pf_cites:
        pf_bad_sections.append(pf_row[0])
    for pf_page, pf_number in pf_cites:
        pf_text = pf_section(pf_page_text.get(pf_page, ""), pf_number)
        if pf_text is None or not pf_names(pf_text, pf_row[0].strip("`")):
            pf_bad_sections.append("%s at %s %s" % (pf_row[0], pf_page, pf_number))

pf_checks = {
    "keys_read_from_the_header": len(pf_keys) > 0 and len(pf_keys) == len({pf_k for pf_k, _, _ in pf_keys}),
    "one_row_per_key_in_order": [pf_row[0] for pf_row in pf_rows] == ["`%s`" % pf_k for pf_k, _, _ in pf_keys],
    "five_cells_a_row": all(len(pf_row) == 5 for pf_row in pf_rows),
    "kinds_match": all(len(pf_row) == 5 and pf_row[1].replace("\\|", "|") == pf_kind(pf_t)
                       for pf_row, (_, _, pf_t) in zip(pf_rows, pf_keys)),
    "defaults_match": all(len(pf_row) == 5 and pf_row[2] == ("`%s`" % pf_d if pf_d else "*(none)*")
                          for pf_row, (_, pf_d, _) in zip(pf_rows, pf_keys)),
    "measurement_named": all(len(pf_row) == 5 and pf_row[3] not in ("", "-") for pf_row in pf_rows),
    "sections_name_the_key": not pf_bad_sections,
    "pages_point_at_the_table": all("(keys.md)" in pf_text for pf_text in pf_page_text.values()),
}
for pf_name, pf_ok in pf_checks.items():
    print(f"{pf_name}={int(pf_ok)}")
for pf_bad in pf_bad_sections:
    print("section_does_not_name: " + pf_bad)
pf_sys.exit(0 if all(pf_checks.values()) else 1)
