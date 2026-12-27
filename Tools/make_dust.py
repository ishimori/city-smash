# 土煙・炎・火花の素材を作る。直したら Tools/make_assets.sh で作り直す。結果は Content に保存済み
import unreal
P = '/Game/M_Dust'
L = unreal.MaterialEditingLibrary
MP = unreal.MaterialProperty
def pin(name):
    c = unreal.CustomInput(); c.set_editor_property('input_name', name); return c
if not unreal.EditorAssetLibrary.does_asset_exist(P):
    m = unreal.AssetToolsHelpers.get_asset_tools().create_asset('M_Dust', '/Game', unreal.Material, unreal.MaterialFactoryNew())
    m.set_editor_property('blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property('two_sided', True)
    m.set_editor_property('used_with_instanced_static_meshes', True)
    def node(cls, **props):
        e = L.create_material_expression(m, cls, 0, 0)
        for k, v in props.items(): e.set_editor_property(k, v)
        return e
    def link(a, b, to, out=''):
        assert L.connect_material_expressions(a, out, b, to), (a.get_name(), b.get_name(), to)
    # 0=濃さ 1=形の番号（負なら火花） 2=明るさ 3=熱さ（1で炎、0で煙）
    data = [node(unreal.MaterialExpressionPerInstanceCustomData, data_index=i, const_default_value=0.0) for i in range(4)]
    code = '''
float2 p = (UV - 0.5) * 2;
float r = length(p);
if (Seed < 0) { float s = saturate(1 - r); return float4(float3(9, 3.6, 0.7) * (0.4 + s), s * Amount); } // 火花
float n = Fbm * 0.5 + 0.5;
float edge = saturate(1 - r - (1 - n) * 0.55);
float a = smoothstep(0.0, 0.42, edge) * Amount;
float lit = saturate(0.42 + 0.38 * dot(p, float2(LightX, LightY)) + (n - 0.5) * 0.9);
float3 smoke = lerp(float3(0.27, 0.23, 0.19), float3(0.86, 0.79, 0.69), lit) * Bright;
float hot = saturate(Heat * 1.5 - 0.5 + (n - 0.5) * 1.6 + edge * 0.5 * Heat) * saturate(Heat * 4);
float3 fire = lerp(float3(1.6, 0.16, 0.02), float3(7, 3.1, 0.7), hot * hot);
return float4(lerp(smoke, fire, smoothstep(0.05, 0.5, hot)), a);
'''
    uv = node(unreal.MaterialExpressionTextureCoordinate)
    # もやもやした形：板の座標に番号を足して、煙ごとに違う模様にする
    pos = node(unreal.MaterialExpressionCustom, code='return float3(UV * 2.3, Seed);', output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT3,
               inputs=[pin('UV'), pin('Seed')])
    link(uv, pos, 'UV'); link(data[1], pos, 'Seed')
    noise = node(unreal.MaterialExpressionNoise, noise_function=unreal.NoiseFunction.NOISEFUNCTION_GRADIENT_TEX3D, levels=3, scale=1.0, output_min=-1.0, output_max=1.0, turbulence=False)
    link(pos, noise, '')
    names = ['UV', 'Fbm', 'Amount', 'LightX', 'LightY', 'Bright', 'Seed', 'Heat']
    body = node(unreal.MaterialExpressionCustom, code=code, output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT4,
                inputs=[pin(n) for n in names])
    lx = node(unreal.MaterialExpressionConstant, r=0.35); ly = node(unreal.MaterialExpressionConstant, r=-0.9)
    for src, n in ((uv, 'UV'), (noise, 'Fbm'), (data[0], 'Amount'), (lx, 'LightX'), (ly, 'LightY'), (data[2], 'Bright'), (data[1], 'Seed'), (data[3], 'Heat')): link(src, body, n)
    rgb = node(unreal.MaterialExpressionComponentMask, r=True, g=True, b=True, a=False); link(body, rgb, '')
    alpha = node(unreal.MaterialExpressionComponentMask, r=False, g=False, b=False, a=True); link(body, alpha, '')
    fade = node(unreal.MaterialExpressionDepthFade, fade_distance_default=350.0); link(alpha, fade, 'Opacity')
    assert L.connect_material_property(rgb, '', MP.MP_EMISSIVE_COLOR)
    assert L.connect_material_property(fade, '', MP.MP_OPACITY)
    L.recompile_material(m)
    unreal.EditorAssetLibrary.save_asset(P)
unreal.log('M_Dust ready')
