# ビルの素材を作る。窓・外壁・床・断面を、頂点の色と模様の座標（Tower.cpp の PaintUV）で描き分ける。
# 直したら Tools/make_assets.sh で作り直す。結果は Content に保存済み
import os
import unreal
NAME = os.environ.get('ASSET', 'M_Building')
P = '/Game/' + NAME
CUT = NAME == 'M_BuildingCut' # 戦車に乗っている間だけ使う。視点と戦車の間の壁が抜けて見える
L = unreal.MaterialEditingLibrary
MP = unreal.MaterialProperty
def pin(name):
    c = unreal.CustomInput(); c.set_editor_property('input_name', name); return c
if not unreal.EditorAssetLibrary.does_asset_exist(P):
    m = unreal.AssetToolsHelpers.get_asset_tools().create_asset(NAME, '/Game', unreal.Material, unreal.MaterialFactoryNew())
    m.set_editor_property('used_with_geometry_collections', True)
    m.set_editor_property('used_with_instanced_static_meshes', True)
    def node(cls, **props):
        e = L.create_material_expression(m, cls, 0, 0)
        for k, v in props.items(): e.set_editor_property(k, v)
        return e
    def link(a, b, to, out=''):
        assert L.connect_material_expressions(a, out, b, to), (a.get_name(), b.get_name(), to)
    # 返り値：色とガラスの度合い。Shade=1棟ごとの壁の色合い（0はもとの色。Layout.h の Shade）
    code = '''
int sh = (int)(Shade + 0.5);
float3 tint = sh == 1 ? float3(1.22, 1.16, 1.05) : sh == 2 ? float3(0.70, 0.73, 0.80) : sh == 3 ? float3(1.16, 0.80, 0.66) : sh == 4 ? float3(0.82, 0.96, 1.02) : sh == 5 ? float3(1.08, 1.0, 0.78) : float3(1, 1, 1);
if (UV.x <= 15 && (UV.x >= -1 || (sh >= 6 && abs(N.z) < 0.5))) // 塗り替える街では、柱や窓枠など縦の面も同じ色にする。屋上と床はもとのまま
{
    Col *= tint;
    if (sh >= 6)
    {
        // もとの色を使わず塗り替える。16を超えるのはガラスの色を変える分
        float3 c = sh == 6 ? float3(0.42, 0.095, 0.045) : sh == 7 ? float3(0.24, 0.06, 0.04) : sh == 8 ? float3(0.80, 0.79, 0.76) : sh == 9 ? float3(0.70, 0.54, 0.33)
            : sh == 10 ? float3(0.045, 0.05, 0.06) : sh == 11 ? float3(0.07, 0.17, 0.30) : sh == 12 ? float3(0.78, 0.36, 0.32) : sh == 13 ? float3(0.27, 0.52, 0.66)
            : sh == 14 ? float3(0.80, 0.50, 0.10) : sh == 15 ? float3(0.33, 0.62, 0.42) : sh == 16 ? float3(0.62, 0.24, 0.09) : sh == 17 ? float3(0.70, 0.42, 0.10) : float3(0.03, 0.035, 0.045);
        Col = c * (0.88 + 0.35 * saturate(dot(Col, float3(0.3, 0.6, 0.1))));
        tint = sh == 11 ? float3(0.45, 0.80, 1.45) : sh == 17 || sh == 14 ? float3(2.0, 1.15, 0.45) : sh == 10 || sh == 18 ? float3(0.28, 0.30, 0.34) : 1;
    }
}
float2 w = max(fwidth(UV), 1e-4);
if (UV.x > 15)  // 断面：砂利まじりの生のコンクリート
{
    float2 p = (UV - 20) * 5; float2 c = floor(p);
    float n = frac(sin(dot(c, float2(12.9898, 78.233))) * 43758.5453);
    float fade = saturate(1 - max(fwidth(p).x, fwidth(p).y));
    return float4(Col * (1 + (n - 0.5) * 0.35 * fade), 0);
}
if (UV.x < -1 || UV.x > 9.5) return float4(Col, 0); // 床・柱など。10〜11は、目玉の建物の夜に光る面
// 外壁の板。整数部が模様の番号：0=事務所 1=れんが 2=ガラス 3=縦の柱 4=1階の店
int st = (int)floor((UV.x + 0.5) / 2);
float x = UV.x - st * 2, y = UV.y;
float n = 3, lo = 0.27, hi = 0.965, edge = 0.02, bar = 0.03; // 1枚に並ぶ窓の数、窓の下端と上端、左右の余白、窓の間の柱（窓1つ分を1とする）
if (st == 1) { n = 2; lo = 0.30; hi = 0.84; edge = 0; bar = 0.23; }
if (st == 2) { n = 4; lo = 0.12; hi = 0.995; edge = 0; bar = 0.025; }
if (st == 3) { n = 3; lo = 0.26; hi = 0.97; edge = 0; bar = 0.17; }
if (st == 4) { n = 2; lo = 0.10; hi = 0.70; edge = 0.03; bar = 0.02; }
float sill = smoothstep(lo - w.y, lo + w.y, y) * (1 - smoothstep(hi - w.y, hi + w.y, y));
float side = edge > 0 ? smoothstep(edge - w.x, edge + w.x, x) * (1 - smoothstep(1 - edge - w.x, 1 - edge + w.x, x)) : 1;
float cell = floor(x * n), bw = w.x * n;
float d = min(frac(x * n), 1 - frac(x * n));
float pane = lerp(smoothstep(bar - bw, bar + bw, d), 1 - 2 * bar, saturate(bw * 2 - 0.5));
float glass = sill * side * pane;
float h = frac(sin((cell + 1) * 17.31 + Rnd * 311.7) * 43758.5453);
float h2 = frac(h * 91.7);
float up = saturate((y - lo) / (hi - lo));
float3 g = lerp(float3(0.045, 0.10, 0.15), float3(0.16, 0.33, 0.44), up * 0.7 + h * 0.3); // 空を映したような濃淡
if (st == 2) g = lerp(float3(0.07, 0.20, 0.27), float3(0.22, 0.45, 0.55), up * 0.35 + frac(Rnd * 7.3) * 0.65) * lerp(1, tint, 0.8);
float blind = st == 2 || st == 4 ? 0 : step(0.8, h2) * smoothstep(0.75 - h * 0.5 - w.y, 0.75 - h * 0.5 + w.y, up);
g = lerp(g, float3(0.62, 0.60, 0.54), blind * 0.75);
g = lerp(g, float3(0.95, 0.68, 0.32), (st == 4 ? step(0.45, h) * (0.25 + 0.4 * up) : step(0.97, h) * 0.6)); // 明かりのついた部屋と店
float3 wall = Col * (y < lo ? 0.86 + 0.14 * step(0.03, y) : 1.0);
if (st == 1)
{
    // れんがの目地と、窓の上下の石
    float course = frac(y * 36), f = saturate(1.2 - w.y * 36 * 1.5);
    wall = Col * (1 - 0.28 * f * step(0.8, course)) * (1 + (frac(sin(floor(y * 36) * 12.9 + floor(x * 22) * 78.2) * 43758.5) - 0.5) * 0.25 * f);
    float stone = pane * (step(lo - 0.05, y) * step(y, lo) + step(hi, y) * step(y, hi + 0.06));
    wall = lerp(wall, float3(0.55, 0.50, 0.42), stone);
}
if (st == 3) wall = lerp(Col * 1.08, Col * 0.42, pane); // 縦の柱を明るく、窓の間を暗くして上へ通す
if (st == 4)
{
    // 店の看板。色は店ごとに変える
    float k = floor(Rnd * 5.99);
    float3 sign = k < 1 ? float3(0.50, 0.05, 0.04) : k < 2 ? float3(0.05, 0.22, 0.13) : k < 3 ? float3(0.05, 0.10, 0.28) : k < 4 ? float3(0.70, 0.40, 0.06) : k < 5 ? float3(0.10, 0.10, 0.11) : float3(0.60, 0.55, 0.45);
    wall = lerp(Col * 0.8, sign, step(0.74, y) * step(y, 0.95));
}
return float4(lerp(wall, g, glass), glass * (1 - blind * 0.7));
'''
    uv = node(unreal.MaterialExpressionTextureCoordinate)
    vc = node(unreal.MaterialExpressionVertexColor)
    body = node(unreal.MaterialExpressionCustom, code=code, output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT4, inputs=[pin(n) for n in ('UV', 'Col', 'Rnd', 'Shade', 'N')])
    # 壊れる前は外側だけの形（1棟ずつの値0番）、壊れた後は本物（6番）から色合いを受け取る。使わないほうは0
    shade = node(unreal.MaterialExpressionAdd)
    link(node(unreal.MaterialExpressionPerInstanceCustomData, data_index=0, const_default_value=0.0), shade, 'A')
    link(node(unreal.MaterialExpressionScalarParameter, parameter_name='Shade', default_value=0.0, use_custom_primitive_data=True, primitive_data_index=6), shade, 'B')
    link(shade, body, 'Shade'); link(node(unreal.MaterialExpressionVertexNormalWS), body, 'N')
    link(uv, body, 'UV'); link(vc, body, 'Col'); link(vc, body, 'Rnd', 'A')
    rgb = node(unreal.MaterialExpressionComponentMask, r=True, g=True, b=True, a=False); link(body, rgb, '')
    glass = node(unreal.MaterialExpressionComponentMask, r=False, g=False, b=False, a=True); link(body, glass, '')
    # 溶けるビル（ATower::Melt）。0=熱さ 1=始まってからの秒数 2=焦げ 3・4=柱の位置 5=柱から一番近い面までの距離。ふだんは全部0で、計算もしない
    melt = '''
if (Heat <= 0.001 && Char <= 0.001) return 0;
float n = 0, amp = 0.6; float3 p = WP / float3(330, 330, 1000); p.z += Time * 0.55; // 模様が下へ流れる
for (int o = 0; o < 3; ++o)
{
    float3 i = floor(p), f = frac(p); f = f * f * (3 - 2 * f);
    float v[8];
    for (int k = 0; k < 8; ++k) v[k] = frac(sin(dot(i + float3(k & 1, (k >> 1) & 1, k >> 2), float3(12.99, 78.23, 37.72))) * 43758.5453);
    n += amp * lerp(lerp(lerp(v[0], v[1], f.x), lerp(v[2], v[3], f.x), f.y), lerp(lerp(v[4], v[5], f.x), lerp(v[6], v[7], f.x), f.y), f.z);
    p *= 2.3; amp *= 0.45;
}
n = saturate((n - 0.27) * 1.7);
// その場所の経過時間（秒）。柱に近い側から始まり、むらがある
float a = Age - (distance(WP.xy, float2(CoreX, CoreY)) - Near) / 5500 + (n - 0.5) * 0.35;
float room = smoothstep(0, 0.45, a) * Glass;                       // 窓の奥が光る
float vein = 1 - smoothstep(0.02, 0.16, abs(n - 0.52));            // 壁に光るひびが走る
float crack = smoothstep(0.35, 0.75, a) * vein * 0.75;
float full = smoothstep(0.65, 1.25, a) * saturate(1.22 - (1 - n) * 1.0); // 全体がとろける
float cool = (1 - Heat) * (1.6 - n);                               // 冷えるときは、すじを残して暗くなる
float t = saturate(max(max(room * (0.62 + 0.38 * smoothstep(0.2, 0.7, a)), crack), full) - cool);
float3 c = lerp(float3(0, 0, 0), float3(0.42, 0.018, 0.002), smoothstep(0, 0.35, t));
c = lerp(c, float3(1.25, 0.17, 0.012), smoothstep(0.35, 0.75, t));
c = lerp(c, float3(2.3, 0.85, 0.12), smoothstep(0.75, 1, t));
c *= 0.62 + 0.38 * dot(N, normalize(float3(-0.5, -0.6, 0.62))); // 面の向きを残して、形が分かるようにする
return float4(c, saturate(max(Char * smoothstep(0.5, 1.3, a), t * 3)));
'''
    def cpd(name, i): return node(unreal.MaterialExpressionScalarParameter, parameter_name=name, default_value=0.0, use_custom_primitive_data=True, primitive_data_index=i)
    wp = node(unreal.MaterialExpressionWorldPosition); tm = node(unreal.MaterialExpressionTime)
    hot = node(unreal.MaterialExpressionCustom, code=melt, output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT4, inputs=[pin(n) for n in ('WP', 'Time', 'Heat', 'Age', 'Char', 'CoreX', 'CoreY', 'Near', 'N', 'Glass')])
    for src, n in ((wp, 'WP'), (tm, 'Time'), (cpd('Heat', 0), 'Heat'), (cpd('Age', 1), 'Age'), (cpd('Char', 2), 'Char'), (node(unreal.MaterialExpressionVertexNormalWS), 'N'), (cpd('CoreX', 3), 'CoreX'), (cpd('CoreY', 4), 'CoreY'), (cpd('Near', 5), 'Near'), (glass, 'Glass')): link(src, hot, n)
    glow = node(unreal.MaterialExpressionComponentMask, r=True, g=True, b=True, a=False); link(hot, glow, '')
    burnt = node(unreal.MaterialExpressionComponentMask, r=False, g=False, b=False, a=True); link(hot, burnt, '')
    slag = node(unreal.MaterialExpressionConstant3Vector, constant=unreal.LinearColor(0.035, 0.028, 0.025, 1))
    skin = node(unreal.MaterialExpressionLinearInterpolate); link(rgb, skin, 'A'); link(slag, skin, 'B'); link(burnt, skin, 'Alpha')
    def mix(a, b):
        e = node(unreal.MaterialExpressionLinearInterpolate, const_a=a, const_b=b); link(glass, e, 'Alpha'); return e
    assert L.connect_material_property(skin, '', MP.MP_BASE_COLOR)
    # 窓明かり。Lit=つける度合い（0=昼、1=夜）。減らすと、部屋ごとにばらばらに消える
    lamps = '''
if (Lit > 0.001 && UV.x > 9.5 && UV.x < 15) return Col * Lit * 1.5; // 目玉の建物の光る面
if (Lit <= 0.001 || Glass <= 0.001) return 0;
int st = (int)floor((UV.x + 0.5) / 2);
float n = st == 2 ? 4 : st == 1 || st == 4 ? 2 : 3;
float x = (UV.x - st * 2) * n;
float h = frac(sin((floor(x) + 1) * 17.31 + Rnd * 311.7) * 43758.5453); // 模様と同じ部屋の番号
float mean = st == 4 ? 0.85 : st == 2 ? 0.40 : 0.36;
float on = lerp(step(frac(h * 57.3), mean * Lit), mean * Lit, saturate(fwidth(x) * 2 - 0.5)); // 遠くて部屋が見分けられないときは平均の明るさ
float3 c = frac(h * 23.1) < (st == 2 ? 0.55 : 0.15) ? float3(0.62, 0.80, 1.0) : float3(1.0, 0.60, 0.24);
return c * on * Glass * (0.45 + 0.85 * frac(h * 131.7)) * (st == 4 ? 1.5 : 1);
'''
    power = node(unreal.MaterialExpressionAdd)
    link(node(unreal.MaterialExpressionPerInstanceCustomData, data_index=1, const_default_value=0.0), power, 'A'); link(cpd('Lit', 7), power, 'B')
    rooms = node(unreal.MaterialExpressionCustom, code=lamps, output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT3, inputs=[pin(n) for n in ('UV', 'Rnd', 'Lit', 'Glass', 'Col')])
    link(vc, rooms, 'Col'); link(uv, rooms, 'UV'); link(vc, rooms, 'Rnd', 'A'); link(power, rooms, 'Lit'); link(glass, rooms, 'Glass')
    shine = node(unreal.MaterialExpressionAdd); link(glow, shine, 'A'); link(rooms, shine, 'B')
    assert L.connect_material_property(shine, '', MP.MP_EMISSIVE_COLOR)
    assert L.connect_material_property(mix(0.9, 0.14), '', MP.MP_ROUGHNESS)
    assert L.connect_material_property(mix(0.3, 0.9), '', MP.MP_SPECULAR)
    if CUT:
        m.set_editor_property('blend_mode', unreal.BlendMode.BLEND_MASKED)
        # Eye=視点 Aim=戦車。視点から戦車へ伸びる、先が太い筒の中を抜く。ふちは、ざらざらにぼかす
        hole = '''
float3 d = Aim - Eye; float len = max(length(d), 1); d /= len;
float3 v = WP - Eye; float t = dot(v, d);
float r = length(v - d * t) / lerp(850, 1300, saturate(t / len));
float in0 = 1 - smoothstep(0.72, 1.0, r);
in0 *= smoothstep(-900, -500, t) * (1 - smoothstep(len - 500, len - 250, t));
in0 = max(in0, 1 - smoothstep(1000, 1600, length(v))); // 視点のすぐそば
float2 px = floor(Px.xy) + 5.588238 * fmod(Frame, 8);
return 1 - in0 - frac(52.9829189 * frac(dot(px, float2(0.06711056, 0.00583715)))) * 0.98 > 0 ? 1 : 0;
'''
        def vec(name): return node(unreal.MaterialExpressionVectorParameter, parameter_name=name, default_value=unreal.LinearColor(0, 0, -1e6, 0))
        mask = node(unreal.MaterialExpressionCustom, code=hole, output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT1, inputs=[pin(n) for n in ('WP', 'Eye', 'Aim', 'Px', 'Frame')])
        px = node(unreal.MaterialExpressionScreenPosition)
        size = node(unreal.MaterialExpressionViewSize); at = node(unreal.MaterialExpressionMultiply); link(px, at, 'A'); link(size, at, 'B')
        frame = node(unreal.MaterialExpressionCustom, code='return View.StateFrameIndexMod8;', output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT1, inputs=[])
        for src, n in ((wp, 'WP'), (vec('Eye'), 'Eye'), (vec('Aim'), 'Aim'), (at, 'Px'), (frame, 'Frame')): link(src, mask, n)
        whole = node(unreal.MaterialExpressionShadowReplace); link(mask, whole, 'Default'); link(node(unreal.MaterialExpressionConstant, r=1.0), whole, 'Shadow') # 影は抜かない
        assert L.connect_material_property(whole, '', MP.MP_OPACITY_MASK)
    L.recompile_material(m)
    unreal.EditorAssetLibrary.save_asset(P)
unreal.log(NAME + ' ready')
