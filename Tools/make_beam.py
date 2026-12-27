# 光の線（レーザー）の素材を作る。明るさは Power、色は Color で変える。
# 直したら Tools/make_assets.sh で作り直す。結果は Content に保存済み
import unreal
P = '/Game/M_Beam'
L = unreal.MaterialEditingLibrary
MP = unreal.MaterialProperty
if not unreal.EditorAssetLibrary.does_asset_exist(P):
    m = unreal.AssetToolsHelpers.get_asset_tools().create_asset('M_Beam', '/Game', unreal.Material, unreal.MaterialFactoryNew())
    m.set_editor_property('blend_mode', unreal.BlendMode.BLEND_ADDITIVE)
    m.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property('disable_depth_test', True)  # 貫いている所が、ビルの向こうでも見えるように
    def node(cls, **props):
        e = L.create_material_expression(m, cls, 0, 0)
        for k, v in props.items(): e.set_editor_property(k, v)
        return e
    def link(a, b, to, out=''):
        assert L.connect_material_expressions(a, out, b, to), (a.get_name(), b.get_name(), to)
    color = node(unreal.MaterialExpressionVectorParameter, parameter_name='Color', default_value=unreal.LinearColor(0.1, 0.8, 1, 1))
    power = node(unreal.MaterialExpressionScalarParameter, parameter_name='Power', default_value=1)
    # 真ん中ほど明るく、縁ほど薄く。線に沿って見ても暗くならないように、線と直角な向きだけで決める。端のふたは消す
    look, face, axis = node(unreal.MaterialExpressionCameraVectorWS), node(unreal.MaterialExpressionPixelNormalWS), node(unreal.MaterialExpressionObjectOrientation)
    names = []
    for n in ('Look', 'Face', 'Axis'):
        names.append(unreal.CustomInput()); names[-1].set_editor_property('input_name', n)
    soft = node(unreal.MaterialExpressionCustom, output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT1,
        code='float3 c = normalize(Look - Axis * dot(Look, Axis) + 1e-5); return pow(saturate(dot(c, Face)), 1.8) * (abs(dot(Face, Axis)) < 0.7 ? 1 : 0);',
        inputs=names)
    link(look, soft, 'Look'); link(face, soft, 'Face'); link(axis, soft, 'Axis')
    a = node(unreal.MaterialExpressionMultiply); link(color, a, 'A'); link(power, a, 'B')
    b = node(unreal.MaterialExpressionMultiply); link(a, b, 'A'); link(soft, b, 'B')
    assert L.connect_material_property(b, '', MP.MP_EMISSIVE_COLOR)
    L.recompile_material(m)
    unreal.EditorAssetLibrary.save_asset(P)
unreal.log('M_Beam ready')
