# 塗装の素材を作る（ヘリ・ミサイルなど、Shapes.cpp で作った形に使う）。色は頂点の色、つやは頂点の透明度。
# 直したら Tools/make_assets.sh で作り直す。結果は Content に保存済み
import unreal
P = '/Game/M_Paint'
L = unreal.MaterialEditingLibrary
MP = unreal.MaterialProperty
if not unreal.EditorAssetLibrary.does_asset_exist(P):
    m = unreal.AssetToolsHelpers.get_asset_tools().create_asset('M_Paint', '/Game', unreal.Material, unreal.MaterialFactoryNew())
    m.set_editor_property('used_with_instanced_static_meshes', True)
    def node(cls, **props):
        e = L.create_material_expression(m, cls, 0, 0)
        for k, v in props.items(): e.set_editor_property(k, v)
        return e
    def link(a, b, to, out=''):
        assert L.connect_material_expressions(a, out, b, to), (a.get_name(), b.get_name(), to)
    vc = node(unreal.MaterialExpressionVertexColor)
    power = node(unreal.MaterialExpressionPower, const_exponent=2.2)  # 頂点の色はsRGBで入ってくるので戻す
    link(vc, power, 'Base')
    rough = node(unreal.MaterialExpressionLinearInterpolate, const_a=0.8, const_b=0.12); link(vc, rough, 'Alpha', 'A')
    assert L.connect_material_property(power, '', MP.MP_BASE_COLOR)
    assert L.connect_material_property(rough, '', MP.MP_ROUGHNESS)
    L.recompile_material(m)
    unreal.EditorAssetLibrary.save_asset(P)
unreal.log('M_Paint ready')
