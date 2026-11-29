# Generates src/compat/sigs_<build>.inc: the code fingerprints the DLL's DCS compatibility check compares
# against the running DCS (src/compat.cpp), for the DCS build installed.
#
#   python tools/gen_compat.py ["C:\Program Files\Eagle Dynamics\DCS World"]
#
# The installed build must be in tools/dcs_builds.py (its addresses). Each entry is a module, an address and the
# bytes found there: the code the DLL patches or calls, the code around it that encodes the offsets it relies on,
# and the instructions through which DCS itself reads the globals the DLL reads. Bytes the loader relocates are
# masked out. Every build keeps its own file, so the fingerprints of builds no longer installed stay as they
# were made. Then run python tools/dcs_builds.py. Needs: pip install pefile capstone
import importlib.util
import os
import sys

import capstone
import pefile

ROOT = sys.argv[1] if len(sys.argv) > 1 else r'C:\Program Files\Eagle Dynamics\DCS World'
HERE = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location('dcs_builds', os.path.join(HERE, 'dcs_builds.py'))
dcs_builds = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(dcs_builds)

# (module, kind, where, length, why); where = a field of tools/dcs_builds.py, (field, delta), or an export name
#   code:   bytes at an RVA (whole instructions, at least `length` bytes)
#   export: bytes at the start of an exported function (by name)
#   xref:   the instructions that address a data global (RIP-relative), up to 3 sites
#   ptrs:   `length` pointers at an RVA, compared as RVAs (vtables)
SITES = [
    ('Visualizer.dll', 'code', 'visPlatSetup', 0x98, 'PLAT view setup: globalView slot 31, camera virtuals, return address'),
    ('Visualizer.dll', 'code', 'visPlatOverlay', 0x30, 'PLAT overlay callback'),
    ('Visualizer.dll', 'code', 'visHullFn', 0x34, 'hull refresh: function entry'),
    ('Visualizer.dll', 'code', 'visHullSite', 0x30, 'hull refresh: throttle (patched)'),
    ('Visualizer.dll', 'code', 'visHullRefresh', 0x48, 'hull refresh: refresh path (matrix call, frame time)'),
    ('Visualizer.dll', 'code', 'visObjMatrix', 0x40, 'object matrix function'),
    ('Visualizer.dll', 'code', 'visMapSite', 0x48, 'F10 map: object search gate (patched)'),
    ('Visualizer.dll', 'code', 'visSearchFn', 0x30, 'object search function'),
    ('Visualizer.dll', 'code', 'visEnforceMfd', 0x30, 'enforceResolutionOfMFD'),
    ('Visualizer.dll', 'code', 'visExtraCallSite', 0x48, 'extra cameras: PLAT picture source call (patched)'),
    ('Visualizer.dll', 'code', 'visDescAssign', 0x30, 'extra cameras: picture source assignment'),
    ('Visualizer.dll', 'code', 'visDescDtor', 0x40, 'extra cameras: picture source destructor'),
    ('Visualizer.dll', 'code', 'visDescCtor', 0x30, 'extra cameras: picture source constructor'),
    ('Visualizer.dll', 'xref', 'visDescSlots', 0, 'picture source vector'),
    ('Visualizer.dll', 'xref', 'visFrameTime', 0, 'frame time global'),
    ('Visualizer.dll', 'xref', 'visFrameStep', 0, 'frame step global'),
    ('Visualizer.dll', 'xref', 'visMainCam', 0, 'stored main camera'),
    ('Visualizer.dll', 'xref', 'visGatePtr', 0, 'object search gate pointer'),
    ('Visualizer.dll', 'xref', 'visSearchFlag', 0, 'object search flag'),
    ('Visualizer.dll', 'ptrs', 'visSmrgVtbl', 6, 'SceneManagerRenderGraph vtable'),
    ('SceneRenderer.dll', 'code', 'srViewSetup', 0x40, 'view setup (hooked)'),
    ('SceneRenderer.dll', 'code', 'srSnapCallSite', 0x40, 'buildRenderGraph: frame origin call (patched)'),
    ('SceneRenderer.dll', 'code', 'srSnapFn', 0x30, 'frame origin snapshot function'),
    ('SceneRenderer.dll', 'code', 'srFrameCallSite', 0x40, 'aux buffer frame origin call (patched)'),
    ('SceneRenderer.dll', 'code', 'srFrameFn', 0x30, 'frame origin function'),
    ('SceneRenderer.dll', 'export', '?resizeMFDViewport@DCSSceneRenderer@@QEAAXIVVec2i@osg@@@Z', 0x80, 'MFD viewport resize'),
    ('SceneRenderer.dll', 'code', 'srExtraViewSite', 0x40, 'own canopy: picture source view setup call (return address)'),
    ('NGModel.dll', 'ptrs', 'ngLodsVtbl', 33, 'own canopy: NGModelLodsMT vtable (slot 31 ParseMT2 patched)'),
    ('NGModel.dll', 'code', 'ngParse', 0x30, 'own canopy: NGModelLodsMT::ParseMT2'),
    ('NGModel.dll', 'code', 'ngParseParams', 0x60, 'own canopy: ParseMT2 instance params, cookie, LOD +0x5A8'),
    ('NGModel.dll', 'code', 'ngFetchCallSite', 0x90, 'own canopy: per-LOD instance fetch call (patched)'),
    ('NGModel.dll', 'code', 'ngFetch', 0x60, 'own canopy: per-LOD instance fetch (slot = cookie + i * 0xF18)'),
    ('NGModel.dll', 'code', 'ngGetName', 0x10, 'own canopy log: model name at +0x10 (getName on the IModel base +0x58)'),
    ('NGModel.dll', 'code', 'ngSlotsInit', 0x18, 'own canopy: 16 per-LOD slots of 0xF18'),
    ('NGModel.dll', 'code', 'ngLodCtor', 0x58, 'own canopy: LOD table, count +0x5A0 and first +0x5B0 set in the constructor'),
    ('NGModel.dll', 'code', 'ngFirstLod', 0x25, 'own canopy: first LOD +0x5B0 = 1 when entry 0 has a negative distance'),
    ('NGModel.dll', 'code', 'ngParseWalk', 0x28, 'own canopy: ParseMT2 walks LOD entries first .. 15 (state 6 = loaded)'),
    ('GraphicsVista.dll', 'code', 'gvCollectModel', 0x48, 'own canopy: collectRenderables calls the model +0xF8 with the collections'),
    ('enlight.dll', 'code', 'enRayPickSite', 0x40, 'cloud pass ray matrix lea (patched)'),
    ('GraphicsCore.dll', 'xref', 'gcRegistry', 0, 'renderer callback registry'),
    ('GraphicsCore.dll', 'export', '?registerRendererCallback@Graphics@@YAXPEAVRendererCallback@1@W4RendererCallbackEvent@1@H@Z', 0x40,
     'registerRendererCallback'),
    ('dx11backend.dll', 'export', '?getDevice@DX11Renderer@RenderAPI@@QEAAPEAUID3D11Device@@XZ', 0x8, 'getDevice (+0x28)'),
    ('dx11backend.dll', 'export', '?getDeviceContext@DX11Renderer@RenderAPI@@QEAAPEAUID3D11DeviceContext@@XZ', 0x8, 'getDeviceContext (+0x30)'),
    ('dx11backend.dll', 'export', 'copyTexture', 0x80, 'copyTexture (texture +0x88)'),
    # What makes the spare slots safe (audit 2026-11-19, docs/FINDINGS.md): DCS handles all 16 slots alike.
    ('NGModel.dll', 'code', 'ngFetchCopy', 0x90, 'own canopy: the fetch copies the arguments into the slot (keeps no pointer to them)'),
    ('NGModel.dll', 'code', 'ngUpdateTextures', 0x48, 'own canopy: updateTextures walks all 16 per-LOD slots'),
    ('NGModel.dll', 'code', 'ngReloadReset', 0x50, 'own canopy: a model reload resets all 16 per-LOD slots at the start of ParseMT2'),
    ('NGModel.dll', 'code', 'ngCookieClone', 0x40, 'own canopy: a cookie clone copies all 16 per-LOD slots'),
    ('GraphicsVista.dll', 'code', 'gvCollectPlace', 0xA6, 'object origin split: collectRenderables places the object against infos[0] +0x50C'),
    ('Visualizer.dll', 'ptrs', 'visGraphObjVtbl', 4, 'object origin split: GraphSceneObject vtable (slot 1 collectRenderables patched)'),
    ('Visualizer.dll', 'code', 'visCollectThunk', 0x6, 'object origin split: collectRenderables import thunk'),
    ('enlight.dll', 'ptrs', 'enRopeVtbl', 4, 'cable origin split: SplineRopeParsable vtable (slot 1 collectRenderables patched)'),
    ('enlight.dll', 'code', 'enRopeFn', 0x30, 'cable origin split: SplineRopeParsable::collectRenderables entry'),
    ('enlight.dll', 'code', 'enRopeLoop', 0x20, 'cable origin split: the loop takes infos[i]'),
    ('enlight.dll', 'code', 'enRopeFirst', 0x30, 'cable origin split: points computed once per call against the first visible collection +0x50C'),
    ('enlight.dll', 'code', 'enRopeShadow', 0x18, 'cable origin split: the same on the shadow path'),
    ('enlight.dll', 'code', 'enRopePoints', 0x40, 'cable origin split: the points function (frame memory, 12 bytes per point)'),
    ('enlight.dll', 'code', 'enRopeMinus', 0x50, 'cable origin split: each point minus the origin float3'),
    ('SpaceRenderer.dll', 'ptrs', 'spBodiesVtbl', 2, 'night sky: celestial bodies renderable vtable (slot 1 patched)'),
    ('SpaceRenderer.dll', 'code', 'spRender', 0x90, 'night sky: renderable per-view call (+0x10 instance; radius = far x 0.5 from context +0x12C / +0x13C)'),
    ('SpaceRenderer.dll', 'code', 'spGlobalPath', 0x72, 'night sky: global instance path (context +0x320 / +0x32C, P11 +0x118)'),
    ('SpaceRenderer.dll', 'export', '?draw@StarMaterial@Graphics@@QEAAXAEBUStarObject@2@@Z', 0x50, 'night sky: StarMaterial::draw'),
    ('SpaceRenderer.dll', 'code', 'spPixelSize', 0x50, 'night sky: StarMaterial::draw pixelSize from the render target'),
    ('SpaceRenderer.dll', 'code', 'spDrawStars', 0xA5, 'night sky: SpaceRendererInstance::draw star calls (patched)'),
    ('SpaceRenderer.dll', 'code', 'spRadiusScale', 0x40, 'night sky: radius > 0 scales the star sphere (matrix rows) by radius / 100000'),
    ('SpaceRenderer.dll', 'code', 'spGlobalRadius', 0x10, 'night sky: global instance path passes radius -1'),
    ('SpaceRenderer.dll', 'code', 'spStarVerts', 0x40, 'night sky: star vertices = catalogue x 100000, 20 bytes each'),
    ('SpaceRenderer.dll', 'code', 'spStarMag', 0x2E, 'night sky: star vertex magnitude normalized as clamp(1 - (mag + 4.2) / 12.2, 0, 1)'),
    ('SpaceRenderer.dll', 'code', 'spMatSize', 0x10, 'night sky: StarMaterial is 0x138 bytes (copied per draw)'),
    ('SpaceRenderer.dll', 'code', 'spDrawWorld', 0xAF, 'night sky: StarMaterial::draw effect +0x20 virtual calls (matWorld, matWorldInv)'),
    ('SpaceRenderer.dll', 'code', 'spDrawUScale', 0x49, 'night sky: StarMaterial::draw uScale = powf(1 / StarObject+0x5C, 0.8)'),
    ('SpaceRenderer.dll', 'code', 'spDrawEffect', 0x45, 'night sky: StarMaterial::draw effect calls +0x70 / +0x38 / +0x28'),
    ('SpaceRenderer.dll', 'code', 'spDrawMilky', 0x99, 'night sky: StarMaterial::draw milky way opacity from StarObject+0x58'),
    ('SpaceRenderer.dll', 'code', 'spDrawCount', 0xD6, 'night sky: StarMaterial::draw star count (+0x10 - +0x08) / 20, effect +0x30'),
    ('Visualizer.dll', 'ptrs', 'visRainVtbl', 2, 'rain: precipitation renderable vtable (slot 1 patched)'),
    ('Visualizer.dll', 'code', 'visRainDraw', 0xFB, 'rain: renderable per-view call (cells and Rain::draw from the context, mark +0x24)'),
    ('Visualizer.dll', 'code', 'visProvTypes', 0x58, 'rain: collectRenderables, type-7 collections, mark = CollectionInfo +0x690 == 0'),
    ('Visualizer.dll', 'code', 'visProvBuild', 0x58, 'rain: collectRenderables builds the renderable (Rain +0x10, mark +0x24)'),
    ('Visualizer.dll', 'ptrs', 'visProvVtbl', 2, 'rain in snow: precipitation provider vtable (slot 1 collectRenderables patched)'),
    ('Visualizer.dll', 'code', 'visProvCollect', 0x2D, 'rain in snow: collectRenderables entry (this = the provider)'),
    ('Visualizer.dll', 'code', 'visProvSnow', 0x58, 'rain in snow: the snow renderable from provider +0x10 (Rain +0x10, power +0x18, mark +0x24)'),
    ('Effects2.dll', 'export', '?draw@Rain@Effects@@QEAAXMMMAEBVVec3d@osg@@AEBVVec3f@4@AEBVMatrixf@4@2_N@Z', 0x48,
     'rain: Rain::draw = update, then the private draw'),
    ('Effects2.dll', 'code', 'fxUpdate', 0x60, 'rain: Rain::update entry; no mark = no time step, cameraVel or simulation'),
    ('Effects2.dll', 'code', 'fxVelCalc', 0xB0, 'rain: Rain::update cameraVel +0x150 = (camera - stored +0x110) / dT'),
    ('Effects2.dll', 'code', 'fxCb', 0x90, 'rain: Rain::update uploads the constant buffer this+0x130 (0xA0 bytes) every draw'),
    ('Effects2.dll', 'code', 'fxInitType', 0x6, 'rain type: Rain::init stores the precipitation type at +0x94'),
    ('Visualizer.dll', 'code', 'visProvInit', 0x20, 'rain type: the provider inits its rain object (+0x08) with 0, snow (+0x10) with 1'),
    ('Visualizer.dll', 'code', 'visMeteoCam', 0x3D, 'rain type: the meteo update gets the stored main camera'),
    ('Weather.dll', 'code', 'wxRainShare', 0x48, 'rain type: rain share = clamp((T + 1) / 3) at the position given'),
    ('GraphicsCore.dll', 'export', '?setCloudVolumeTransform@ContextBase@GraphicsCore@@QEAAXAEBVVec3f@osg@@0@Z', 0x45,
     'far rain: setCloudVolumeTransform writes block +0x918 / +0x928 (array + index x 0xBD8)'),
    ('GraphicsCore.dll', 'export', '?updateBuffers@ContextBase@GraphicsCore@@QEAAXH@Z', 0x82,
     'far rain: updateBuffers (wrapped through its imports): the block, cPerView at +0x268'),
    ('GraphicsCore.dll', 'code', 'gcUpdOrigin', 0x2C, 'far rain: updateBuffers gOrigin = context +0x2C'),
    ('GraphicsCore.dll', 'code', 'gcUpdUpload', 0x68, 'far rain: updateBuffers uploads 0x970 bytes from block +0x268 (slot 7)'),
    ('GraphicsVista.dll', 'code', 'gvBindCopy', 0x4A, 'far rain: bindViewportContextToGPU copies the camera / origin into the context'),
    ('GraphicsVista.dll', 'code', 'gvBindUpdate', 0x17, 'far rain: bindViewportContextToGPU calls updateBuffers through the import'),
    ('GraphicsVista.dll', 'code', 'gvSetCamera', 0xE, 'far rain: Context::setCamera calls updateBuffers through the import'),
    ('enlight.dll', 'code', 'enCtxRestore', 0xC, 'far rain: the context restore calls updateBuffers through the import'),
    ('enlight.dll', 'code', 'enGetOff', 0x40, 'far rain: cloud volume offset / scale getters (implementation +0x1770 / +0x1780)'),
    ('enlight.dll', 'code', 'enVolUpdate', 0x14F, 'far rain: the volume update: offset from the origin [r14], origin stored at +0x1740'),
    ('enlight.dll', 'export', '?getCloudVolumeOffset@CloudsModule@render@@QEBA?AVVec3f@osg@@XZ', 0x1F,
     'far rain: CloudsModule::getCloudVolumeOffset = facade slot 12'),
    ('enlight.dll', 'export', '?getCloudVolumeScale@CloudsModule@render@@QEBA?AVVec3f@osg@@XZ', 0x1F,
     'far rain: CloudsModule::getCloudVolumeScale = facade slot 13'),
    ('enlight.dll', 'ptrs', ('enFacadeVtbl', 0x60), 2, 'far rain: clouds facade vtable slots 12 / 13'),
    ('enlight.dll', 'xref', 'enImpl', 0, 'far rain: cloud implementation pointer'),
    ('SceneRenderer.dll', 'code', 'srBinderCloud', 0x45, 'far rain: the pass binder sets the volume transform from enlight'),
    ('SceneRenderer.dll', 'code', 'srBinderView', 0x2D, 'far rain: the pass binder then binds the view (bindContextToGPU 6, 7)'),
]


