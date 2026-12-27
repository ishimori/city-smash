# 光の線の素材を作る。M_Beam=レーザー（手前のビルにも重ねて見せる）、M_Pillar=衛星からの柱（手前のビルに隠れる）。明るさは Power、色は Color で変える。
# 直したら Tools/make_assets.sh で作り直す。結果は Content に保存済み
import os, unreal
NAME = os.environ.get('ASSET', 'M_Beam')
P = '/Game/' + NAME
L = unreal.MaterialEditingLibrary
MP = unreal.MaterialProperty
if not unreal.EditorAssetLibrary.does_asset_exist(P):
    m = unreal.AssetToolsHelpers.get_asset_tools().create_asset(NAME, '/Game', unreal.Material, unreal.MaterialFactoryNew())
    m.set_editor_property('blend_mode', unreal.BlendMode.BLEND_ADDITIVE)
    m.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property('disable_depth_test', NAME == 'M_Beam')  # 貫いている所が、ビルの向こうでも見えるように
    def node(cls, **props):
        e = L.create_material_expression(m, cls, 0, 0)
        for k, v in props.items(): e.set_editor_property(k, v)
        return e
    def link(a, b, to, out=''):
        assert L.connect_material_expressions(a, out, b, to), (a.get_name(), b.get_name(), to)
    color = node(unreal.MaterialExpressionVectorParameter, parameter_name='Color', default_value=unreal.LinearColor(0.1, 0.8, 1, 1))
    power = node(unreal.MaterialExpressionScalarParameter, parameter_name='Power', default_value=1)
    # 真ん中ほど明るく、縁ほど薄く。線に沿って見ても暗くならないように、線と直角な向きだけで決める。中を明るさのむらが奥へ流れる
    src = {'Look': node(unreal.MaterialExpressionCameraVectorWS), 'Face': node(unreal.MaterialExpressionPixelNormalWS),
        'Axis': node(unreal.MaterialExpressionVectorParameter, parameter_name='Axis', default_value=unreal.LinearColor(1, 0, 0, 0)),
        'Pos': node(unreal.MaterialExpressionWorldPosition, world_position_shader_offset=unreal.WorldPositionIncludedOffsets.WPT_CAMERA_RELATIVE), 'T': node(unreal.MaterialExpressionTime)}
    names = []
    for n in src:
        names.append(unreal.CustomInput()); names[-1].set_editor_property('input_name', n)
    soft = node(unreal.MaterialExpressionCustom, output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT1, inputs=names, code="""
float3 A = Axis.xyz, c = normalize(Look - A * dot(Look, A) + 1e-5);
float u = dot(Pos, A); float3 q = Pos - A * u;
float flow = 0.80 + 0.13 * sin(u * 0.0032 - T * 24 + 2 * sin(dot(q, float3(0.006, 0.008, 0.010)))) + 0.09 * sin(u * 0.0097 - T * 41 + dot(q, float3(0.006, -0.009, 0.008)));
return pow(saturate(dot(c, Face)), 1.8) * (abs(dot(Face, A)) < 0.9 ? 1 : 0) * flow;""")
    for n, e in src.items(): link(e, soft, n)
    a = node(unreal.MaterialExpressionMultiply); link(color, a, 'A'); link(power, a, 'B')
    b = node(unreal.MaterialExpressionMultiply); link(a, b, 'A'); link(soft, b, 'B')
    assert L.connect_material_property(b, '', MP.MP_EMISSIVE_COLOR)
    L.recompile_material(m)
    unreal.EditorAssetLibrary.save_asset(P)
unreal.log(NAME + ' ready')
