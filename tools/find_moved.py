# After a DCS update: where the code ILARTS depends on went. Finds every code fingerprint of the newest supported
# build (src/compat/sigs_<build>.inc) in the installed DCS, and from those places, the calls and globals inside them
# and the vtables they list, proposes the new build's row for tools/dcs_builds.py.
#
#   python tools/find_moved.py ["C:\Program Files\Eagle Dynamics\DCS World"]
#
# A fingerprint is searched with its rel32 / RIP-relative displacements and relocated bytes as wildcards: found once
# = the same code at a new place (MOVED, or SAME when it did not move). NONE or AMBIGUOUS needs a look by hand
# (docs/DEVELOPMENT.md, "DCS compatibility check"), and so does every field printed as None. DCS.exe is packed: its
# addresses come from the first run's log (COMPAT lines). Needs: pip install pefile capstone
import collections
import importlib.util
import os
import re
import struct
import sys

import capstone
import pefile

HERE = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location('dcs_builds', os.path.join(HERE, 'dcs_builds.py'))
dcs_builds = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(dcs_builds)
_spec = importlib.util.spec_from_file_location('gen_compat', os.path.join(HERE, 'gen_compat.py'))
gen_compat = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(gen_compat)

_args = sys.argv[1:]
OLD = list(dcs_builds.BUILDS)[-1]   # --from <build>: start from another supported build (a check of this tool)
if '--from' in _args:
    i = _args.index('--from')
    OLD = _args[i + 1]
    del _args[i:i + 2]
DCS = _args[0] if _args else r'C:\Program Files\Eagle Dynamics\DCS World'
OLDA = dcs_builds.BUILDS[OLD]
MODULE_OF = {f: m for f, m, _ in dcs_builds.FIELDS}
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
md.detail = True
# Fields that are exports (found by name in any build).
EXPORTS = {
    'ngParse': '?ParseMT2@NGModelLodsMT@model@@UEAAXAEAVModelInstance@Graphics@@IPEAPEBUCollectionInfo@render@@QEB_NPEAPEAV?$vector@'
               'PEAUISceneRenderable@render@@V?$allocator@PEAUISceneRenderable@render@@@ed@@@ed@@AEAUILightProbeSampler@6@AEBV?$wPosition3@M@@@Z',
    'gcSetCloud': '?setCloudVolumeTransform@ContextBase@GraphicsCore@@QEAAXAEBVVec3f@osg@@0@Z',
    'gcUpdate': '?updateBuffers@ContextBase@GraphicsCore@@QEAAXH@Z',
    'gvCollect': '?collectRenderables@GraphSceneObject@Graphics@@UEAAXIPEAPEBUCollectionInfo@render@@QEB_NPEAPEAV?$vector@'
                 'PEAUISceneRenderable@render@@V?$allocator@PEAUISceneRenderable@render@@@ed@@@ed@@AEAUILightProbeSampler@4@@Z',
    'enRopeVtbl': '??_7SplineRopeParsable@enlight@@6B@',
    'enExpOff': '?getCloudVolumeOffset@CloudsModule@render@@QEBA?AVVec3f@osg@@XZ',
    'enExpScale': '?getCloudVolumeScale@CloudsModule@render@@QEBA?AVVec3f@osg@@XZ',
    'enCloudsRef': '?clouds@enlight@@3AEAVClouds@1@EA',
    'spStarDraw': '?draw@StarMaterial@Graphics@@QEAAXAEBUStarObject@2@@Z',
    'fxRainDraw': '?draw@Rain@Effects@@QEAAXMMMAEBVVec3d@osg@@AEBVVec3f@4@AEBVMatrixf@4@2_N@Z',
    'trShipPosition': '?Position@woShip@@UEAAAEBV?$wPosition3@M@@N@Z',
    'edShapePosition': '?getObjectPosition@viObjectShape@@UEBA?AVMatrixd@osg@@XZ',
}


def load_sigs():
    src = open(os.path.join(HERE, '..', 'src', 'compat', dcs_builds.tag(OLD) + '.inc'), encoding='utf-8').read()
    arrays = {m.group(1): [int(x, 16) for x in m.group(2).split(',') if x.strip()]
              for m in re.finditer(r'const (?:unsigned char|uint32_t) (k[BMP]\d+)\[\] = \{([^}]*)\};', src)}
    sigs = []
    for m in re.finditer(r'\{L"([^"]+)", SigKind::(\w+), (0x[0-9A-F]+|0), (nullptr|"[^"]*"), (\w+), (\w+), (\w+), (\d+), "([^"]*)"\}', src):
        mod, kind, rva, exp, b, mk, p, n, why = m.groups()
        sigs.append(dict(mod=mod, kind=kind, rva=int(rva, 16), exp=None if exp == 'nullptr' else exp.strip('"'),
                         b=arrays.get(b), m=arrays.get(mk), p=arrays.get(p), n=int(n), why=why))
    return sigs