class Module:
    def __init__(self, name):
        path = os.path.join(ROOT, 'bin', name)
        self.name = name
        self.pe = pefile.PE(path, fast_load=False)
        self.base = self.pe.OPTIONAL_HEADER.ImageBase
        self.image = self.pe.get_memory_mapped_image()
        self.relocated = set()
        for blk in getattr(self.pe, 'DIRECTORY_ENTRY_BASERELOC', []):
            for e in blk.entries:
                if e.type == 10:  # DIR64
                    self.relocated.update(range(e.rva, e.rva + 8))
                elif e.type == 3:  # HIGHLOW
                    self.relocated.update(range(e.rva, e.rva + 4))
        self.exports = {}
        for s in getattr(self.pe, 'DIRECTORY_ENTRY_EXPORT', None).symbols if hasattr(self.pe, 'DIRECTORY_ENTRY_EXPORT') else []:
            if s.name:
                self.exports[s.name.decode()] = s.address
        self.md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
        self.md.detail = True
        self.text = None
        for sec in self.pe.sections:
            if sec.Name.rstrip(b'\0') == b'.text':
                self.text = (sec.VirtualAddress, sec.Misc_VirtualSize)

    def version(self):
        for fi in getattr(self.pe, 'FileInfo', []) or []:
            for e in fi:
                for st in getattr(e, 'StringTable', []) or []:
                    v = st.entries.get(b'FileVersion')
                    if v:
                        return v.decode().replace(', ', '.').strip()
        return '?'

    def insns(self, rva, length):
        """Whole instructions starting at rva covering at least length bytes."""
        n, out = 0, []
        for ins in self.md.disasm(bytes(self.image[rva:rva + length + 32]), rva):
            out.append(ins)
            n += ins.size
            if n >= length:
                break
        if n < length:
            raise SystemExit('%s+0x%X: cannot disassemble %d bytes' % (self.name, rva, length))
        return rva, n

    def bytes_mask(self, rva, n):
        b = bytes(self.image[rva:rva + n])
        mask = bytes(0 if (rva + i) in self.relocated else 1 for i in range(n))
        return b, mask

    def xrefs(self, target, limit=3):
        """Instructions in .text with a RIP-relative operand addressing target."""
        va, size = self.text
        found = []
        code = bytes(self.image[va:va + size])
        # candidate positions by displacement arithmetic, then confirmed by disassembly
        for i in range(0, len(code) - 4):
            d = int.from_bytes(code[i:i + 4], 'little', signed=True)
            for imm in (0, 1, 2, 4):
                if va + i + 4 + imm + d == target:
                    for back in range(1, 12):
                        start = va + i - back
                        ins = next(self.md.disasm(bytes(self.image[start:start + 16]), start), None)
                        if not ins or ins.address + ins.size != va + i + 4 + imm:
                            continue
                        ok = False
                        for op in ins.operands:
                            if op.type == capstone.x86.X86_OP_MEM and op.mem.base == capstone.x86.X86_REG_RIP and \
                               ins.address + ins.size + op.mem.disp == target:
                                ok = True
                        if ok:
                            found.append(ins.address)
                            break
                    break
            if len(found) >= limit:
                break
        return found


