#!/usr/bin/env python3
"""Aggregate static translation stops and alias routing, without executing the input."""
import argparse
from collections import defaultdict
import json
from pathlib import Path
import re
import sys


HEADER = re.compile(rb"\bvoid\s+sub_([\da-fA-F]{8})\s*\(void\)\s*\{")
STOP = re.compile(rb"\bnb_translation_stop\s*\(\s*0x([\da-fA-F]{8})[uU]?\s*\)\s*;")
ALIAS = re.compile(rb"\bg_alias_entry\s*=\s*0x([\da-fA-F]{8})[uU]?\s*;")
TARGET = re.compile(rb"\bsub_([\da-fA-F]{8})\s*\(\s*\)\s*;")
COMMENT = re.compile(rb"/\*\s*0x([\da-fA-F]{8}):")


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def metadata(folder, entries):
    stops, aliases, branches = defaultdict(list), {}, {}
    seen = set()
    for unit in sorted(folder.glob("recomp_[0-9]*.c")):
        text = unit.read_bytes()
        headers = list(HEADER.finditer(text))
        identified = 0
        for i, head in enumerate(headers):
            body = int(head[1], 16)
            require(body not in seen, "duplicate function header")
            seen.add(body)
            end = headers[i+1].start() if i+1 < len(headers) else len(text)
            close = text.rfind(b"}", head.end(), end)
            require(close >= head.end(), "unclosed body")
            section = text[head.end():close].strip()
            via = ALIAS.search(section)
            if via:
                dests = TARGET.findall(section)
                require(len(dests) == 1 and int(via[1], 16) == body, "ambiguous alias route")
                aliases[body] = int(dests[0], 16)
            branches[body] = (section.count(b"RECOMP_ICALL("), section.count(b"RECOMP_ITAIL("))
            for m in STOP.finditer(section):
                pc = int(m[1], 16)
                identified += 1
                if m.start() == 0 and m.end() == len(section) and pc == body:
                    kind = "empty_body"
                else:
                    # PCRecomp places the instruction comment directly after the guard.
                    line = section[m.end():].lstrip().split(b"\n", 1)[0]
                    annotation = COMMENT.search(line)
                    require(annotation and int(annotation[1], 16) == pc and b"UNIMPLEMENTED" in line,
                            "unknown translation-stop pattern")
                    kind = "unimplemented"
                stops[body].append((pc, kind))
        require(identified == text.count(b"nb_translation_stop"), "unaccounted stop markers")
    require(seen == entries, "generated body set disagrees with dispatch metadata")
    require(set(aliases.values()) <= entries, "missing alias host")
    return stops, aliases, branches


def closure(entry, nodes, aliases):
    """Follow only calls_to, optionally adding explicit one-way alias-to-host edges."""
    found, todo = set(), [entry]
    while todo:
        current = todo.pop()
        if current in found:
            continue
        found.add(current)
        if current in nodes:
            todo.extend(addr for addr in nodes[current]["calls_to"] if addr in nodes)
        if current in aliases:
            todo.append(aliases[current])
    return found


def counts(rows):
    return {"sites": len(rows), "unique_vas": len({pc for _, pc, _ in rows}),
            "affected_bodies": len({owner for owner, _, _ in rows})}


def audit(run):
    catalog = json.loads((run / "catalog.json").read_text())["functions"]
    nodes = {f["address"]: f for f in catalog}
    dispatch = json.loads((run / "entries.json").read_text())
    entries = set(dispatch)
    entry = json.loads((run / "input.json").read_text())["entry"]
    require(len(nodes) == len(catalog) and len(entries) == len(dispatch), "duplicate addresses")
    require(entry in nodes and entry in entries, "entry metadata mismatch")
    stops, aliases, branches = metadata(run / "gen", entries)
    direct = closure(entry, nodes, {})
    expanded = closure(entry, nodes, aliases)
    catalog_aliases = {va for va, item in nodes.items() if item.get("entry_kind") == "alias"}
    thunks = {va for va, item in nodes.items() if item.get("is_thunk")}
    all_stop_vas = {pc for markers in stops.values() for pc, _ in markers}

    def summary(selected):
        group = selected & entries
        rows = [(owner, pc, kind) for owner in group for pc, kind in stops.get(owner, ())]
        active = set(aliases) & group
        hosts = {aliases[va] for va in active}
        return {
            "bodies": len(group),
            "catalog_alias_entries": len(group & catalog_aliases),
            "catalog_thunks": len(group & thunks),
            "alias_stubs": len(active),
            "alias_hosts": len(hosts),
            "alias_stubs_pointing_to_guarded_hosts": sum(aliases[va] in stops for va in active),
            "guarded_alias_hosts": len(hosts & stops.keys()),
            "indirect_call_markers": sum(branches[v][0] for v in group),
            "indirect_tail_markers": sum(branches[v][1] for v in group),
            "guards": counts(rows),
            "unimplemented": counts([row for row in rows if row[2] == "unimplemented"]),
            "empty_body": counts([row for row in rows if row[2] == "empty_body"]),
            "entries_equal_to_any_guard_va": len(group & all_stop_vas)
        }

    return {
        "static_only": True, "executed": False, "catalog_count": len(nodes),
        "entry_body_has_guard": entry in stops, "entry_is_alias_stub": entry in aliases,
        "all": summary(entries),
        "entry_calls_to": summary(direct),
        "entry_calls_to_with_alias_hosts": summary(expanded),
        "limits": "A guard site counts a source occurrence. Distinct VAs merge repeated occurrences. "
                  "The direct closure uses only catalog calls_to. The expanded closure additionally "
                  "follows generated alias stubs to full host bodies and their calls, which may overcount. "
                  "Neither includes unknown dynamic targets or establishes runtime reachability."
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    args = parser.parse_args()
    try:
        print(json.dumps(audit(args.run), sort_keys=True, indent=2))
    except (OSError, ValueError, KeyError, TypeError) as exc:
        sys.exit(f"static gap audit failed ({type(exc).__name__})")
