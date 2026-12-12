r"""Create /Game/WarData/M_FpvWarGlass: a lit translucent glass material for War Mode windows / partitions.

Parameters: Color (vector, base colour / tint), Opacity (scalar). Used on instanced static meshes.
Run (editor closed):
    & "D:\Epic\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "D:\Code\SentientFPV\unreal\SentientFPV\SentientFPV.uproject" -run=pythonscript -script="D:\Code\SentientFPV\unreal\SentientFPV\Tools\make_war_glass.py" -unattended -nosplash
"""
import unreal

PATH, NAME = "/Game/WarData", "M_FpvWarGlass"
FULL = f"{PATH}/{NAME}"
EAL = unreal.EditorAssetLibrary
MEL = unreal.MaterialEditingLibrary

if EAL.does_asset_exist(FULL):
    EAL.delete_asset(FULL)
mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(NAME, PATH, unreal.Material, unreal.MaterialFactoryNew())
mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
for mode in ("TLM_SURFACE_PER_PIXEL_LIGHTING", "TLM_SURFACE", "TLM_VOLUMETRIC_PER_VERTEX_DIRECTIONAL"):
    v = getattr(unreal.TranslucencyLightingMode, mode, None)
    if v is not None:
        try:
            mat.set_editor_property("translucency_lighting_mode", v)
            break
        except Exception:
            pass
mat.set_editor_property("two_sided", True)
for prop in ("used_with_instanced_static_meshes",):
    try:
        mat.set_editor_property(prop, True)
    except Exception as e:
        unreal.log_warning(f"glass: {prop}: {e}")

col = MEL.create_material_expression(mat, unreal.MaterialExpressionVectorParameter, -500, -100)
col.set_editor_property("parameter_name", "Color")
col.set_editor_property("default_value", unreal.LinearColor(0.55, 0.72, 0.82, 1.0))
op = MEL.create_material_expression(mat, unreal.MaterialExpressionScalarParameter, -500, 120)
op.set_editor_property("parameter_name", "Opacity")
op.set_editor_property("default_value", 0.18)
rough = MEL.create_material_expression(mat, unreal.MaterialExpressionConstant, -500, 250)
rough.set_editor_property("r", 0.04)
spec = MEL.create_material_expression(mat, unreal.MaterialExpressionConstant, -500, 330)
spec.set_editor_property("r", 0.9)
MEL.connect_material_property(col, "", unreal.MaterialProperty.MP_BASE_COLOR)
MEL.connect_material_property(op, "", unreal.MaterialProperty.MP_OPACITY)
MEL.connect_material_property(rough, "", unreal.MaterialProperty.MP_ROUGHNESS)
MEL.connect_material_property(spec, "", unreal.MaterialProperty.MP_SPECULAR)
MEL.recompile_material(mat)
EAL.save_asset(FULL)
m = unreal.load_asset(FULL)
unreal.log(f"FPVGLASS created {FULL}: blend {m.get_editor_property('blend_mode')}, lighting {m.get_editor_property('translucency_lighting_mode')}")