class Mod:
    def __init__(self, name):
        self.pe = pefile.PE(os.path.join(DCS, 'bin', name))
        self.img = self.pe.get_memory_mapped_image()
        self.base = self.pe.OPTIONAL_HEADER.ImageBase
        self.exports = {}
        if hasattr(self.pe, 'DIRECTORY_ENTRY_EXPORT'):
            for e in self.pe.DIRECTORY_ENTRY_EXPORT.symbols:
                if e.name:
                    self.exports[e.name.decode()] = e.address
        t = next(s for s in self.pe.sections if s.Name.rstrip(b'\0') == b'.text')
        self.text = (t.VirtualAddress, t.Misc_VirtualSize)

    def version(self):
        for fi in getattr(self.pe, 'FileInfo', []) or []:
            for e in fi:
                for st in getattr(e, 'StringTable', []) or []:
                    v = st.entries.get(b'FileVersion')
                    if v:
                        return v.decode().replace(', ', '.').strip()
        return '?'


MODS = {}


def mod(name):
    if name not in MODS:
        MODS[name] = Mod(name)
    return MODS[name]


def pattern(code, rva, mask):
    """Code bytes with wildcards; the rel operands as (offset in code, old target, old end of instruction)."""
    pat = [b if mask[i] else None for i, b in enumerate(code)]
    rels = []
    for ins in md.disasm(bytes(code), rva):
        o = ins.address - rva
        if ins.bytes[0] in (0xE8, 0xE9) or (ins.bytes[0] == 0x0F and 0x80 <= ins.bytes[1] <= 0x8F and ins.size >= 6):
            d = o + ins.size - 4
            pat[d:d + 4] = [None] * 4
            rels.append((d, ins.operands[0].imm, ins.address + ins.size))
        for op in ins.operands:
            if op.type == capstone.x86.X86_OP_MEM and op.mem.base == capstone.x86.X86_REG_RIP:
                d = o + ins.disp_offset
                pat[d:d + 4] = [None] * 4
                rels.append((d, ins.address + ins.size + op.mem.disp, ins.address + ins.size))
    return pat, rels


def search(m, pat):
    va, size = m.text
    data = bytes(m.img[va:va + size])
    best, start = (0, 0), 0
    for i, b in enumerate(pat + [None]):
        if b is None:
            if i - start > best[1] - best[0]:
                best = (start, i)
            start = i + 1
    a0, a1 = best
    anchor = bytes(pat[a0:a1])
    hits, i = [], data.find(anchor)
    while i >= 0:
        s = i - a0
        if s >= 0 and all(p is None or data[s + k] == p for k, p in enumerate(pat)):
            hits.append(va + s)
        i = data.find(anchor, i + 1)
    return hits


