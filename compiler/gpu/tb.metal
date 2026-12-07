#include <metal_stdlib>
using namespace metal;
// то же, что tb.vert и tb.frag (Vulkan), только для Metal на Mac
struct TbInst { int4 q; int2 o; uint2 cm; };
struct TbV { float4 pos [[position]]; int2 o [[flat]]; uint2 cm [[flat]]; int4 q [[flat]]; uint4 p [[flat]]; };   // p — плоскость глубины (tb_vert3)
vertex TbV tb_vert(uint vid [[vertex_id]], uint iid [[instance_id]],
                   const device TbInst *ins [[buffer(0)]], constant float2 &size [[buffer(1)]]) {
    TbInst t = ins[iid];
    int4 b = t.q;
    if (t.cm.y != 0u && (t.cm.y >> 30) == 0u) {   // треугольник (2D и 3D): квадрат вокруг трёх углов, внутри решает tb_frag
        b.xy = min(min(t.q.xy, t.q.zw), t.o) >> 4;   // углы — в 1/16 точки
        b.zw = (max(max(t.q.xy, t.q.zw), t.o) >> 4) + 1;
        b = clamp(b, int4(0), int4(int(size.x), int(size.y), int(size.x), int(size.y)));
    }
    float2 p = float2((vid & 1) ? b.z : b.x, (vid & 2) ? b.w : b.y);
    TbV out;
    out.pos = float4(p.x / size.x * 2.0 - 1.0, 1.0 - p.y / size.y * 2.0, 0.0, 1.0);
    out.o = t.o;
    out.cm = t.cm;
    out.q = t.q;
    out.p = uint4(0u);
    return out;
}
// сторона a→b треугольника: то же правило, что tb_tri_edge в runtime.h
static bool tb_edge(int2 a, int2 b, int2 p) {
    long ex = long(b.x - a.x), ey = long(b.y - a.y), e = ex * long(32 * p.y + 16 - 2 * a.y) - ey * long(32 * p.x + 16 - 2 * a.x);   // углы × 16
    return e > 0 || (e == 0 && (ey > 0 || (ey == 0 && ex < 0)));
}
// целый корень и покрытие угла / тени — те же формулы, что tb_isqrt, tb_round_cov, tb_shadow_a в runtime.h
static uint tb_isq(uint n) {
    uint s = uint(sqrt(float(n)));
    while (s * s > n) s--;
    while ((s + 1u) * (s + 1u) <= n) s++;
    return s;
}
static uint tb_round_cov(uint q, int r) {
    int lo = 2 * r - 1, hi = 2 * r + 1;
    if (lo >= 0 && q <= uint(lo * lo)) return 255u;
    if (q >= uint(hi * hi)) return 0u;
    int v = max((2 * r + 1) * 64 - int(tb_isq(q * 4096u)), 0);
    return uint(min((v * 255 + 64) / 128, 255));
}
static uint tb_shadow_a(uint q, int r, int size, uint ca) {
    if (q <= uint(4 * r * r)) return ca;
    if (q >= uint(4 * (r + size) * (r + size))) return 0u;
    int g = clamp(((r + size) * 128 - int(tb_isq(q * 4096u))) >> 3, 0, size * 16);
    uint S = uint(size * 16);
    return (ca * uint(g) * uint(g) + S * S / 2u) / (S * S);
}
struct TbOut { float4 c [[color(0)]]; float d [[depth(any)]]; };
// скругление обрезки (clip_round): углы прямоугольника k срезаны по кругу радиуса r; r = 0 — нет (tb_kcov в runtime.h)
// hdr = 1 — кадр RGBA16F: градиент и тень считаются дробно (без ступенек 1/255), в конце кадра — шум (tb_frag8)
struct TbK { int4 k; int r; int hdr; int w; };   // w — ширина кадра (размытие читает копию по строкам)
static uint tb_kcov(int2 p, constant TbK &kc) {
    int r = kc.r, ox, oy;
    if (p.x < kc.k.x + r) ox = kc.k.x + r; else if (p.x >= kc.k.z - r) ox = kc.k.z - r; else return 255u;
    if (p.y < kc.k.y + r) oy = kc.k.y + r; else if (p.y >= kc.k.w - r) oy = kc.k.w - r; else return 255u;
    int dx = 2 * (p.x - ox) + 1, dy = 2 * (p.y - oy) + 1;
    return tb_round_cov(uint(dx * dx + dy * dy), r);
}
// градиент и дуга (draw_gradient, draw_arc): те же целые формулы, что tb_fancy_px в runtime.h
static uint tb_rrcov(int2 p, int4 k, int r) {
    int ox, oy;
    if (p.x < k.x + r) ox = k.x + r; else if (p.x >= k.z - r) ox = k.z - r; else return 255u;
    if (p.y < k.y + r) oy = k.y + r; else if (p.y >= k.w - r) oy = k.w - r; else return 255u;
    int dx = 2 * (p.x - ox) + 1, dy = 2 * (p.y - oy) + 1;
    return tb_round_cov(uint(dx * dx + dy * dy), r);
}
static uint tb_cap_cov(int2 p, int cx16, int cy16, int W) {
    int dx = 16 * p.x + 8 - cx16, dy = 16 * p.y + 8 - cy16, lim = 16 * (W / 2 + 2);
    if (dx <= -lim || dx >= lim || dy <= -lim || dy >= lim) return 0u;
    int v = clamp(W * 32 + 32 - int(tb_isq(uint(dx * dx + dy * dy) * 16u)), 0, 64);
    return uint((v * 255 + 32) / 64);
}
// fcol, fa — кадр RGBA16F: точный цвет (0…255) и прозрачность (0…255) градиента; fa < 0 — нет
static uint tb_fancy(int2 p, uint at, int2 o, thread uint &c, const device uint4 *pl, int hdr, thread float3 &fcol, thread float &fa) {
    uint4 P0 = pl[at], P1 = pl[at + 1u], P2 = pl[at + 2u];
    if (o.x == 0) {
        long e = long(int(P0.x)) * long(2 * p.x + 1) + long(int(P0.y)) * long(2 * p.y + 1) + ((long(int(P0.w)) << 32) + long(P0.z));
        uint t = uint(clamp(e >> 16, long(0), long(4096)));
        uint o2 = 0u;
        for (uint sh = 0u; sh <= 24u; sh += 8u) o2 |= ((((c >> sh) & 255u) * (4096u - t) + ((P2.y >> sh) & 255u) * t + 2048u) >> 12) << sh;
        if (hdr != 0) {
            float tf = float(clamp(e, long(0), long(4096) << 16)) / 268435456.0;
            float4 c0 = float4(uint4((c >> 16) & 255u, (c >> 8) & 255u, c & 255u, c >> 24));
            float4 c1 = float4(uint4((P2.y >> 16) & 255u, (P2.y >> 8) & 255u, P2.y & 255u, P2.y >> 24));
            float4 mm = mix(c0, c1, tf);
            fcol = mm.rgb;
            fa = 255.0 - mm.a;
            if (P2.x != 0u) fa = fa * float(tb_rrcov(p, int4(P1), int(P2.x))) / 255.0;
        }
        c = o2;
        uint a = 255u - (o2 >> 24);
        if (P2.x != 0u) a = (a * tb_rrcov(p, int4(P1), int(P2.x)) + 127u) / 255u;
        return a;
    }
    int dx = 2 * p.x + 1 - int(P0.x), dy = 2 * p.y + 1 - int(P0.y), R = int(P0.z), W = int(P0.w);
    int q = dx * dx + dy * dy;
    if (q > 4194303) return 0u;
    int v = clamp(W * 32 + 32 - abs(int(tb_isq(uint(q) * 1024u)) - 64 * R), 0, 64);
    uint cov = uint((v * 255 + 32) / 64);
    if ((o.y & 1) == 0) {
        int cs = int(P1.x) * dy - int(P1.y) * dx, ce = dx * int(P1.w) - dy * int(P1.z);
        bool inside = (o.y & 2) != 0 ? !(cs < 0 && ce < 0) : (cs >= 0 && ce >= 0);
        if (!inside) cov = 0u;
        cov = max(cov, max(tb_cap_cov(p, int(P2.x), int(P2.y), W), tb_cap_cov(p, int(P2.z), int(P2.w), W)));
    }
    return ((255u - (c >> 24)) * cov + 127u) / 255u;
}
// группа (group_end, m = 15): смешивание канала — те же целые формулы, что tb_blend_ch в runtime.h
static int tb_blendch(uint mode, int b, int s) {
    if (mode == 1u) return (b * s + 127) / 255;
    if (mode == 2u) return b + s - (b * s + 127) / 255;
    if (mode == 3u) return b < 128 ? (2 * b * s + 127) / 255 : 255 - (2 * (255 - b) * (255 - s) + 127) / 255;
    if (mode == 4u) return min(b, s);
    if (mode == 5u) return max(b, s);
    if (mode == 6u) { if (b == 0) return 0; if (s >= 255) return 255; return min(b * 255 / (255 - s), 255); }
    if (mode == 7u) { if (b >= 255) return 255; if (s <= 0) return 0; return max(255 - (255 - b) * 255 / s, 0); }
    if (mode == 8u) return s < 128 ? (2 * b * s + 127) / 255 : 255 - (2 * (255 - b) * (255 - s) + 127) / 255;
    if (mode == 9u) {
        if (s <= 127) return b - ((255 - 2 * s) * b * (255 - b) + 32512) / 65025;
        int D = b <= 63 ? (b * ((16 * b - 3060) * b + 260100) + 32512) / 65025 : (int(tb_isq(uint(4 * b * 255))) + 1) / 2;
        return clamp(b + ((2 * s - 255) * (D - b) + 127) / 255, 0, 255);
    }
    if (mode == 10u) return abs(b - s);
    if (mode == 11u) return b + s - (2 * b * s + 127) / 255;
    if (mode == 12u) return min(b + s, 255);
    return s;
}
static float tb_blendf(uint mode, float b, float s) {
    if (mode == 1u) return b * s / 255.0;
    if (mode == 2u) return b + s - b * s / 255.0;
    if (mode == 3u) return b < 128.0 ? 2.0 * b * s / 255.0 : 255.0 - 2.0 * (255.0 - b) * (255.0 - s) / 255.0;
    if (mode == 4u) return min(b, s);
    if (mode == 5u) return max(b, s);
    if (mode == 6u) { if (b <= 0.0) return 0.0; if (s >= 255.0) return 255.0; return min(b * 255.0 / (255.0 - s), 255.0); }
    if (mode == 7u) { if (b >= 255.0) return 255.0; if (s <= 0.0) return 0.0; return max(255.0 - (255.0 - b) * 255.0 / s, 0.0); }
    if (mode == 8u) return s < 128.0 ? 2.0 * b * s / 255.0 : 255.0 - 2.0 * (255.0 - b) * (255.0 - s) / 255.0;
    if (mode == 9u) {
        float cb = b / 255.0, cs = s / 255.0;
        if (cs <= 0.5) return 255.0 * (cb - (1.0 - 2.0 * cs) * cb * (1.0 - cb));
        float d = cb <= 0.25 ? ((16.0 * cb - 12.0) * cb + 4.0) * cb : sqrt(cb);
        return 255.0 * (cb + (2.0 * cs - 1.0) * (d - cb));
    }
    if (mode == 10u) return abs(b - s);
    if (mode == 11u) return b + s - 2.0 * b * s / 255.0;
    if (mode == 12u) return min(b + s, 255.0);
    return s;
}
// точка запаса групп в кадре RGBA16Float (две половинки на число): цвет × непрозрачность и непрозрачность, 0…255
static float4 tb_lpx16(const device uint *lb, uint at) {
    float2 rg = float2(as_type<half2>(lb[2u * at])), ba = float2(as_type<half2>(lb[2u * at + 1u]));
    return clamp(float4(rg, ba), float4(0.0), float4(1.0)) * 255.0;
}
fragment TbOut tb_frag(TbV v [[stage_in]], constant uint4 *font [[buffer(0)]], const device uint *img [[buffer(1)]],
                       const device uint4 *pl [[buffer(2)]], const device uint *fr [[buffer(3)]], const device uint *lb [[buffer(8)]], constant TbK &kc [[buffer(14)]]) {
    int2 p = int2(v.pos.xy);
    uint m = v.cm.y, k = m >> 30;
    if (m == 12u || m == 13u) {   // размытие (blur_rect): шатёр по строкам (12) или столбцам (13); fr — копия кадра (8 бит или 16F)
        int2 lo = v.q.xy >> 4, hi = (v.q.zw >> 4) - 1;
        if (p.x < lo.x || p.y < lo.y || p.x > hi.x || p.y > hi.y) discard_fragment();
        if (kc.r > 0 && tb_kcov(p, kc) < 128u) discard_fragment();   // под clip_round: углы снаружи не размываются
        int R = int(v.cm.x), W = kc.w;
        int2 d = m == 12u ? int2(1, 0) : int2(0, 1);
        if (kc.hdr != 0) {   // кадр RGBA16Float: копия — по две половинки на точку, дробно
            float3 acc = float3(0.0);
            for (int t = -2 * R; t <= 2 * R; t++) {
                int2 q = clamp(p + d * t, lo, hi);
                uint i = uint(q.y * W + q.x);
                float2 rg = float2(as_type<half2>(fr[2u * i])), ba = float2(as_type<half2>(fr[2u * i + 1u]));
                acc += float(2 * R + 1 - abs(t)) * float3(rg, ba.x);
            }
            TbOut oh;
            oh.c = float4(acc / float((2 * R + 1) * (2 * R + 1)), 1.0);
            oh.d = 0.0;
            return oh;
        }
        uint sr = 0u, sg = 0u, sb = 0u;
        for (int t = -2 * R; t <= 2 * R; t++) {
            int2 q = clamp(p + d * t, lo, hi);
            uint c8 = fr[uint(q.y * W + q.x)], wt = uint(2 * R + 1 - abs(t));
            sr += (c8 >> 16 & 255u) * wt; sg += (c8 >> 8 & 255u) * wt; sb += (c8 & 255u) * wt;
        }
        uint S = uint((2 * R + 1) * (2 * R + 1));
        TbOut o;
        o.c = float4((float3(float((sr + S / 2u) / S), float((sg + S / 2u) / S), float((sb + S / 2u) / S)) + 0.25) / 255.0, 1.0);
        o.d = 0.0;
        return o;
    }
    if (m == 20u) {   // размытие на уменьшенной копии (blur_rect, большая сила): 0 — копия 2×2 → 1, 2 — шатёр по строкам, столбцам → 3 — обратно
        int2 lo = v.q.xy >> 4, hi = (v.q.zw >> 4) - 1;
        if (p.x < lo.x || p.y < lo.y || p.x > hi.x || p.y > hi.y) discard_fragment();
        uint4 P0 = pl[v.cm.x], P1 = pl[v.cm.x + 1u];
        int2 o = int2(P0.xy), l = p - o, n = int2(P0.zw) - 1, n2 = int2((int(P0.z) + 1) / 2, (int(P0.w) + 1) / 2) - 1;
        uint W = uint(kc.w), sb = P1.x, st = P1.z, w2 = uint(n2.x + 1);
        int R = int(P1.y);
        TbOut res;
        res.d = 0.0;
        if (st == 3u && kc.r > 0 && tb_kcov(p, kc) < 128u) {   // под clip_round: снаружи скругления — как было (копия места)
            uint i = uint(p.y) * W + uint(p.x);
            if (kc.hdr != 0) { float2 rg = float2(as_type<half2>(fr[2u * i])), ba = float2(as_type<half2>(fr[2u * i + 1u])); res.c = float4(rg, ba.x, 1.0); }
            else { uint c8 = fr[i]; res.c = float4((float3(float(c8 >> 16 & 255u), float(c8 >> 8 & 255u), float(c8 & 255u)) + 0.25) / 255.0, 1.0); }
            return res;
        }
        int2 q[4];
        int wt[4] = { 1, 1, 1, 1 }, nq = 4, S = 4;
        if (st == 0u) {   // четыре точки места → одна
            int2 a = min(2 * l, n), b = min(2 * l + 1, n);
            q[0] = o + a; q[1] = o + int2(b.x, a.y); q[2] = o + int2(a.x, b.y); q[3] = o + b;
        } else if (st == 3u) {   // обратно: ближайшие четыре точки копии с весами 9, 3, 3, 1 (из 16)
            int2 i0 = l >> 1, i1 = clamp(i0 + ((l & 1) * 2 - 1), int2(0), n2);
            q[0] = i0; q[1] = int2(i1.x, i0.y); q[2] = int2(i0.x, i1.y); q[3] = i1;
            wt[0] = 9; wt[1] = 3; wt[2] = 3; wt[3] = 1; S = 16;
        } else nq = 0;
        if (kc.hdr != 0) {
            float3 acc = float3(0.0);
            if (nq == 0) {
                int2 d = st == 1u ? int2(1, 0) : int2(0, 1);
                for (int t = -2 * R; t <= 2 * R; t++) {
                    int2 c = clamp(l + d * t, int2(0), n2);
                    uint i = sb + uint(c.y) * w2 + uint(c.x);
                    float2 rg = float2(as_type<half2>(lb[2u * i])), ba = float2(as_type<half2>(lb[2u * i + 1u]));
                    acc += float(2 * R + 1 - abs(t)) * float3(rg, ba.x);
                }
                res.c = float4(acc / float((2 * R + 1) * (2 * R + 1)), 1.0);
                return res;
            }
            for (int k2 = 0; k2 < 4; k2++) {
                uint i = st == 0u ? uint(q[k2].y) * W + uint(q[k2].x) : sb + uint(q[k2].y) * w2 + uint(q[k2].x);
                const device uint *src = st == 0u ? fr : lb;
                float2 rg = float2(as_type<half2>(src[2u * i])), ba = float2(as_type<half2>(src[2u * i + 1u]));
                acc += float(wt[k2]) * float3(rg, ba.x);
            }
            res.c = float4(acc / float(S), 1.0);
            return res;
        }
        uint3 s = uint3(0u);
        if (nq == 0) {
            int2 d = st == 1u ? int2(1, 0) : int2(0, 1);
            for (int t = -2 * R; t <= 2 * R; t++) {
                int2 c = clamp(l + d * t, int2(0), n2);
                uint c8 = lb[sb + uint(c.y) * w2 + uint(c.x)];
                s += uint3(c8 >> 16 & 255u, c8 >> 8 & 255u, c8 & 255u) * uint(2 * R + 1 - abs(t));
            }
            S = (2 * R + 1) * (2 * R + 1);
        } else for (int k2 = 0; k2 < 4; k2++) {
            uint c8 = st == 0u ? fr[uint(q[k2].y) * W + uint(q[k2].x)] : lb[sb + uint(q[k2].y) * w2 + uint(q[k2].x)];
            s += uint3(c8 >> 16 & 255u, c8 >> 8 & 255u, c8 & 255u) * uint(wt[k2]);
        }
        uint3 r = (s + uint(S) / 2u) / uint(S);
        res.c = float4((float3(r) + 0.25) / 255.0, 1.0);
        return res;
    }
    if (m == 15u) {   // группа ложится (group_end): запас lb — нарисованное, маска, что под ней; планы — место, флаги, фильтры
        int2 lo = v.q.xy >> 4, hi = v.q.zw >> 4;
        if (p.x < lo.x || p.y < lo.y || p.x >= hi.x || p.y >= hi.y) discard_fragment();
        uint at = v.cm.x;
        uint4 P0 = pl[at], P1 = pl[at + 1u];
        uint fl = P1.w, op = fl & 255u, bl = (fl >> 8) & 255u, nf = (fl >> 20) & 15u;
        bool top = (fl & 0x10000u) != 0u, hasm = (fl & 0x20000u) != 0u;
        uint i = uint(p.y - int(P0.y)) * P0.z + uint(p.x - int(P0.x));
        uint kcv = kc.r > 0 ? tb_kcov(p, kc) : 255u;
        TbOut o;
        o.d = 0.0;
        if (kc.hdr != 0) {
            float4 L = tb_lpx16(lb, P1.x + i);
            float A = L.a; float3 pp = min(L.rgb, float3(A));
            if (hasm) { float mk = tb_lpx16(lb, P1.y + i).a; A *= mk / 255.0; pp *= mk / 255.0; }
            if (nf == 0u && bl == 0u) { A *= float(op) / 255.0; pp *= float(op) / 255.0; }
            else {
                if (A <= 0.0) discard_fragment();
                float3 sc = min(pp * 255.0 / A, float3(255.0));
                float a = A;
                for (uint f = 0u; f < nf; f++) {
                    int4 r0 = as_type<int4>(pl[at + 2u + 3u * f]), r1 = as_type<int4>(pl[at + 3u + 3u * f]), r2 = as_type<int4>(pl[at + 4u + 3u * f]);
                    if ((fl & (1u << (24u + f))) != 0u) { a = clamp(a * float(r0.x) / 1024.0, 0.0, 255.0); continue; }
                    float3 n = float3(dot(float3(r0.xyz), sc), dot(float3(r1.xyz), sc), dot(float3(r2.xyz), sc)) + float3(float(r0.w), float(r1.w), float(r2.w));
                    sc = clamp(n / 1024.0, float3(0.0), float3(255.0));
                }
                a *= float(op) / 255.0;
                if (bl != 0u && a > 0.0) {
                    float4 U = tb_lpx16(lb, P1.z + i);
                    float ua = top ? 255.0 : U.a;
                    if (ua > 0.0) {
                        float3 ub = top ? U.rgb : min(U.rgb * 255.0 / ua, float3(255.0));
                        sc = ((255.0 - ua) * sc + ua * float3(tb_blendf(bl, ub.r, sc.r), tb_blendf(bl, ub.g, sc.g), tb_blendf(bl, ub.b, sc.b))) / 255.0;
                    }
                }
                A = a; pp = sc * a / 255.0;
            }
            A *= float(kcv) / 255.0; pp *= float(kcv) / 255.0;
            if (A <= 0.0) discard_fragment();
            o.c = float4(pp, A) / 255.0;
            return o;
        }
        uint lp = lb[P1.x + i];
        int A = int(lp >> 24);
        int3 pp = min(int3(int((lp >> 16) & 255u), int((lp >> 8) & 255u), int(lp & 255u)), int3(A));
        if (hasm) { int mk = int(lb[P1.y + i] >> 24); A = (A * mk + 127) / 255; pp = (pp * mk + 127) / 255; }
        if (nf == 0u && bl == 0u) { A = (A * int(op) + 127) / 255; pp = (pp * int(op) + 127) / 255; }
        else {
            if (A == 0) discard_fragment();
            int3 sc = min((pp * 255 + A / 2) / A, int3(255));
            int a = A;
            for (uint f = 0u; f < nf; f++) {
                int4 r0 = as_type<int4>(pl[at + 2u + 3u * f]), r1 = as_type<int4>(pl[at + 3u + 3u * f]), r2 = as_type<int4>(pl[at + 4u + 3u * f]);
                if ((fl & (1u << (24u + f))) != 0u) { a = clamp((a * r0.x + 512) >> 10, 0, 255); continue; }
                int3 n = int3(r0.x * sc.r + r0.y * sc.g + r0.z * sc.b + r0.w + 512, r1.x * sc.r + r1.y * sc.g + r1.z * sc.b + r1.w + 512,
                              r2.x * sc.r + r2.y * sc.g + r2.z * sc.b + r2.w + 512) >> 10;
                sc = clamp(n, int3(0), int3(255));
            }
            a = (a * int(op) + 127) / 255;
            if (bl != 0u && a > 0) {
                uint up = lb[P1.z + i];
                int ua = top ? 255 : int(up >> 24);
                if (ua > 0) {
                    int3 ub = int3(int((up >> 16) & 255u), int((up >> 8) & 255u), int(up & 255u));
                    if (ua < 255) ub = min((ub * 255 + ua / 2) / ua, int3(255));
                    sc = ((255 - ua) * sc + ua * int3(tb_blendch(bl, ub.r, sc.r), tb_blendch(bl, ub.g, sc.g), tb_blendch(bl, ub.b, sc.b)) + 127) / 255;
                }
            }
            A = a;
            pp = (sc * a + 127) / 255;
        }
        if (kcv < 255u) { A = (A * int(kcv) + 127) / 255; pp = (pp * int(kcv) + 127) / 255; }
        if (A == 0) discard_fragment();
        o.c = float4(float3(pp), float(A)) / 255.0;
        return o;
    }
    float depth = 0.0;
    uint a = 255u;   // прямоугольник и круг: старший байт цвета — прозрачность (rgba)
    uint c = v.cm.x;
    float3 fcol = float3(0.0); float fa = -1.0;   // кадр RGBA16F: см. tb_fancy
    if ((k == 0u && m == 0u) || k == 1u) a = 255u - (v.cm.x >> 24);
    if (m != 0u && k == 0u) {   // треугольник: m = 1 — плоский, m = 2 | (место << 2) — из сетки (3D), m = 3 — сетка с видеокарты (tb_vert3)
        if (!tb_edge(v.q.xy, v.q.zw, p) || !tb_edge(v.q.zw, v.o, p) || !tb_edge(v.o, v.q.xy, p)) discard_fragment();
        if ((m & 2u) != 0u) {   // глубина: та же целая формула, что tb_tri3_depth в runtime.h
            uint4 P = m == 3u ? v.p : pl[m >> 2];
            uint kk = P.z + P.x * uint(2 * p.x + 1) + P.y * uint(2 * p.y + 1);
            depth = float(clamp(as_type<int>(kk) >> 6, 0, 16777215)) / 16777216.0;
        }
    } else if (k == 1u) {
        int i = p.x - v.o.x, j = p.y - v.o.y;
        if ((m & (3u << 28)) == (3u << 28)) a = tb_fancy(p, m & 0x0FFFFFFFu, v.o, c, pl, kc.hdr, fcol, fa);   // градиент или дуга
        else if ((m & (3u << 28)) == 0u) {
            int r = int(m & 0x3FFFFFu);
            if (i * i + j * j > r * r + r) discard_fragment();
        } else {   // сглаженный угол (бит 29) или угол тени (бит 28): центр v.o — угол между точками
            int dx = 2 * i + 1, dy = 2 * j + 1;
            uint q = uint(dx * dx + dy * dy);
            if ((m & (1u << 29)) != 0u) a = (tb_round_cov(q, int(m & 2047u)) * a + 127u) / 255u;
            else {
                int r = int(m & 2047u), size = int((m >> 11) & 2047u);
                if (kc.hdr != 0 && q > uint(4 * r * r) && q < uint(4 * (r + size) * (r + size))) {   // тень дробно: g — в 1/16 точки
                    float g = clamp(float((r + size) * 128 - int(tb_isq(q * 4096u))) / 8.0, 0.0, float(size * 16)), S = float(size * 16);
                    fa = float(a) * g * g / (S * S);
                    fcol = float3(uint3((c >> 16) & 255u, (c >> 8) & 255u, c & 255u));
                }
                a = tb_shadow_a(q, r, size, a);
                if (fa > 0.0 && a == 0u) a = 1u;   // дробная тень ещё видна
            }
        }
    } else if (k == 2u) {
        int s = int(m & 0x3FFFFFu), cx = (p.x - v.o.x) / s, ry = (p.y - v.o.y) / s;
        uint g = (m >> 22) & 255u;
        uint b = (font[g][ry >> 2] >> (uint(ry & 3) * 8u)) & 255u;
        if ((b & (0x80u >> uint(cx))) == 0u) discard_fragment();
    }
    if (a == 0u) discard_fragment();
    if (k == 3u) {
        uint px = img[v.cm.x + uint(p.y - v.o.y) * (m & 0x3FFFFFu) + uint(p.x - v.o.x)];
        a = px >> 24;
        if ((m & (1u << 29)) != 0u) { if (a == 0u) discard_fragment(); }   // буква шрифта: смешать с фоном
        else { if (a < 128u) discard_fragment(); a = 255u; }
        c = px;
    }
    if (kc.r > 0 && !(k == 0u && (m & 2u) != 0u)) {   // 2D под скруглённой обрезкой (3D её не слушает)
        a = (a * tb_kcov(p, kc) + 127u) / 255u;
        if (a == 0u) discard_fragment();
    }
    TbOut o;
    o.d = depth;
    if (kc.hdr != 0 && !(k == 0u && (m & 2u) != 0u)) {   // кадр RGBA16F: своя часть цвета без округления
        float af = fa >= 0.0 ? fa : float(a);
        if (fa >= 0.0 && kc.r > 0) af = af * float(tb_kcov(p, kc)) / 255.0;
        float3 cf = fa >= 0.0 ? fcol : float3(uint3((c >> 16) & 255u, (c >> 8) & 255u, c & 255u));
        o.c = float4(cf * (af / 65025.0), af / 255.0);
        return o;
    }
    // смешивание One, OneMinusSourceAlpha: своя часть цвета (c * a / 255) — целыми числами здесь, как tb_draw_image_a
    uint3 kk = (uint3((c >> 16) & 255u, (c >> 8) & 255u, c & 255u) * a + 127u) / 255u;
    o.c = float4(float3(kk), float(a)) / 255.0;
    return o;
}
// ---- конец кадра RGBA16F: кадр → 8 бит (tb_mtl_to8) ----
// mode 1 — на экран: шум 0.07…0.93 по месту (interleaved gradient noise), ступенек на плавных переходах не видно, альфа 1;
// mode 0 — точно (шейдеры экрана, TAA, save_frame): округление, альфа (код яркости) остаётся
struct TbFV { float4 pos [[position]]; };
vertex TbFV tb_vfull(uint vid [[vertex_id]]) {
    TbFV o;
    float2 p = float2(float((vid << 1) & 2u), float(vid & 2u));
    o.pos = float4(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0);
    return o;
}
fragment float4 tb_frag8(TbFV v [[stage_in]], texture2d<float, access::read> t [[texture(0)]], constant int &mode [[buffer(0)]]) {
    int2 p = int2(v.pos.xy);
    float4 c = clamp(t.read(uint2(p)), float4(0.0), float4(1.0));
    if (mode == 0) return (floor(c * 255.0 + 0.5) + 0.25) / 255.0;
    float n = 0.07 + 0.86 * fract(52.9829189 * fract(0.06711056 * float(p.x) + 0.00583715 * float(p.y)));
    return float4((floor(c.rgb * 255.0 + n) + 0.25) / 255.0, 1.0);
}
