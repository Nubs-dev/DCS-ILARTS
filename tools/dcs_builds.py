# Every DCS address ILARTS uses, for every DCS build it supports. The one place to add a build.
#
#   python tools/dcs_builds.py
#
# writes src/dcs_addrs.inc (struct DcsAddrs: one field per address), src/dcs_builds.inc (the table of supported
# builds) and src/compat/sigs_index.inc (each build's code fingerprints, src/compat/sigs_<build>.inc, made by
# tools/gen_compat.py while that build is installed). At run time the DLL picks the build DCS.exe reports
# (src/dcs_build.h); a build not in the table runs with the addresses of the newest build whose fingerprints all
# match the running DCS, or not at all.
#
# Adding a DCS build (docs/DEVELOPMENT.md, "DCS compatibility check"):
#   1. python tools/find_moved.py "C:\Program Files\Eagle Dynamics\DCS World"   (where each fingerprint of the
#      newest build is now; old -> new targets of the calls and globals in them)
#   2. add the build below with every address, checking what find_moved.py could not place by hand
#   3. python tools/gen_compat.py with the new build installed, then python tools/dcs_builds.py
#   4. build; run the offline tests against the install (they map the real DLLs; compat_test checks the new row
#      against them), then the first run in DCS gives the two DCS.exe addresses (COMPAT lines in the log)
#
# Fields are RVAs in the module named. 0 = not known for that build (only exeLsoGetter may be 0: DCS.exe is packed,
# so it can only be read in a running DCS; the check then only requires that the slot points into DCS.exe).
import os