def main():
    sigs = load_sigs()
    new = {}            # field -> new rva
    ranges = []         # (module, old start, old end, delta) of the fingerprints found once
    targets = collections.defaultdict(set)   # (module, old) -> {new}
    print('Fingerprints of %s in %s:' % (OLD, DCS))
    for s in sigs:
        if s['kind'] == 'Ptrs':
            continue
        m = mod(s['mod'])
        if s['kind'] == 'Export':
            hit = m.exports.get(s['exp'])
            field = next((f for f, name in EXPORTS.items() if name == s['exp'] and MODULE_OF[f] == s['mod']), None)
            old = OLDA[field] if field else 0
            pat, rels = pattern(s['b'], old, s['m'])
            same = hit is not None and hit in search(m, pat)
            print('  %-7s %-18s %s -> +0x%X  %s' % ('EXPORT' if same else 'EXPORT?', s['mod'], s['exp'][:50], hit or 0, s['why']))
            if same and field:   # its calls and globals, as for code found once
                ranges.append((s['mod'], old, old + s['n'], hit - old))
                for d, tgt, end in rels:
                    disp = int.from_bytes(bytes(m.img[hit + d:hit + d + 4]), 'little', signed=True)
                    targets[(s['mod'], tgt)].add(hit + (end - old) + disp)
            continue
        old = s['rva']
        pat, rels = pattern(s['b'], old, s['m'])
        hits = search(m, pat)
        same = old in hits
        tag = 'SAME' if same and len(hits) <= 1 else 'MOVED' if len(hits) == 1 else 'AMBIG%d' % len(hits) if hits else 'NONE'
        if same and len(hits) > 1:
            hits = [old]
            tag = 'SAME'
        print('  %-7s %-18s +0x%X -> %s  %s' % (tag, s['mod'], old, ', '.join('+0x%X' % h for h in hits[:3]), s['why']))
        if len(hits) == 1:
            h = hits[0]
            ranges.append((s['mod'], old, old + s['n'], h - old))
            for d, tgt, end in rels:
                disp = int.from_bytes(bytes(m.img[h + d:h + d + 4]), 'little', signed=True)
                targets[(s['mod'], tgt)].add(h + (end - old) + disp)
    # fields: inside a fingerprint found once, or a call / global target of one
    for f, mo, _ in dcs_builds.FIELDS:
        v = OLDA[f]
        for rm, a, b, delta in ranges:
            if rm == mo and a <= v < b:
                new[f] = v + delta
        t = targets.get((mo, v))
        if f not in new and t and len(t) == 1:
            new[f] = next(iter(t))
    # exported fields: by name
    for f, name in EXPORTS.items():
        e = mod(MODULE_OF[f]).exports.get(name)
        if e is not None:
            new[f] = e
    # vtables: the slots that point into code found above must point to where that code went; the other slots
    # (destructors and the like) are not compared. A unique place = the vtable.
    ptr_field = {}   # (module, old rva) -> (field, delta) of the gen_compat sites that are vtables
    for smod, kind, where, _, _ in gen_compat.SITES:
        if kind == 'ptrs':
            name, delta = where if isinstance(where, tuple) else (where, 0)
            ptr_field[(smod, dcs_builds.addr(OLD, where))] = (name, delta)
    for s in sigs:
        if s['kind'] != 'Ptrs':
            continue
        m = mod(s['mod'])
        img = bytes(m.img)

        def moved(rva):
            for rm, a, b, delta in ranges:
                if rm == s['mod'] and a <= rva < b:
                    return rva + delta
            t = targets.get((s['mod'], rva))
            if t and len(t) == 1:
                return next(iter(t))
            for f, name in EXPORTS.items():
                if MODULE_OF[f] == s['mod'] and OLDA[f] == rva and f in new:
                    return new[f]
            return None
        want = [moved(r) for r in s['p']]
        known = [(k, w) for k, w in enumerate(want) if w is not None]
        cands = set()
        if known:
            k0, w0 = known[0]
            q = struct.pack('<Q', m.base + w0)
            i = img.find(q)
            while i >= 0:
                start = i - 8 * k0
                if all(img[start + 8 * k:start + 8 * k + 8] == struct.pack('<Q', m.base + w) for k, w in known):
                    cands.add(start)
                i = img.find(q, i + 1)
        how = '%d of %d slots known' % (len(known), len(want))
        if not cands:
            # None of its slots is in code found above: the same vtable when every slot still holds the old address
            # (nothing it points to moved; 2.9.33's SceneManagerRenderGraph).
            q = b''.join(struct.pack('<Q', m.base + r) for r in s['p'])
            i = img.find(q)
            while i >= 0:
                cands.add(i)
                i = img.find(q, i + 1)
            how += '; every slot as before' if cands else ''
        hit = next(iter(cands)) if len(cands) == 1 else None
        print('  %-7s %-18s +0x%X -> %s  (%s)  %s' % (
            'VTABLE', s['mod'], s['rva'], '+0x%X' % hit if hit is not None else 'not found' if not cands else 'AMBIGUOUS',
            how, s['why']))
        if hit is not None and (s['mod'], s['rva']) in ptr_field:
            name, delta = ptr_field[(s['mod'], s['rva'])]
            new[name] = hit - delta
            for f, mo, _ in dcs_builds.FIELDS:   # a slot that is a field of its own (a destructor checked as a sanity test)
                for k in range(s['n']):
                    if mo == s['mod'] and f not in new and OLDA[f] == s['p'][k] and want[k] is None:
                        new[f] = int.from_bytes(img[hit + 8 * k:hit + 8 * k + 8], 'little') - m.base
    # Fields no fingerprint covers (a call site the code checks itself, a global no fingerprint reads): when the
    # nearest found fields of the same module below and above it moved by the same amount, it most likely did too
    # (only one of them: when it is within 0x100 bytes, e.g. enSide beside enImpl). Printed with a note: check each by
    # hand (the code around it in the old build's .inc, or the old DLLs).
    guessed = set()
    for f, mo, _ in dcs_builds.FIELDS:
        if f in new or mo == 'DCS.exe':
            continue
        v = OLDA[f]
        found = [(OLDA[g], new[g] - OLDA[g]) for g, gm, _ in dcs_builds.FIELDS if gm == mo and g in new]
        below = max((x for x in found if x[0] < v), default=None)
        above = min((x for x in found if x[0] > v), default=None)
        if below and above and below[1] == above[1]:
            new[f] = v + below[1]
            guessed.add(f)
        elif below and not above and v - below[0] <= 0x100:
            new[f] = v + below[1]
            guessed.add(f)
        elif above and not below and above[0] - v <= 0x100:
            new[f] = v + above[1]
            guessed.add(f)
    build = mod('Visualizer.dll').version()
    print()
    print("Proposed row for tools/dcs_builds.py (None: find by hand; check every value, above all the 'from its "
          "neighbours' ones):")
    print("    '%s': dict(" % build)
    print('        COMMON,' if all(new.get(k) == v for k, v in dcs_builds.COMMON.items() if k not in guessed)
          else '        # COMMON changed')
    for f, mo, _ in dcs_builds.FIELDS:
        if f in dcs_builds.COMMON and new.get(f) == dcs_builds.COMMON[f] and f not in guessed:
            continue
        v = new.get(f)
        notes = [] if v == OLDA[f] else ['was 0x%X' % OLDA[f]]
        if f in guessed:
            notes.append('from its neighbours')
        print('        %s=%s,%s' % (f, '0x%X' % v if v is not None else 'None', '  # ' + '; '.join(notes) if notes else ''))
    print('    ),')


if __name__ == '__main__':
    main()
