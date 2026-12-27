# 夜、街灯の下や車の前の地面に落ちる明かりの素材を作る（平らな板に、丸くぼけた光を足す）。明るさは部品の値0番。
# 直したら Tools/make_assets.sh で作り直す。結果は Content に保存済み
import unreal
P = '/Game/M_Glow'
L = unreal.MaterialEditingLibrary
MP = unreal.MaterialProperty
if not unreal.EditorAssetLibrary.does_asset_exist(P):
    m = unreal.AssetToolsHelpers.get_asset_tools().create_asset('M_Glow', '/Game', unreal.Material, unreal.MaterialFactoryNew())
    m.set_editor_property('blend_mode', unreal.BlendMode.BLEND_ADDITIVE)
    m.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property('used_with_instanced_static_meshes', True)
    uv = L.create_material_expression(m, unreal.MaterialExpressionTextureCoordinate, 0, 0)
    lit = L.create_material_expression(m, unreal.MaterialExpressionScalarParameter, 0, 0)
    for k, v in dict(parameter_name='Lit', default_value=0.0, use_custom_primitive_data=True, primitive_data_index=0).items(): lit.set_editor_property(k, v)
    pins = []
    for n in ('UV', 'Lit'):
        pins.append(unreal.CustomInput()); pins[-1].set_editor_property('input_name', n)
    c = L.create_material_expression(m, unreal.MaterialExpressionCustom, 0, 0)
    c.set_editor_property('inputs', pins)
    c.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    c.set_editor_property('code', 'float r = length(UV - 0.5) * 2; return float3(0.30, 0.17, 0.065) * pow(saturate(1 - r), 1.6) * Lit;')
    assert L.connect_material_expressions(uv, '', c, 'UV') and L.connect_material_expressions(lit, '', c, 'Lit')
    assert L.connect_material_property(c, '', MP.MP_EMISSIVE_COLOR)
    L.recompile_material(m)
    unreal.EditorAssetLibrary.save_asset(P)
unreal.log('M_Glow ready')