# (field, module, what)
FIELDS = [
    # Visualizer.dll
    ('visPlatSetup', 'Visualizer.dll', 'PLAT view setup = picture source builder (globalView slot 31, camera virtuals)'),
    ('visPlatSetupRet', 'Visualizer.dll', 'return address of its slot-31 call'),
    ('visPlatOverlay', 'Visualizer.dll', 'PLAT overlay callback (the other slot-31 caller)'),
    ('visHullFn', 'Visualizer.dll', 'scene hand-off of existing objects (hull refresh)'),
    ('visHullSite', 'Visualizer.dll', 'hull refresh site: test al,40h ; je visHullRefresh (patched, 8 bytes)'),
    ('visHullRefresh', 'Visualizer.dll', 'hull refresh: the refresh path'),
    ('visObjMatrix', 'Visualizer.dll', 'object matrix function (out, object, parent or null, time)'),
    ('visMapSite', 'Visualizer.dll', 'F10 map: object search gate (patched, 8 bytes)'),
    ('visMapAfterCall', 'Visualizer.dll', 'F10 map: the instruction after DCS\'s own search call'),
    ('visSearchFn', 'Visualizer.dll', 'world object search'),
    ('visEnforceMfd', 'Visualizer.dll', 'SceneManagerRenderGraph::enforceResolutionOfMFD (vtable slot 43)'),
    ('visSmrgVtbl', 'Visualizer.dll', 'SceneManagerRenderGraph vtable (RTTI)'),
    ('visExtraCallSite', 'Visualizer.dll', 'extra cameras: code before the PLAT picture source call'),
    ('visExtraCall', 'Visualizer.dll', 'extra cameras: call visPlatSetup (patched)'),
    ('visDescAssign', 'Visualizer.dll', 'picture source descriptor assignment'),
    ('visDescDtor', 'Visualizer.dll', 'picture source descriptor destructor'),
    ('visDescCtor', 'Visualizer.dll', 'picture source descriptor constructor'),
    ('visDescSlots', 'Visualizer.dll', 'picture source vector (begin; the count follows at +8)'),
    ('visFrameTime', 'Visualizer.dll', 'frame time global (double)'),
    ('visFrameStep', 'Visualizer.dll', 'frame step global (double)'),
    ('visMainCam', 'Visualizer.dll', 'the frame\'s stored main camera matrix'),
    ('visMapCam', 'Visualizer.dll', 'the F10 map camera (what DCS\'s own map search is given)'),
    ('visGatePtr', 'Visualizer.dll', 'object search gate pointer'),
    ('visSearchFlag', 'Visualizer.dll', 'object search flag'),
    ('visMeteoCam', 'Visualizer.dll', 'the meteo update gets the stored main camera'),
    ('visGraphObjVtbl', 'Visualizer.dll', 'GraphSceneObject vtable, ISceneParsable part (slot 1 collectRenderables)'),
    ('visCollectThunk', 'Visualizer.dll', 'jmp [visCollectIat]: GraphSceneObject::collectRenderables import thunk'),
    ('visCollectIat', 'Visualizer.dll', 'import slot of GraphicsVista\'s GraphSceneObject::collectRenderables'),
    ('visRainVtbl', 'Visualizer.dll', 'precipitation renderable vtable (slot 1 = visRainDraw)'),
    ('visRainSlot0', 'Visualizer.dll', 'its slot 0 (destructor)'),
    ('visRainDraw', 'Visualizer.dll', 'precipitation renderable per-view call'),
    ('visRainDrawIat', 'Visualizer.dll', 'import slot of Effects2\'s Rain::draw'),
    ('visProvVtbl', 'Visualizer.dll', 'precipitation provider vtable (slot 1 = visProvCollect)'),
    ('visProvSlot0', 'Visualizer.dll', 'its slot 0'),
    ('visProvCollect', 'Visualizer.dll', 'precipitation provider collectRenderables'),
    ('visProvRainCall', 'Visualizer.dll', 'collectRenderables: Rain::collectInstances of the rain object'),
    ('visProvSnowCall', 'Visualizer.dll', 'collectRenderables: Rain::collectInstances of the snow object'),
    ('visProvTypes', 'Visualizer.dll', 'collectRenderables: type-7 collections, the update mark'),
    ('visProvBuild', 'Visualizer.dll', 'collectRenderables builds the rain renderable'),
    ('visProvSnow', 'Visualizer.dll', 'collectRenderables builds the snow renderable'),
    ('visProvInit', 'Visualizer.dll', 'the provider inits its rain (type 0) and snow (type 1) objects'),
    # NGModel.dll
    ('ngLodsVtbl', 'NGModel.dll', 'NGModelLodsMT vtable (slot 31 = ngParse)'),
    ('ngParse', 'NGModel.dll', 'NGModelLodsMT::ParseMT2'),
    ('ngParseParams', 'NGModel.dll', 'ParseMT2: instance params, cookie, LOD +0x5A8'),
    ('ngParseWalk', 'NGModel.dll', 'ParseMT2 walks LOD entries first .. 15'),
    ('ngFetchCallSite', 'NGModel.dll', 'code before the per-LOD instance fetch call'),
    ('ngFetchCall', 'NGModel.dll', 'call ngFetch (patched)'),
    ('ngFetch', 'NGModel.dll', 'per-LOD instance fetch (slot = cookie + i * 0xF18)'),
    ('ngFetchCopy', 'NGModel.dll', 'the fetch copies the arguments into the slot'),
    ('ngGetName', 'NGModel.dll', 'model name getter (+0x10)'),
    ('ngSlotsInit', 'NGModel.dll', '16 per-LOD slots of 0xF18'),
    ('ngLodCtor', 'NGModel.dll', 'LOD table count +0x5A0 / first +0x5B0 set in the constructor'),
    ('ngFirstLod', 'NGModel.dll', 'first LOD = 1 when entry 0 has a negative distance'),
    ('ngUpdateTextures', 'NGModel.dll', 'updateTextures walks all 16 slots'),
    ('ngReloadReset', 'NGModel.dll', 'a model reload resets all 16 slots'),
    ('ngCookieClone', 'NGModel.dll', 'a cookie clone copies all 16 slots'),
    # GraphicsCore.dll
    ('gcRegistry', 'GraphicsCore.dll', 'renderer callback registry (9 vectors)'),
    ('gcSetCloud', 'GraphicsCore.dll', 'ContextBase::setCloudVolumeTransform (exported)'),
    ('gcUpdate', 'GraphicsCore.dll', 'ContextBase::updateBuffers (exported)'),
    ('gcUpdEntry', 'GraphicsCore.dll', 'updateBuffers: the block'),
    ('gcUpdOrigin', 'GraphicsCore.dll', 'updateBuffers: gOrigin'),
    ('gcUpdUpload', 'GraphicsCore.dll', 'updateBuffers: the upload'),
    ('gcIndex', 'GraphicsCore.dll', 'ContextBase block stack index'),
    ('gcArray', 'GraphicsCore.dll', 'ContextBase block array pointer'),
    # SceneRenderer.dll
    ('srViewSetup', 'SceneRenderer.dll', 'view setup (hooked)'),
    ('srSnapCallSite', 'SceneRenderer.dll', 'prepareRenderGraph: code before the frame origin snapshot call'),
    ('srSnapCall', 'SceneRenderer.dll', 'call srSnapFn (patched)'),
    ('srSnapFn', 'SceneRenderer.dll', 'frame origin snapshot function'),
    ('srFrameCallSite', 'SceneRenderer.dll', 'buildRenderGraph: code before the aux buffer frame origin call'),
    ('srFrameCall', 'SceneRenderer.dll', 'call srFrameFn (patched)'),
    ('srFrameFn', 'SceneRenderer.dll', 'frame origin function'),
    ('srExtraViewSite', 'SceneRenderer.dll', 'picture source view setup call site'),
    ('srExtraViewRet', 'SceneRenderer.dll', 'return address of that view setup call'),
    ('srBinderCloud', 'SceneRenderer.dll', 'the pass binder sets the cloud volume transform'),
    ('srBinderView', 'SceneRenderer.dll', 'the pass binder binds the view'),
    # GraphicsVista.dll
    ('gvCollect', 'GraphicsVista.dll', 'GraphSceneObject::collectRenderables (exported)'),
    ('gvCollectPlace', 'GraphicsVista.dll', 'collectRenderables places the object against infos[0] +0x50C'),
    ('gvCollectModel', 'GraphicsVista.dll', 'collectRenderables calls the model +0xF8'),
    ('gvBindCopy', 'GraphicsVista.dll', 'bindViewportContextToGPU copies the camera / origin'),
    ('gvBindUpdate', 'GraphicsVista.dll', 'bindViewportContextToGPU calls updateBuffers'),
    ('gvSetCamera', 'GraphicsVista.dll', 'Context::setCamera calls updateBuffers'),
    # enlight.dll
    ('enRayPickSite', 'enlight.dll', 'cloud pass: code before the ray matrix lea'),
    ('enRayPick', 'enlight.dll', 'cloud pass ray matrix lea (patched)'),
    ('enImpl', 'enlight.dll', 'cloud implementation pointer'),
    ('enSide', 'enlight.dll', 'cloud side object pointer'),
    ('enFacadeVtbl', 'enlight.dll', 'clouds facade vtable (slots 12 / 13 = enGetOff / enGetScale)'),
    ('enGetOff', 'enlight.dll', 'cloud volume offset getter'),
    ('enGetScale', 'enlight.dll', 'cloud volume scale getter'),
    ('enCloudsRef', 'enlight.dll', '?clouds@enlight (exported reference to the facade)'),
    ('enExpOff', 'enlight.dll', 'CloudsModule::getCloudVolumeOffset (exported)'),
    ('enExpScale', 'enlight.dll', 'CloudsModule::getCloudVolumeScale (exported)'),
    ('enVolUpdate', 'enlight.dll', 'the volume update'),
    ('enUpdStores', 'enlight.dll', 'the volume update stores offset, scale and origin'),
    ('enCtxRestore', 'enlight.dll', 'the context restore calls updateBuffers'),
    ('enRopeVtbl', 'enlight.dll', 'SplineRopeParsable vtable (exported; slot 1 = enRopeFn)'),
    ('enRopeFn', 'enlight.dll', 'SplineRopeParsable::collectRenderables'),
    ('enRopeLoop', 'enlight.dll', 'the loop takes infos[i]'),
    ('enRopeFirst', 'enlight.dll', 'points computed once per call'),
    ('enRopeVisible', 'enlight.dll', 'test r13 / origin lea / call enRopePoints'),
    ('enRopeShadow', 'enlight.dll', 'the same on the shadow path'),
    ('enRopePoints', 'enlight.dll', 'the points function'),
    ('enRopeMinus', 'enlight.dll', 'each point minus the origin float3'),
    # SpaceRenderer.dll
    ('spBodiesVtbl', 'SpaceRenderer.dll', 'celestial bodies renderable vtable (slot 1 = spRender)'),
    ('spRender', 'SpaceRenderer.dll', 'its per-view call'),
    ('spGlobalPath', 'SpaceRenderer.dll', 'global instance path'),
    ('spStarDraw', 'SpaceRenderer.dll', 'StarMaterial::draw (exported)'),
    ('spPixelSize', 'SpaceRenderer.dll', 'StarMaterial::draw pixelSize'),
    ('spDrawStars', 'SpaceRenderer.dll', 'SpaceRendererInstance::draw: the star calls'),
    ('spCallStars', 'SpaceRenderer.dll', 'call spStarDraw: the stars (patched)'),
    ('spCallLayer', 'SpaceRenderer.dll', 'call spStarDraw: the second star layer (patched)'),
    ('spRadiusScale', 'SpaceRenderer.dll', 'radius > 0 scales the star sphere'),
    ('spGlobalRadius', 'SpaceRenderer.dll', 'global instance path passes radius -1'),
    ('spStarVerts', 'SpaceRenderer.dll', 'star vertices = catalogue x 100000'),
    ('spStarMag', 'SpaceRenderer.dll', 'star vertex magnitude normalization'),
    ('spMatSize', 'SpaceRenderer.dll', 'StarMaterial is 0x138 bytes'),
    ('spDrawWorld', 'SpaceRenderer.dll', 'StarMaterial::draw matWorld, matWorldInv'),
    ('spDrawUScale', 'SpaceRenderer.dll', 'StarMaterial::draw uScale'),
    ('spDrawEffect', 'SpaceRenderer.dll', 'StarMaterial::draw effect calls'),
    ('spDrawMilky', 'SpaceRenderer.dll', 'StarMaterial::draw milky way opacity'),
    ('spDrawCount', 'SpaceRenderer.dll', 'StarMaterial::draw star count'),
    # Effects2.dll
    ('fxRainDraw', 'Effects2.dll', 'Rain::draw (exported)'),
    ('fxUpdate', 'Effects2.dll', 'Rain::update'),
    ('fxMark', 'Effects2.dll', 'Rain::update: the update mark test'),
    ('fxVelCalc', 'Effects2.dll', 'Rain::update: cameraVel computed'),
    ('fxVel', 'Effects2.dll', 'Rain::update: cameraVel stored'),
    ('fxCb', 'Effects2.dll', 'Rain::update: the constant buffer'),
    ('fxCbUpload', 'Effects2.dll', 'Rain::update: the constant buffer upload'),
    ('fxInitType', 'Effects2.dll', 'Rain::init stores the precipitation type'),
    # Weather.dll
    ('wxRainShare', 'Weather.dll', 'rain share = clamp((T + 1) / 3)'),
    # Transport.dll / edObjects.dll (ship pose trace only)
    ('trShipPosition', 'Transport.dll', 'woShip::Position(double) (exported)'),
    ('edShapePosition', 'edObjects.dll', 'viObjectShape::getObjectPosition (exported)'),
    # DCS.exe (packed: known only from a running DCS)
    ('exeGlobalViewVtbl', 'DCS.exe', 'globalView vtable'),
    ('exeLsoGetter', 'DCS.exe', 'its slot 31, the LSO camera getter (0 = not known)'),
]

