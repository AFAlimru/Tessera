"""Writes src/core/java/BuiltinStates.inc: which vanilla Java model each block state shows, and how
it is turned.

    python tools/java_names/make_states.py <client.jar>

A row is a rule and the blocks that follow it. In a rule "@" is the block's own model name and "$" a
second one ("oak_slab=oak_slab=oak_planks" in the block list; "a=b" when only "@" differs from the
block). Rules, one part per "|":
  facing=east,north;half=bottom,top   the properties and their values
  m half:@,@_top                      m, x, y, u (model, turn about x and y, uvlock), w (weight): the
                                      properties it hangs on, its values for each combination (last fastest)
  a half:@/@ y90,@_top                several models to pick from at random, each with its turn
or, with "*" in front, a multipart block: "conditions:model turn;...", "&" for and, "/" for or.
"""
import collections
import itertools
import json
import os
import re
import sys
import zipfile

jar = zipfile.ZipFile(sys.argv[1])
version = json.loads(jar.read("version.json"))["id"]
START = "assets/minecraft/blockstates/"


def model_name(entry):
    name = entry["model"].removeprefix("minecraft:")
    assert name.startswith("block/"), name
    return name.removeprefix("block/")


def entries(value):
    return value if isinstance(value, list) else [value]


def turned(entry):
    assert set(entry) <= {"model", "x", "y", "uvlock", "weight"}, entry
    out = model_name(entry)
    for key, letter in (("x", "x"), ("y", "y"), ("weight", "w")):
        if entry.get(key):
            out += f" {letter}{entry[key]}"
    return out + (" u" if entry.get("uvlock") else "")


def conditions(when):
    """[{property: value}], any of which must hold."""
    if "OR" in when:
        assert len(when) == 1
        return [c for w in when["OR"] for c in conditions(w)]
    if "AND" in when:
        assert len(when) == 1
        out = [{}]
        for w in when["AND"]:
            joined = []
            for a, b in itertools.product(out, conditions(w)):
                assert all(a.get(k, v) == v for k, v in b.items()), when
                joined.append(a | b)
            out = joined
        return out
    return [{k: str(v).lower() if isinstance(v, bool) else str(v) for k, v in when.items()}]


def multipart(parts):
    out = []
    for part in parts:
        when = "/".join("&".join(f"{k}={v}" for k, v in c.items()) for c in conditions(part["when"])) if "when" in part else ""
        out.append(when + ":" + "/".join(turned(e) for e in entries(part["apply"])))
    return "*" + ";".join(out)


def variants(table):
    states = {}
    for key, value in table.items():
        states[tuple(tuple(p.split("=")) for p in key.split(",")) if key else ()] = entries(value)
    props = [k for k, _ in next(iter(states))]
    values = {p: [] for p in props}
    for state in states:
        assert [k for k, _ in state] == props, table
        for k, v in state:
            if v not in values[k]:
                values[k].append(v)
    combos = list(itertools.product(*values.values()))
    assert len(combos) == len(states), "not every combination is there"
    look = {c: states[tuple(zip(props, c))] for c in combos}

    def column(letter, value):
        """The value in terms of the fewest properties that decide it."""
        for n in range(len(props) + 1):
            for need in itertools.combinations(range(len(props)), n):
                seen = {}
                if all(seen.setdefault(tuple(c[i] for i in need), value(e)) == value(e) for c, e in look.items()):
                    picks = itertools.product(*(values[props[i]] for i in need))
                    return f"{letter} {' '.join(props[i] for i in need)}:{','.join(seen[p] for p in picks)}"

    out = [";".join(f"{p}={','.join(v)}" for p, v in values.items())]
    if any(len(e) > 1 for e in look.values()):
        out.append(column("a", lambda e: "/".join(map(turned, e))))
    else:
        out.append(column("m", lambda e: model_name(e[0])))
        for letter, key in (("x", "x"), ("y", "y"), ("u", "uvlock")):
            if any(e[0].get(key) for e in look.values()):
                out.append(column(letter, lambda e: str(int(e[0].get(key, 0)))))
    return "|".join(out)


def rename(rule, names):
    """The rule with the block's own names put as "@" and "$" (in models only)."""
    def one(text):
        for name, sign in names:
            text = re.sub(rf"(^|[,/:]){re.escape(name)}(?=_|[,/ ]|$)", rf"\g<1>{sign}", text)
        return text
    if rule.startswith("*"):
        return "*" + ";".join(w + ":" + one(m) for w, m in (p.rsplit(":", 1) for p in rule[1:].split(";")))
    head, *columns = rule.split("|")
    return "|".join([head] + [c.split(":")[0] + ":" + one(c.split(":")[1]) if c[0] in "ma" else c for c in columns])


rules = {}
for path in jar.namelist():
    if not path.startswith(START) or not path.endswith(".json"):
        continue
    block = path[len(START):-5]
    data = json.loads(jar.read(path))
    models = {model_name(e) for e in
              (e for v in (data["variants"].values() if "variants" in data else [p["apply"] for p in data["multipart"]]) for e in entries(v))}
    own = lambda n: [m for m in models if m == n or m.startswith(n + "_")]
    # "@": the block's name (without "waxed_": those show the plain block's), else the name most
    # of its models start with.
    plain = re.sub("^(waxed|infested)_", "", block)
    base = block if own(block) else plain if own(plain) else max(models, key=lambda m: (len(own(m)), -len(m)))
    rest = sorted(models - set(own(base)), key=len)
    second = rest[0] if len(rest) == 1 else ""
    rule = variants(data["variants"]) if "variants" in data else multipart(data["multipart"])
    rules[block] = (rule, base, second)

rows = collections.defaultdict(list)
count = collections.Counter(rename(r, [(b, "@"), (s, "$")] if s else [(b, "@")]) for r, b, s in rules.values())
for block, (rule, base, second) in sorted(rules.items()):
    short = rename(rule, [(base, "@")] + ([(second, "$")] if second else []))
    if second and count[short] == 1:
        short, second = rename(rule, [(base, "@")]), ""
    rows[short].append(block + (f"={base}" if base != block or second else "") + (f"={second}" if second else ""))

out = [
    f"// Generated by tools/java_names/make_states.py from the block states of Java {version}. Do not edit.",
    "// rule, the blocks that follow it (the script explains both)",
]
for rule, blocks in sorted(rows.items(), key=lambda r: (-len(r[1]), r[0])):
    out.append(f'{{"{rule}",\n "{" ".join(blocks)}"}},')
target = os.path.join(os.path.dirname(__file__), "../../src/core/java/BuiltinStates.inc")
with open(target, "w", encoding="utf-8", newline="\n") as f:
    f.write("\n".join(out) + "\n")
print(len(rules), "blocks in", len(rows), "rows,", sum(map(len, out)), "characters")
