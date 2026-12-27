# ビルの素材を作る。窓・外壁・床・断面を、頂点の色と模様の座標（Tower.cpp の PaintUV）で描き分ける。
# 直したら Tools/make_assets.sh で作り直す。結果は Content に保存済み
import unreal
P = '/Game/M_Building'
L = unreal.MaterialEditingLibrary
MP = unreal.MaterialProperty
def pin(name):
    c = unreal.CustomInput(); c.set_editor_property('input_name', name); return c
if not unreal.EditorAssetLibrary.does_asset_exist(P):
    m = unreal.AssetToolsHelpers.get_asset_tools().create_asset('M_Building', '/Game', unreal.Material, unreal.MaterialFactoryNew())
    m.set_editor_property('used_with_geometry_collections', True)
    def node(cls, **props):
        e = L.create_material_expression(m, cls, 0, 0)
        for k, v in props.items(): e.set_editor_property(k, v)
        return e
    def link(a, b, to, out=''):
        assert L.connect_material_expressions(a, out, b, to), (a.get_name(), b.get_name(), to)
    # 返り値：色とガラスの度合い
    code = '''
float2 w = max(fwidth(UV), 1e-4);
if (UV.x > 15)  // 断面：砂利まじりの生のコンクリート
{
    float2 p = (UV - 20) * 5; float2 c = floor(p);
    float n = frac(sin(dot(c, float2(12.9898, 78.233))) * 43758.5453);
    float fade = saturate(1 - max(fwidth(p).x, fwidth(p).y));
    return float4(Col * (1 + (n - 0.5) * 0.35 * fade), 0);
}
if (UV.x > 1.5) return float4(Col, 0); // 床・柱など
// 外壁の板：下が腰壁、上が3枚の窓
float sill = smoothstep(0.27 - w.y, 0.27 + w.y, UV.y) * (1 - smoothstep(0.965 - w.y, 0.965 + w.y, UV.y));
float side = smoothstep(0.02 - w.x, 0.02 + w.x, UV.x) * (1 - smoothstep(0.98 - w.x, 0.98 + w.x, UV.x));
float3 cell = float3(UV.x * 3, floor(UV.x * 3), 0);
float bar = 0.03, bw = w.x * 3;
float d = min(frac(cell.x), 1 - frac(cell.x));
float mull = lerp(smoothstep(bar - bw, bar + bw, d), 1 - 2 * bar, saturate(bw * 2 - 0.5));
float glass = sill * side * mull;
float h = frac(sin((cell.y + 1) * 17.31 + Rnd * 311.7) * 43758.5453);
float h2 = frac(h * 91.7);
float up = saturate((UV.y - 0.27) / 0.7);
float3 g = lerp(float3(0.045, 0.10, 0.15), float3(0.16, 0.33, 0.44), up * 0.7 + h * 0.3); // 空を映したような濃淡
float blind = step(0.8, h2) * smoothstep(0.75 - h * 0.5 - w.y, 0.75 - h * 0.5 + w.y, up);
g = lerp(g, float3(0.62, 0.60, 0.54), blind * 0.75);
g = lerp(g, float3(0.95, 0.68, 0.32), step(0.97, h) * 0.6); // 明かりのついた部屋
float3 wall = Col * (UV.y < 0.27 ? 0.86 + 0.14 * step(0.03, UV.y) : 1.0);
return float4(lerp(wall, g, glass), glass * (1 - blind * 0.7));
'''
    uv = node(unreal.MaterialExpressionTextureCoordinate)
    vc = node(unreal.MaterialExpressionVertexColor)
    body = node(unreal.MaterialExpressionCustom, code=code, output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT4, inputs=[pin(n) for n in ('UV', 'Col', 'Rnd')])
    link(uv, body, 'UV'); link(vc, body, 'Col'); link(vc, body, 'Rnd', 'A')
    rgb = node(unreal.MaterialExpressionComponentMask, r=True, g=True, b=True, a=False); link(body, rgb, '')
    glass = node(unreal.MaterialExpressionComponentMask, r=False, g=False, b=False, a=True); link(body, glass, '')
    def mix(a, b):
        e = node(unreal.MaterialExpressionLinearInterpolate, const_a=a, const_b=b); link(glass, e, 'Alpha'); return e
    assert L.connect_material_property(rgb, '', MP.MP_BASE_COLOR)
    assert L.connect_material_property(mix(0.9, 0.14), '', MP.MP_ROUGHNESS)
    assert L.connect_material_property(mix(0.3, 0.9), '', MP.MP_SPECULAR)
    L.recompile_material(m)
    unreal.EditorAssetLibrary.save_asset(P)
unreal.log('M_Building ready')