COMMON = dict(  # modules whose addresses were the same in every build so far
    gcRegistry=0x11DC30, gcSetCloud=0x189D0, gcUpdate=0x18BD0, gcUpdEntry=0x18BE9, gcUpdOrigin=0x1909C,
    gcUpdUpload=0x19508, gcIndex=0x11D518, gcArray=0x11D578,
    srViewSetup=0x14940, srSnapCallSite=0x1F861, srSnapCall=0x1F881, srSnapFn=0x108D0, srFrameCallSite=0x2472A,
    srFrameCall=0x2474A, srFrameFn=0x1F3F0, srExtraViewSite=0x24F8D, srExtraViewRet=0x24FC3, srBinderCloud=0x1EE0F,
    srBinderView=0x1EFB7,
    gvCollect=0xC8C0, gvCollectPlace=0xC93D, gvCollectModel=0xD48F, gvBindCopy=0x1F224, gvBindUpdate=0x1F44E,
    gvSetCamera=0x205A0,
    enRayPickSite=0x21624, enRayPick=0x21644, enImpl=0xA08D8, enSide=0xA08E8, enFacadeVtbl=0x7C850, enGetOff=0x24420,
    enGetScale=0x24440, enCloudsRef=0x9A178, enExpOff=0x2FD70, enExpScale=0x2FD90, enVolUpdate=0x285C4,
    enUpdStores=0x2869D, enCtxRestore=0x52803, enRopeVtbl=0x7FE08, enRopeFn=0x63B50, enRopeLoop=0x63BE0,
    enRopeFirst=0x63CE4, enRopeVisible=0x63CEF, enRopeShadow=0x63DCD, enRopePoints=0x63550, enRopeMinus=0x63620,
    spBodiesVtbl=0xC4F8, spRender=0x32A0, spGlobalPath=0x3354, spStarDraw=0x87D0, spPixelSize=0x8A10,
    spDrawStars=0x690A, spCallStars=0x6931, spCallLayer=0x69A5, spRadiusScale=0x6733, spGlobalRadius=0x65A5,
    spStarVerts=0x78E4, spStarMag=0x789F, spMatSize=0x57F0, spDrawWorld=0x8820, spDrawUScale=0x88CF,
    spDrawEffect=0x8A60, spDrawMilky=0x8AA5, spDrawCount=0x8B3E,
    fxRainDraw=0x52E0, fxUpdate=0x75A0, fxMark=0x75EC, fxVelCalc=0x795F, fxVel=0x79E5, fxCb=0x7A1E, fxCbUpload=0x7A98,
    fxInitType=0x5740,
    wxRainShare=0x179EC,
)

