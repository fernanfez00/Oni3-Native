#!/usr/bin/env python3
"""Parser del FX 2.0 binario (magic 0xFEFF0901) embebido en Oni3.exe.

    python tools/oni3_fx_parse.py inputs/Oni3.exe             # resumen
    python tools/oni3_fx_parse.py inputs/Oni3.exe --dump DIR  # vuelca cada shader a DIR

Formato (ingenieria inversa del blob, contrastado con d3dx9 de Wine):
  u32 magic, u32 off ; base = inicio+8 ; cabecera en base+off:
  u32 n_params, n_techniques, unknown, n_objects
  params:     n * (type_off, value_off, flags, n_annotations)   [offsets relativos a base]
  techniques: (name_off, n_ann, n_pass) ; passes: (name_off, n_ann, n_states)
  states:     (operation, index, type_off, value_off)
  shaders:    se localizan por escaneo: [u32 id][u32 size][bytecode D3D9 ... 0x0000FFFF]
              vsArray -> ids 11..30, psArray -> ids 31..63
"""
import argparse, struct, sys
from pathlib import Path

FX_OFFSET = 0x311A30
FX_SIZE = 0xC1A0
TYPES = {0: "void", 1: "bool", 2: "int", 3: "float", 4: "string", 5: "texture", 6: "texture1d",
         7: "texture2d", 8: "texture3d", 9: "texturecube", 10: "sampler", 11: "sampler1d",
         12: "sampler2d", 13: "sampler3d", 14: "samplercube", 15: "pixelshader", 16: "vertexshader"}
CLASSES = {0: "scalar", 1: "vector", 2: "matrix_rows", 3: "matrix_cols", 4: "object", 5: "struct"}
REGSETS = ("bool", "int4", "float4", "sampler")


def ctab(code):
    """Constantes de la CTAB de un shader D3D9: [(nombre, set, registro, cuenta)]."""
    i = code.find(b"CTAB")
    if i < 0:
        return []
    base = i + 4
    n, off = struct.unpack_from("<II", code, base + 12)
    out = []
    for k in range(n):
        name, rset, reg, cnt, _ = struct.unpack_from("<I4H", code, base + off + 20 * k)
        out.append((code[base + name:].split(b"\0")[0].decode("latin1"),
                    REGSETS[rset] if rset < 4 else rset, reg, cnt))
    return out


class FX:
    def __init__(self, blob):
        self.b = blob
        magic, off = struct.unpack_from("<II", blob, 0)
        if magic != 0xFEFF0901:
            raise ValueError("no es FX 2.0 (magic %08x)" % magic)
        self.base = 8
        self.pos = self.base + off

    def u32(self, p):
        return struct.unpack_from("<I", self.b, p)[0]

    def take(self, n=1):
        v = struct.unpack_from("<%dI" % n, self.b, self.pos)
        self.pos += 4 * n
        return v if n > 1 else v[0]

    def string(self, off):
        p = self.base + off
        n = self.u32(p)
        return self.b[p + 4:p + 4 + n].split(b"\0")[0].decode("latin1")

    def typedesc(self, off):
        p = self.base + off
        t, c, name, sem, elems = struct.unpack_from("<5I", self.b, p)
        d = dict(type=TYPES.get(t, t), cls=CLASSES.get(c, c), name=self.string(name) if name else "",
                 semantic=self.string(sem) if sem else "", elements=elems, rows=0, cols=0)
        if c in (0, 1, 2, 3):
            d["rows"], d["cols"] = struct.unpack_from("<2I", self.b, p + 20)
        return d

    def scan_shaders(self):
        b, objs = self.b, []
        for p in range(8, len(b) - 12, 4):
            size, tok = struct.unpack_from("<2I", b, p)
            if ((tok >> 16) in (0xFFFE, 0xFFFF) and 8 < size < 16384 and p + 4 + size <= len(b)
                    and struct.unpack_from("<I", b, p + 4 + size - 4)[0] == 0xFFFF):
                code = b[p + 4:p + 4 + size]
                objs.append(dict(id=struct.unpack_from("<I", b, p - 4)[0], size=size,
                                 kind="vs" if tok >> 16 == 0xFFFE else "ps",
                                 version="%d_%d" % ((tok >> 8) & 0xFF, tok & 0xFF),
                                 data=code, constants=ctab(code)))
        return objs

    def parse(self):
        np_, nt, unk, no = self.take(4)
        self.counts = (np_, nt, unk, no)
        headers = [self.take(4) for _ in range(np_)]
        self.params = []
        for toff, voff, flags, nann in headers:
            d = self.typedesc(toff)
            d.update(value_off=voff, flags=flags, ann=nann)
            self.pos += 8 * nann
            self.params.append(d)
        self.techniques = []
        for _ in range(nt):
            name, nann, npass = self.take(3)
            self.pos += 8 * nann
            t = dict(name=self.string(name), passes=[])
            for _ in range(npass):
                pname, pann, nst = self.take(3)
                self.pos += 8 * pann
                p = dict(name=self.string(pname) if pname else "", states=[])
                for _ in range(nst):
                    op, idx, toff, voff = self.take(4)
                    p["states"].append(dict(op=op, index=idx, type_off=toff, value_off=voff))
                t["passes"].append(p)
            self.techniques.append(t)
        self.objects = self.scan_shaders()
        return self


def load(exe):
    d = Path(exe).read_bytes()
    return FX(d[FX_OFFSET:FX_OFFSET + FX_SIZE])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("exe")
    ap.add_argument("--dump")
    a = ap.parse_args()
    fx = load(a.exe).parse()
    print("params/techniques/unknown/objects:", fx.counts)
    for i, p in enumerate(fx.params):
        print(f"param {i:2d} {p['name']:24s} {p['type']:12s} {p['cls']:11s} rows={p['rows']} cols={p['cols']} "
              f"elems={p['elements']} value_off={p['value_off']:#x}")
    for t in fx.techniques:
        print("technique", t["name"], [(p["name"], len(p["states"])) for p in t["passes"]])
        for p in t["passes"]:
            for s in p["states"]:
                print("   state", s)
    vs = [o for o in fx.objects if o["kind"] == "vs"]
    ps = [o for o in fx.objects if o["kind"] == "ps"]
    print(f"shaders: {len(vs)} vs {sorted({o['version'] for o in vs})} + {len(ps)} ps "
          f"{sorted({o['version'] for o in ps})} | ids {min(o['id'] for o in fx.objects)}..{max(o['id'] for o in fx.objects)}")
    regs = {}
    for o in fx.objects:
        for n, st, r, c in o["constants"]:
            regs.setdefault(n, set()).add((o["kind"], st, r, c))
    for n in sorted(regs):
        print("  const", n, sorted(regs[n])[:3], "..." if len(regs[n]) > 3 else "")
    if a.dump:
        out = Path(a.dump)
        out.mkdir(parents=True, exist_ok=True)
        for o in fx.objects:
            (out / f"{o['kind']}{o['version']}_id{o['id']:02d}.bin").write_bytes(o["data"])
        print("volcado en", out)


if __name__ == "__main__":
    sys.exit(main())
