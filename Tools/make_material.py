# 頂点カラーをそのまま塗る素材を1つ作る（1回だけ実行。結果はContentに保存済み）
import unreal
P = '/Game/M_Building'
if not unreal.EditorAssetLibrary.does_asset_exist(P):
    m = unreal.AssetToolsHelpers.get_asset_tools().create_asset('M_Building', '/Game', unreal.Material, unreal.MaterialFactoryNew())
    L = unreal.MaterialEditingLibrary
    vc = L.create_material_expression(m, unreal.MaterialExpressionVertexColor, -400, 0)
    L.connect_material_property(vc, '', unreal.MaterialProperty.MP_BASE_COLOR)
    r = L.create_material_expression(m, unreal.MaterialExpressionConstant, -400, 200)
    r.set_editor_property('r', 0.9)
    L.connect_material_property(r, '', unreal.MaterialProperty.MP_ROUGHNESS)
    m.set_editor_property('used_with_geometry_collections', True)
    L.recompile_material(m)
    unreal.EditorAssetLibrary.save_asset(P)
unreal.log('M_Building ready')