# Oldest first.
BUILDS = {
    '2.9.31.29434': dict(
        COMMON,
        visPlatSetup=0xBCFC0, visPlatSetupRet=0xBD015, visPlatOverlay=0xBC250, visHullFn=0xCEDE0, visHullSite=0xCEE14,
        visHullRefresh=0xCEF23, visObjMatrix=0x125B50, visMapSite=0x199D2F, visMapAfterCall=0x199D6D,
        visSearchFn=0x19F8C0, visEnforceMfd=0x194230, visSmrgVtbl=0x242128, visExtraCallSite=0x19129E,
        visExtraCall=0x1912C1, visDescAssign=0x184F10, visDescDtor=0xBBD90, visDescCtor=0xBBA10,
        visDescSlots=0x2E27E8, visFrameTime=0x2E1778, visFrameStep=0x2E1788, visMainCam=0x2E1790, visMapCam=0x2D8750,
        visGatePtr=0x2E1968, visSearchFlag=0x2EA07C, visMeteoCam=0x19978F, visGraphObjVtbl=0x23BEF8,
        visCollectThunk=0x1D4EB3, visCollectIat=0x22E3E0, visRainVtbl=0x23BBD0, visRainSlot0=0xA3C60,
        visRainDraw=0xC9C60, visRainDrawIat=0x22E0B8, visProvVtbl=0x23BB88, visProvSlot0=0xC97C0,
        visProvCollect=0xC9900, visProvRainCall=0xC9AA5, visProvSnowCall=0xC9ACA, visProvTypes=0xC9A50,
        visProvBuild=0xC9AEC, visProvSnow=0xC9B5B, visProvInit=0xC98B6,
        ngLodsVtbl=0x5A008, ngParse=0x3E030, ngParseParams=0x3E2A5, ngParseWalk=0x3E96B, ngFetchCallSite=0x3DB5E,
        ngFetchCall=0x3DBE4, ngFetch=0x37650, ngFetchCopy=0x376B1, ngGetName=0x41C80, ngSlotsInit=0x36B70,
        ngLodCtor=0x3BB03, ngFirstLod=0x427B1, ngUpdateTextures=0x378C0, ngReloadReset=0x38440,
        ngCookieClone=0x36340,
        trShipPosition=0x13C980, edShapePosition=0x10340,
        exeGlobalViewVtbl=0x138BC00, exeLsoGetter=0xE1CC20,
    ),
    # Ported 2026-11-29 (docs/FINDINGS.md "Port to DCS 2.9.32.30490"): only Visualizer, NGModel, GraphicsCore,
    # Transport, edObjects and DCS.exe moved; every fingerprint is the same code at a new place.
    '2.9.32.30490': dict(
        COMMON,
        visPlatSetup=0xBD330, visPlatSetupRet=0xBD385, visPlatOverlay=0xBC5C0, visHullFn=0xCF150, visHullSite=0xCF184,
        visHullRefresh=0xCF293, visObjMatrix=0x125EC0, visMapSite=0x199D2F, visMapAfterCall=0x199D6D,
        visSearchFn=0x19F8C0, visEnforceMfd=0x194230, visSmrgVtbl=0x242188, visExtraCallSite=0x19129E,
        visExtraCall=0x1912C1, visDescAssign=0x185040, visDescDtor=0xBC100, visDescCtor=0xBBD80,
        visDescSlots=0x2E27A8, visFrameTime=0x2E1738, visFrameStep=0x2E1748, visMainCam=0x2E1750, visMapCam=0x2D8710,
        visGatePtr=0x2E1928, visSearchFlag=0x2EA03C, visMeteoCam=0x19978F, visGraphObjVtbl=0x23BF18,
        visCollectThunk=0x1D4EB3, visCollectIat=0x22E368, visRainVtbl=0x23BBF0, visRainSlot0=0xA3C60,
        visRainDraw=0xC9FD0, visRainDrawIat=0x22E0B0, visProvVtbl=0x23BBA8, visProvSlot0=0xC9B30,
        visProvCollect=0xC9C70, visProvRainCall=0xC9E15, visProvSnowCall=0xC9E3A, visProvTypes=0xC9DC0,
        visProvBuild=0xC9E5C, visProvSnow=0xC9ECB, visProvInit=0xC9C26,
        ngLodsVtbl=0x5A018, ngParse=0x3E360, ngParseParams=0x3E5D5, ngParseWalk=0x3EC9B, ngFetchCallSite=0x3DE8E,
        ngFetchCall=0x3DF14, ngFetch=0x37980, ngFetchCopy=0x379E1, ngGetName=0x41FB0, ngSlotsInit=0x36EA0,
        ngLodCtor=0x3BE33, ngFirstLod=0x42AE1, ngUpdateTextures=0x37BF0, ngReloadReset=0x38770,
        ngCookieClone=0x36670,
        trShipPosition=0x13CAD0, edShapePosition=0x10A20,
        exeGlobalViewVtbl=0x138EDC0, exeLsoGetter=0xE1F810,  # both from the first run's log (2026-11-29 15:12)
    ),
    # Ported 2026-12-09 (docs/FINDINGS.md "Port to DCS 2.9.33.31054"): a relink. Every Visualizer.dll address is the
    # same; its import table was reordered, so five fingerprints that read imports changed bytes. Only the Weather.dll
    # rain share code and DCS.exe moved.
    '2.9.33.31054': dict(
        COMMON,
        visPlatSetup=0xBD330, visPlatSetupRet=0xBD385, visPlatOverlay=0xBC5C0, visHullFn=0xCF150, visHullSite=0xCF184,
        visHullRefresh=0xCF293, visObjMatrix=0x125EC0, visMapSite=0x199D2F, visMapAfterCall=0x199D6D,
        visSearchFn=0x19F8C0, visEnforceMfd=0x194230, visSmrgVtbl=0x242188, visExtraCallSite=0x19129E,
        visExtraCall=0x1912C1, visDescAssign=0x185040, visDescDtor=0xBC100, visDescCtor=0xBBD80,
        visDescSlots=0x2E27A8, visFrameTime=0x2E1738, visFrameStep=0x2E1748, visMainCam=0x2E1750, visMapCam=0x2D8710,
        visGatePtr=0x2E1928, visSearchFlag=0x2EA03C, visMeteoCam=0x19978F, visGraphObjVtbl=0x23BF18,
        visCollectThunk=0x1D4EB3, visCollectIat=0x22E368, visRainVtbl=0x23BBF0, visRainSlot0=0xA3C60,
        visRainDraw=0xC9FD0, visRainDrawIat=0x22E0B0, visProvVtbl=0x23BBA8, visProvSlot0=0xC9B30,
        visProvCollect=0xC9C70, visProvRainCall=0xC9E15, visProvSnowCall=0xC9E3A, visProvTypes=0xC9DC0,
        visProvBuild=0xC9E5C, visProvSnow=0xC9ECB, visProvInit=0xC9C26,
        ngLodsVtbl=0x5A018, ngParse=0x3E360, ngParseParams=0x3E5D5, ngParseWalk=0x3EC9B, ngFetchCallSite=0x3DE8E,
        ngFetchCall=0x3DF14, ngFetch=0x37980, ngFetchCopy=0x379E1, ngGetName=0x41FB0, ngSlotsInit=0x36EA0,
        ngLodCtor=0x3BE33, ngFirstLod=0x42AE1, ngUpdateTextures=0x37BF0, ngReloadReset=0x38770,
        ngCookieClone=0x36670,
        trShipPosition=0x13CAD0, edShapePosition=0x10A20,
        wxRainShare=0x174AC,
        exeGlobalViewVtbl=0x138FE10, exeLsoGetter=0xE20940,  # from the first runs' logs (2026-12-09 14:07, 14:27)
    ),
    # Ported 2026-12-17 (docs/FINDINGS.md "Port to DCS 2.9.34.31370").
    '2.9.34.31370': dict(
        COMMON,
        visPlatSetup=0xBD330,
        visPlatSetupRet=0xBD385,
        visPlatOverlay=0xBC5C0,
        visHullFn=0xCF150,
        visHullSite=0xCF184,
        visHullRefresh=0xCF293,
        visObjMatrix=0x125EC0,
        visMapSite=0x199D6F,
        visMapAfterCall=0x199DAD,
        visSearchFn=0x19F900,
        visEnforceMfd=0x194270,
        visSmrgVtbl=0x242188,
        visExtraCallSite=0x1912DE,
        visExtraCall=0x191301,
        visDescAssign=0x185040,
        visDescDtor=0xBC100,
        visDescCtor=0xBBD80,
        visDescSlots=0x2E26A8,
        visFrameTime=0x2E1638,
        visFrameStep=0x2E1648,
        visMainCam=0x2E1650,
        visMapCam=0x2D8610,
        visGatePtr=0x2E1828,
        visSearchFlag=0x2E9F3C,
        visMeteoCam=0x1997CF,
        visGraphObjVtbl=0x23BF18,
        visCollectThunk=0x1D4CD3,
        visCollectIat=0x22E368,
        visRainVtbl=0x23BBF0,
        visRainSlot0=0xA3C60,
        visRainDraw=0xC9FD0,
        visRainDrawIat=0x22E0B0,
        visProvVtbl=0x23BBA8,
        visProvSlot0=0xC9B30,
        visProvCollect=0xC9C70,
        visProvRainCall=0xC9E15,
        visProvSnowCall=0xC9E3A,
        visProvTypes=0xC9DC0,
        visProvBuild=0xC9E5C,
        visProvSnow=0xC9ECB,
        visProvInit=0xC9C26,
        ngLodsVtbl=0x5A018,
        ngParse=0x3E360,
        ngParseParams=0x3E5D5,
        ngParseWalk=0x3EC9B,
        ngFetchCallSite=0x3DE8E,
        ngFetchCall=0x3DF14,
        ngFetch=0x37980,
        ngFetchCopy=0x379E1,
        ngGetName=0x41FB0,
        ngSlotsInit=0x36EA0,
        ngLodCtor=0x3BE33,
        ngFirstLod=0x42AE1,
        ngUpdateTextures=0x37BF0,
        ngReloadReset=0x38770,
        ngCookieClone=0x36670,
        gcSetCloud=0x189E0,
        gcUpdate=0x18BE0,
        gcUpdEntry=0x18BF9,
        gcUpdOrigin=0x190AC,
        gcUpdUpload=0x19518,
        enSide=0xA08E8,
        enCtxRestore=0x52883,
        enRopeFn=0x63BD0,
        enRopeLoop=0x63C60,
        enRopeFirst=0x63D64,
        enRopeVisible=0x63D6F,
        enRopeShadow=0x63E4D,
        enRopePoints=0x635D0,
        enRopeMinus=0x636A0,
        wxRainShare=0x174AC,
        trShipPosition=0x13CAE0,
        edShapePosition=0x10A20,
        exeGlobalViewVtbl=0x13F1030,  # from the first run's log (2026-12-17 17:06)
        exeLsoGetter=0xE28030,  # from the first run's log (2026-12-17 17:17)
    ),
}

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')