def c_bytes(b):
    return ', '.join('0x%02X' % x for x in b)


def main():
    build = Module('DCS.exe').version()
    if build not in dcs_builds.BUILDS:
        raise SystemExit('DCS %s is not in tools/dcs_builds.py: add its addresses first' % build)
    mods = {}
    arrays, table = [], []
    versions = {}
    for mod, kind, where, length, why in SITES:
        m = mods.get(mod) or mods.setdefault(mod, Module(mod))
        versions[mod] = m.version()
        if versions[mod] != build:
            raise SystemExit('%s is %s, DCS.exe %s' % (mod, versions[mod], build))
        if kind != 'export':
            where = dcs_builds.addr(build, where)
        i = len(table)
        if kind == 'ptrs':
            rvas = []
            for k in range(length):
                q = int.from_bytes(bytes(m.image[where + 8 * k:where + 8 * k + 8]), 'little')
                rvas.append(q - m.base)
            arrays.append('const uint32_t kP%d[] = {%s};' % (i, ', '.join('0x%X' % r for r in rvas)))
            table.append('{L"%s", SigKind::Ptrs, 0x%X, nullptr, nullptr, nullptr, kP%d, %d, "%s"},' % (mod, where, i, length, why))
            continue
        name = None
        if kind == 'code':
            sites = [m.insns(where, length)]
        elif kind == 'export':
            if where in m.exports:
                name = where
            else:
                cands = [e for e in m.exports if where in e]
                if len(cands) != 1:
                    raise SystemExit('%s: export %r matches %d names: %s' % (mod, where, len(cands), cands[:5]))
                name = cands[0]
            sites = [m.insns(m.exports[name], length)]
        else:  # xref: each referencing instruction and what follows it (24+ bytes)
            refs = m.xrefs(where)
            if not refs:
                raise SystemExit('%s: no instruction addresses 0x%X' % (mod, where))
            sites = [m.insns(r, 24) for r in refs]
        for rva, n in sites:
            i = len(table)
            b, mask = m.bytes_mask(rva, n)
            arrays.append('const unsigned char kB%d[] = {%s};' % (i, c_bytes(b)))
            arrays.append('const unsigned char kM%d[] = {%s};' % (i, c_bytes(mask)))
            label = why if kind != 'xref' else '%s (read at +0x%X)' % (why, rva)
            if kind == 'export':
                table.append('{L"%s", SigKind::Export, 0, "%s", kB%d, kM%d, nullptr, %d, "%s"},' % (mod, name, i, i, n, label))
            else:
                table.append('{L"%s", SigKind::Code, 0x%X, nullptr, kB%d, kM%d, nullptr, %d, "%s"},' % (mod, rva, i, i, n, label))
    head = ['// Generated by tools/gen_compat.py from DCS %s - do not edit.' % build,
            '// Module versions: ' + ', '.join('%s %s' % kv for kv in sorted(versions.items())),
            '// Included by compat.cpp inside its namespace (needs SigKind and Sig), through compat/sigs_index.inc.']
    ns = dcs_builds.tag(build)
    body = head + ['namespace %s {' % ns] + arrays + ['const Sig kSigs[] = {'] + ['    ' + t for t in table] + \
        ['};', '}  // namespace %s' % ns]
    out = os.path.join(HERE, '..', 'src', 'compat', ns + '.inc')
    os.makedirs(os.path.dirname(out), exist_ok=True)
    print('\n'.join(head[:2]))
    print('%d signatures -> %s' % (len(table), os.path.normpath(out)))
    with open(out, 'w', newline='\n') as f:
        f.write('\n'.join(body) + '\n')


if __name__ == '__main__':
    main()
