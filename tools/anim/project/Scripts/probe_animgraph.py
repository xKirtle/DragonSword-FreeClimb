import unreal
names = [n for n in dir(unreal) if n.startswith('AnimGraphNode_') and any(k in n for k in ('TwoBone','LinkedInput','Root','CCDIK','FABRIK','LegIK','SaveCached'))]
print('FCP nodes', names)
for lib in ('BlueprintEditorLibrary','AnimationBlueprintLibrary','AnimationLibrary','EditorAssetLibrary'):
    c = getattr(unreal, lib, None)
    if c: print('FCP', lib, [m for m in dir(c) if not m.startswith('_') and any(k in m.lower() for k in ('node','graph','compile','variable','create'))])
print('FCP factory', hasattr(unreal, 'AnimBlueprintFactory'))