def tag(build):
    return 'sigs_' + build.replace('.', '_')


def addr(build, name):
    """An address by field name, or (name, delta)."""
    if isinstance(name, tuple):
        return BUILDS[build][name[0]] + name[1]
    return BUILDS[build][name]


def check():
    names = [f for f, _, _ in FIELDS]
    assert len(names) == len(set(names)), 'duplicate field'
    for b, v in BUILDS.items():
        missing = [n for n in names if n not in v]
        extra = [n for n in v if n not in names]
        if missing or extra:
            raise SystemExit('%s: missing %s, unknown %s' % (b, missing, extra))
        zero = [n for n in names if v[n] == 0 and n != 'exeLsoGetter']
        if zero:
            raise SystemExit('%s: 0 for %s' % (b, zero))


def write(path, lines):
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(lines) + '\n')


def main():
    check()
    head = '// Generated by tools/dcs_builds.py - do not edit.'
    fields = [head, '// Every DCS address ILARTS uses (an RVA in the module named). Included inside namespace lsodiag.',
              'struct DcsAddrs {']
    for f, mod, what in FIELDS:
        fields.append('    uintptr_t %s;  // %s: %s' % (f, mod, what))
    fields.append('};')
    write(os.path.join(ROOT, 'src', 'dcs_addrs.inc'), fields)

    table = [head, '// The supported DCS builds, oldest first. Included by dcs_build.cpp inside namespace lsodiag.',
             'const DcsBuild kBuilds[] = {']
    for b, v in BUILDS.items():
        vals = ', '.join('0x%X' % v[f] for f, _, _ in FIELDS)
        table.append('    {"%s", {%s}},' % (b, vals))
    table.append('};')
    write(os.path.join(ROOT, 'src', 'dcs_builds.inc'), table)

    sigs = [head, '// Each build\'s code fingerprints (tools/gen_compat.py). Included by compat.cpp inside its namespace.']
    for b in BUILDS:
        p = os.path.join(ROOT, 'src', 'compat', tag(b) + '.inc')
        if not os.path.exists(p):
            raise SystemExit('%s missing: run tools/gen_compat.py with DCS %s installed' % (p, b))
        sigs.append('#include "compat/%s.inc"' % tag(b))
    sigs.append('const BuildSigs kBuildSigs[] = {')
    for b in BUILDS:
        sigs.append('    {"%s", %s::kSigs, _countof(%s::kSigs)},' % (b, tag(b), tag(b)))
    sigs.append('};')
    write(os.path.join(ROOT, 'src', 'compat', 'sigs_index.inc'), sigs)
    print('%d builds, %d addresses each' % (len(BUILDS), len(FIELDS)))


if __name__ == '__main__':
    main()
