#!/usr/bin/env python3
"""Convert the built-in cab descriptions (*.ron, copied from the Rust game's
assets/cabs/<id>/cab.ron) into C++ tables (cab_data.h) for the train core.

Only the RON subset used by the cab files is parsed: structs/tuples with
`key: value` fields, lists, strings, numbers, booleans, bare identifiers and
`Some(x)` / `None`.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
CAB_DIR = os.path.normpath(os.path.join(HERE, "..", "..", "assets", "cabs"))
OUT = os.path.normpath(os.path.join(HERE, "..", "cab_data.h"))
IDS = ["hst", "class66", "class158", "class390", "class08"]


class Parser:
    def __init__(self, text):
        self.s = text
        self.i = 0
        self.n = len(text)

    def ws(self):
        while self.i < self.n:
            c = self.s[self.i]
            if c in " \t\r\n,":
                self.i += 1
            elif self.s.startswith("//", self.i):
                j = self.s.find("\n", self.i)
                self.i = self.n if j < 0 else j + 1
            else:
                break

    def peek(self):
        self.ws()
        return self.s[self.i] if self.i < self.n else ""

    def value(self):
        c = self.peek()
        if c == "(":
            return self.tuple_or_dict()
        if c == "[":
            self.i += 1
            out = []
            while True:
                c = self.peek()
                if c == "]":
                    self.i += 1
                    return out
                if c == "":
                    raise ValueError("unterminated list")
                out.append(self.value())
                if self.peek() == ",":
                    self.i += 1
        if c == '"':
            self.i += 1
            out = []
            while self.i < self.n and self.s[self.i] != '"':
                if self.s[self.i] == "\\":
                    self.i += 1
                out.append(self.s[self.i])
                self.i += 1
            self.i += 1
            return "".join(out)
        if c == "-" or c.isdigit():
            j = self.i
            self.i += 1
            while self.i < self.n and (self.s[self.i].isdigit() or self.s[self.i] in ".eE+-"):
                self.i += 1
            t = self.s[j:self.i]
            return float(t) if any(ch in t for ch in ".eE") else int(t)
        # identifier
        j = self.i
        while self.i < self.n and (self.s[self.i].isalnum() or self.s[self.i] in "_"):
            self.i += 1
        ident = self.s[j:self.i]
        if ident == "true":
            return True
        if ident == "false":
            return False
        if ident == "Some":
            assert self.peek() == "("
            v = self.tuple_or_dict()
            if isinstance(v, dict) and set(v.keys()) == {"0"}:
                v = v["0"]
            if isinstance(v, list) and len(v) == 1:
                v = v[0]
            return v
        if ident == "None":
            return None
        if self.peek() == "(":
            # enum tuple variant e.g. Green, or Type(...) -> take payload
            v = self.tuple_or_dict()
            return v
        return ident

    def tuple_or_dict(self):
        assert self.peek() == "("
        self.i += 1
        items = []
        is_dict = False
        # look ahead for `key:`
        save = self.i
        self.ws()
        if self.peek() == ")":
            self.i += 1
            return {}
        k = self.peek()
        if k.isalpha() or k == "_":
            j = self.i
            while j < self.n and (self.s[j].isalnum() or self.s[j] in "_"):
                j += 1
            m = j
            while m < self.n and self.s[m] in " \t":
                m += 1
            if m < self.n and self.s[m] == ":":
                is_dict = True
        self.i = save
        if is_dict:
            out = {}
            while True:
                c = self.peek()
                if c == ")":
                    self.i += 1
                    return out
                if c == "":
                    raise ValueError("unterminated struct")
                j = self.i
                while self.i < self.n and (self.s[self.i].isalnum() or self.s[self.i] in "_"):
                    self.i += 1
                key = self.s[j:self.i]
                assert self.peek() == ":", key
                self.i += 1
                out[key] = self.value()
                if self.peek() == ",":
                    self.i += 1
        else:
            while True:
                c = self.peek()
                if c == ")":
                    self.i += 1
                    return items
                if c == "":
                    raise ValueError("unterminated tuple")
                items.append(self.value())
                if self.peek() == ",":
                    self.i += 1

    def parse(self):
        v = self.value()
        return v


def num(v, default=0.0):
    if v is None:
        return default
    try:
        return float(v)
    except (TypeError, ValueError):
        return default


def vec3(v, default=(0.0, 0.0, 0.0)):
    if isinstance(v, (list, tuple)) and len(v) >= 3:
        return (num(v[0]), num(v[1]), num(v[2]))
    if isinstance(v, dict) and "0" in v and "1" in v and "2" in v:
        return (num(v["0"]), num(v["1"]), num(v["2"]))
    return default


def vec2(v, default=(0.0, 0.0)):
    if isinstance(v, (list, tuple)) and len(v) >= 2:
        return (num(v[0]), num(v[1]))
    if isinstance(v, dict) and "0" in v and "1" in v:
        return (num(v["0"]), num(v["1"]))
    return default


def s(v, default=""):
    return v if isinstance(v, str) else default


def cstr(v):
    return '"' + s(v).replace("\\", "\\\\").replace('"', '\\"') + '"'


def emit(d):
    L = []
    L.append("// Generated by godot/trains/native/tools/gen_cabs.py from godot/trains/assets/cabs/*.ron. Do not edit.")
    L.append("#pragma once")
    L.append("")
    L.append("namespace cabdata {")
    L.append("struct Mat { const char* name; float r, g, b, roughness, metallic, emissive, opacity; bool unlit; };")
    L.append("struct Part {")
    L.append("  const char* mesh; float pos[3]; float to[3]; float size[3]; float radius, radius2, height, arc_deg;")
    L.append("  float rot[3]; bool panel; float panel_pos[2]; float panel_offset;")
    L.append("  const char* material; const char* texture; const char* text; float text_color[3]; float bg_color[3]; float bg_alpha; float font_scale;")
    L.append("};")
    L.append("struct Light { float pos[3]; float color[3]; float intensity, range, radius; };")
    L.append("struct Dial { const char* key; const char* label; const char* label_left; const char* label_right;")
    L.append("  int value; int value2; bool has_value2; bool panel; float panel_pos[2]; float panel_offset;")
    L.append("  float radius, min, max, minor_step, major_step, from_deg, to_deg; const char* unit; int decimals; const char* face_style; };")
    L.append("struct Lever { const char* key; float pivot[3]; float handle_size[3]; float knob_radius, base_radius, base_height;")
    L.append("  const char* material; const char* knob_material; float sweep_deg; const char* axis; bool panel; float panel_pos[2]; float panel_offset; };")
    L.append("struct Lamp { int kind; bool panel; float panel_pos[2]; float panel_offset; float radius; };")
    L.append("struct Readout { const char* label; int value; const char* unit; float x, y, width, font_size; float color[3]; };")
    L.append("struct Def { const char* id; const char* title; float eye_point[3]; float start_direction[3]; float rotation_limit[3];")
    L.append("  const Mat* mats; int mat_count; const Part* parts; int part_count; const Light* lights; int light_count;")
    L.append("  const Dial* dials; int dial_count; const Lever* levers; int lever_count; const Lamp* lamps; int lamp_count;")
    L.append("  const Readout* readouts; int readout_count; };")
    L.append("")
    # value enum names
    values = []
    for cid in IDS:
        d = dmap[cid]
        for dl in d["dials"]:
            for k in ("value", "value2"):
                if k in dl and dl[k] is not None and s(dl[k]) not in values:
                    values.append(s(dl[k]))
        for r in d["readouts"]:
            if s(r.get("value")) not in values:
                values.append(s(r.get("value")))
    L.append("enum Value { " + ", ".join("Val_" + v for v in values if v) + ", Val_None };")
    L.append("inline int value_from_name(const char* n) {")
    for v in values:
        if v:
            L.append(f'  if (std::strcmp(n, "{v}") == 0) return Val_{v};')
    L.append("  return Val_None;")
    L.append("}")
    L.append("")
    for cid in IDS:
        d = dmap[cid]
        mats = d["materials"]
        L.append(f"static const Mat {cid}_mats[] = {{")
        for m in mats:
            c = vec3(m.get("color"), (0.5, 0.5, 0.5))
            L.append(
                f'  {{ {cstr(m.get("name"))}, {c[0]:.4f}f, {c[1]:.4f}f, {c[2]:.4f}f, {num(m.get("roughness"), 0.6):.3f}f, '
                f'{num(m.get("metallic"), 0.0):.3f}f, {num(m.get("emissive"), 0.0):.3f}f, {num(m.get("opacity"), 1.0):.3f}f, '
                f'{"true" if m.get("unlit") else "false"} }},'
            )
        L.append("};")
        L.append(f"static const Part {cid}_parts[] = {{")
        for p in d["parts"]:
            pos = vec3(p.get("pos"))
            to = vec3(p.get("to"))
            size = vec3(p.get("size"))
            rot = vec3(p.get("rotation_deg"))
            pp = vec2(p.get("panel_pos"))
            tc = vec3(p.get("text_color"), (1, 1, 1))
            bc = vec3(p.get("bg_color"), (0.05, 0.05, 0.05))
            L.append(
                f'  {{ {cstr(p.get("mesh"))}, {{{pos[0]:.4f}f, {pos[1]:.4f}f, {pos[2]:.4f}f}}, {{{to[0]:.4f}f, {to[1]:.4f}f, {to[2]:.4f}f}}, '
                f'{{{size[0]:.4f}f, {size[1]:.4f}f, {size[2]:.4f}f}}, {num(p.get("radius")):.4f}f, {num(p.get("radius2")):.4f}f, '
                f'{num(p.get("height")):.4f}f, {num(p.get("arc_deg"), 360.0):.4f}f, {{{rot[0]:.3f}f, {rot[1]:.3f}f, {rot[2]:.3f}f}}, '
                f'{"true" if p.get("panel") else "false"}, {{{pp[0]:.4f}f, {pp[1]:.4f}f}}, {num(p.get("panel_offset")):.4f}f, '
                f'{cstr(p.get("material"))}, {cstr(p.get("texture"))}, {cstr(p.get("text"))}, '
                f'{{{tc[0]:.3f}f, {tc[1]:.3f}f, {tc[2]:.3f}f}}, {{{bc[0]:.3f}f, {bc[1]:.3f}f, {bc[2]:.3f}f}}, '
                f'{num(p.get("bg_alpha"), 1.0):.3f}f, {num(p.get("font_scale"), 1.0):.3f}f }},'
            )
        L.append("};")
        L.append(f"static const Light {cid}_lights[] = {{")
        for li in d["lights"]:
            pos = vec3(li.get("pos"))
            c = vec3(li.get("color"), (1, 1, 1))
            L.append(
                f'  {{ {{{pos[0]:.3f}f, {pos[1]:.3f}f, {pos[2]:.3f}f}}, {{{c[0]:.3f}f, {c[1]:.3f}f, {c[2]:.3f}f}}, '
                f'{num(li.get("intensity")):.2f}f, {num(li.get("range"), 4.0):.2f}f, {num(li.get("radius"), 0.1):.3f}f }},'
            )
        L.append("};")
        L.append(f"static const Dial {cid}_dials[] = {{")
        for dl in d["dials"]:
            pp = vec2(dl.get("panel_pos")) if dl.get("panel_pos") is not None else vec2(dl.get("pos"))
            po = dl.get("panel_offset")
            if po is None:
                po = 0.0 if dl.get("panel_pos") is not None else vec3(dl.get("pos"))[2]
            v2 = dl.get("value2")
            L.append(
                f'  {{ {cstr(dl.get("key"))}, {cstr(dl.get("label"))}, {cstr(dl.get("label_left"))}, {cstr(dl.get("label_right"))}, '
                f'value_from_name({cstr(dl.get("value"))}), value_from_name({cstr(v2)}), {"true" if v2 is not None else "false"}, '
                f'{"true" if dl.get("panel") else "false"}, {{{pp[0]:.4f}f, {pp[1]:.4f}f}}, {num(po):.4f}f, '
                f'{num(dl.get("radius"), 0.08):.4f}f, {num(dl.get("min")):.3f}f, {num(dl.get("max"), 100.0):.3f}f, '
                f'{num(dl.get("minor_step"), 1.0):.3f}f, {num(dl.get("major_step"), 5.0):.3f}f, {num(dl.get("from_deg"), 225.0):.2f}f, '
                f'{num(dl.get("to_deg"), 135.0):.2f}f, {cstr(dl.get("unit"))}, {int(num(dl.get("decimals"), 0))}, {cstr(dl.get("face_style"))} }},'
            )
        L.append("};")
        L.append(f"static const Lever {cid}_levers[] = {{")
        for lv in d["levers"]:
            pv = vec3(lv.get("pivot"))
            hs = vec3(lv.get("handle_size"), (0.03, 0.2, 0.03))
            pp = vec2(lv.get("panel_pos")) if lv.get("panel_pos") is not None else vec2(lv.get("pos"))
            L.append(
                f'  {{ {cstr(lv.get("key"))}, {{{pv[0]:.4f}f, {pv[1]:.4f}f, {pv[2]:.4f}f}}, {{{hs[0]:.4f}f, {hs[1]:.4f}f, {hs[2]:.4f}f}}, '
                f'{num(lv.get("knob_radius"), 0.03):.4f}f, {num(lv.get("base_radius"), 0.05):.4f}f, {num(lv.get("base_height"), 0.03):.4f}f, '
                f'{cstr(lv.get("material"))}, {cstr(lv.get("knob_material"))}, {num(lv.get("sweep_deg"), 55.0):.2f}f, {cstr(lv.get("axis"))}, '
                f'{"true" if lv.get("panel") else "false"}, {{{pp[0]:.4f}f, {pp[1]:.4f}f}}, {num(lv.get("panel_offset")):.4f}f }},'
            )
        L.append("};")
        L.append(f"static const Lamp {cid}_lamps[] = {{")
        for lp in d["lamps"]:
            pp = vec2(lp.get("panel_pos")) if lp.get("panel_pos") is not None else vec2(lp.get("pos"))
            lpo = lp.get("panel_offset")
            if lpo is None:
                lpo = 0.0 if lp.get("panel_pos") is not None else vec3(lp.get("pos"))[2]
            L.append(
                f'  {{ {["Green", "Caution", "Danger", "Aws"].index(s(lp.get("kind"), "Green")) if s(lp.get("kind")) in ["Green", "Caution", "Danger", "Aws"] else 0}, {"true" if lp.get("panel") else "false"}, '
                f'{{{pp[0]:.4f}f, {pp[1]:.4f}f}}, {num(lpo):.4f}f, {num(lp.get("radius"), 0.016):.4f}f }},'
            )
        L.append("};")
        L.append(f"static const Readout {cid}_readouts[] = {{")
        for r in d["readouts"]:
            c = vec3(r.get("color"), (1, 1, 1))
            L.append(
                f'  {{ {cstr(r.get("label"))}, value_from_name({cstr(r.get("value"))}), {cstr(r.get("unit"))}, '
                f'{num(r.get("x")):.3f}f, {num(r.get("y")):.3f}f, {num(r.get("width")):.3f}f, {num(r.get("font_size"), 14.0):.3f}f, '
                f'{{{c[0]:.3f}f, {c[1]:.3f}f, {c[2]:.3f}f}} }},'
            )
        L.append("};")
        ep = vec3(d.get("eye_point"), (0, 3.0, 0))
        sd = vec3(d.get("start_direction"))
        rl = vec3(d.get("rotation_limit"), (35, 70, 0))
        L.append(
            f'static const Def {cid} = {{ {cstr(d.get("id", cid))}, {cstr(d.get("title"))}, '
            f'{{{ep[0]:.4f}f, {ep[1]:.4f}f, {ep[2]:.4f}f}}, {{{sd[0]:.3f}f, {sd[1]:.3f}f, {sd[2]:.3f}f}}, {{{rl[0]:.3f}f, {rl[1]:.3f}f, {rl[2]:.3f}f}}, '
            f'{cid}_mats, (int)(sizeof({cid}_mats)/sizeof({cid}_mats[0])), {cid}_parts, (int)(sizeof({cid}_parts)/sizeof({cid}_parts[0])), '
            f'{cid}_lights, (int)(sizeof({cid}_lights)/sizeof({cid}_lights[0])), {cid}_dials, (int)(sizeof({cid}_dials)/sizeof({cid}_dials[0])), '
            f'{cid}_levers, (int)(sizeof({cid}_levers)/sizeof({cid}_levers[0])), {cid}_lamps, (int)(sizeof({cid}_lamps)/sizeof({cid}_lamps[0])), '
            f'{cid}_readouts, (int)(sizeof({cid}_readouts)/sizeof({cid}_readouts[0])) }};'
        )
        L.append("")
    L.append("inline const Def* find(const char* id) {")
    for cid in IDS:
        L.append(f'  if (std::strcmp(id, "{cid}") == 0) return &{cid};')
    L.append("  return nullptr;")
    L.append("}")
    L.append("} // namespace cabdata")
    return "\n".join(L) + "\n"


dmap = {}
for cid in IDS:
    path = os.path.join(CAB_DIR, cid + ".ron")
    with open(path, "r", encoding="utf-8") as f:
        d = Parser(f.read()).parse()
    if isinstance(d, dict) and set(d.keys()) == {"0"}:
        d = d["0"]
    dmap[cid] = d

with open(OUT, "w", encoding="utf-8") as f:
    f.write("#include <cstring>\n" + emit(dmap))
print("wrote", OUT, {k: len(v["parts"]) for k, v in dmap.items()})
