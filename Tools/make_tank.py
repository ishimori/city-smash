# 戦車の素材を作る。塗装のむら・はげた角・砂ぼこり・金属の照り返し・光る所を、1つの素材で描き分ける。
# 面の種類は模様の座標（Shapes.cpp の Make）、もとの位置は2番目と3番目の座標で受け取る。
# 直したら Tools/make_assets.sh M_Tank で作り直す。結果は Content に保存済み
import unreal
P = '/Game/M_Tank'
L = unreal.MaterialEditingLibrary
MP = unreal.MaterialProperty
if not unreal.EditorAssetLibrary.does_asset_exist(P):
    m = unreal.AssetToolsHelpers.get_asset_tools().create_asset('M_Tank', '/Game', unreal.Material, unreal.MaterialFactoryNew())
    m.set_editor_property('used_with_instanced_static_meshes', True)
    def node(cls, **props):
        e = L.create_material_expression(m, cls, 0, 0)
        for k, v in props.items(): e.set_editor_property(k, v)
        return e
    def link(a, b, to, out=''):
        assert L.connect_material_expressions(a, out, b, to), (a.get_name(), b.get_name(), to)
    def pin(name):
        c = unreal.CustomInput(); c.set_editor_property('input_name', name); return c
    def custom(code, size, **src):
        e = node(unreal.MaterialExpressionCustom, code=code, output_type=size, inputs=[pin(n) for n in src])
        for n, s in src.items(): link(s[0] if isinstance(s, tuple) else s, e, n, s[1] if isinstance(s, tuple) else '')
        return e
    F3, F4 = unreal.CustomMaterialOutputType.CMOT_FLOAT3, unreal.CustomMaterialOutputType.CMOT_FLOAT4
    vc = node(unreal.MaterialExpressionVertexColor)
    uv, xy, zz = [node(unreal.MaterialExpressionTextureCoordinate, coordinate_index=i) for i in range(3)]
    normal, eye, tm = node(unreal.MaterialExpressionVertexNormalWS), node(unreal.MaterialExpressionCameraVectorWS), node(unreal.MaterialExpressionTime)
    def cpd(name, i): return node(unreal.MaterialExpressionScalarParameter, parameter_name=name, default_value=0.0, use_custom_primitive_data=True, primitive_data_index=i)
    # 返り値：色とざらつき。種類 0=塗装 1=夜の明かり 2=金属 3=いつも光る 4=塗装のはげた角 5=しま
    skin = custom('''
int kind = (int)(UV.x + 0.5);
float3 P = float3(XY, ZZ.x), c = pow(max(Col, 0), 2.2);
float n[3]; float s[3] = { 95, 26, 7 };
for (int o = 0; o < 3; ++o)
{
    float3 p = P / s[o] + o * 17.3, i = floor(p), f = frac(p); f = f * f * (3 - 2 * f);
    float v[8];
    for (int k = 0; k < 8; ++k) v[k] = frac(sin(dot(i + float3(k & 1, (k >> 1) & 1, k >> 2), float3(12.99, 78.23, 37.72))) * 43758.5453);
    n[o] = lerp(lerp(lerp(v[0], v[1], f.x), lerp(v[2], v[3], f.x), f.y), lerp(lerp(v[4], v[5], f.x), lerp(v[6], v[7], f.x), f.y), f.z);
}
float rough = lerp(0.8, 0.12, Gloss);
if (kind == 1 || kind == 3) return float4(c, rough);
float3 bare = float3(0.50, 0.49, 0.47);
if (kind == 5)
{
    float d = frac((P.y + P.z) / 74), w = max(fwidth(P.y + P.z) / 74, 1e-4);
    c = lerp(float3(0.02, 0.02, 0.022), float3(0.95, 0.52, 0.02), smoothstep(0.5 - w, 0.5 + w, d) * (1 - smoothstep(1 - 2 * w, 1, d)));
}
if (kind == 2) { c *= 0.7 + 0.6 * n[1]; rough += (n[2] - 0.5) * 0.25; }
else
{
    c *= 0.86 + 0.28 * n[0];
    float chip = kind == 4 ? smoothstep(0.42, 0.56, n[1] * 0.6 + n[2] * 0.4) : smoothstep(0.80, 0.84, n[1] * 0.72 + n[2] * 0.28); // 角はよくはげ、平らな所は少しだけはげる
    c = lerp(kind == 4 ? c * 1.35 + 0.02 : c, bare, chip * 0.85); rough = lerp(rough, 0.35, chip);
}
float dust = saturate(n[0] * 1.5 - 0.62 + (n[1] - 0.5) * 0.5) * (0.10 + 0.18 * saturate(N.z)); // 上を向いた面に、むらのある砂ぼこり
c = lerp(c, float3(0.36, 0.30, 0.22), dust); rough = lerp(rough, 0.9, dust);
return float4(c, saturate(rough));
''', F4, UV=uv, XY=xy, ZZ=zz, Col=vc, Gloss=(vc, 'A'), N=normal)
    rgb = node(unreal.MaterialExpressionComponentMask, r=True, g=True, b=True, a=False); link(skin, rgb, '')
    rough = node(unreal.MaterialExpressionComponentMask, r=False, g=False, b=False, a=True); link(skin, rough, '')
    # 空と地面の映り込みは計算していないので、それらしい色を足す。Heat=砲身などの熱さ
    shine = custom('''
int kind = (int)(UV.x + 0.5);
if (kind == 1) return C * (Lit * 5 + 0.25);
if (kind == 3) return C * (1.5 + 0.25 * sin(Time * 3 + ZZ.x * 0.02) + Heat * 9);
float3 R = reflect(-V, N);
float3 sky = lerp(float3(0.80, 0.84, 0.86), float3(0.22, 0.42, 0.72), smoothstep(0.05, 0.8, R.z));
float3 env = lerp(float3(0.10, 0.095, 0.085), sky, smoothstep(-0.12, 0.10, R.z));
float soft = 1 - Rough, nv = saturate(dot(N, V));
float3 f0 = kind == 2 ? 0.12 + C * 0.5 : 0.045;
float3 f = f0 + (1 - f0) * pow(1 - nv, 5) * soft * 0.6;
float day = lerp(1, 0.22, saturate(Lit * 1.2));
return (env * f * (0.35 + 0.9 * soft) + C * (0.09 + 0.13 * saturate(N.z * 0.5 + 0.5))) * day * float3(1, 1, 1.0 + 0.25 * saturate(Lit));
''', F3, UV=uv, ZZ=zz, C=rgb, Rough=rough, N=normal, V=eye, Time=tm, Lit=cpd('Lit', 0), Heat=cpd('Heat', 1))
    assert L.connect_material_property(rgb, '', MP.MP_BASE_COLOR)
    assert L.connect_material_property(rough, '', MP.MP_ROUGHNESS)
    assert L.connect_material_property(shine, '', MP.MP_EMISSIVE_COLOR)
    L.recompile_material(m)
    unreal.EditorAssetLibrary.save_asset(P)
unreal.log('M_Tank ready')
