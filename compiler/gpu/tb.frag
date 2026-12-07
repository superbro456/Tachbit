#version 450
#extension GL_ARB_gpu_shader_int64 : require
// те же правила точек, что у рисования на процессоре (runtime.h):
// вид 0 — прямоугольник (m = 1 — треугольник, углы в vq и vo), 1 — круг i*i + j*j <= r*r + r, 2 — буква 8×16 из шрифта, size — масштаб,
// 3 — картинка: vcm.x — где её точки, ширина в m; точка видна, если прозрачность не меньше 128;
// 3 с битом 29 — буква шрифта: точка смешивается с фоном (a/255), как tb_draw_image_a
layout(location = 0) flat in ivec2 vo;
layout(location = 1) flat in uvec2 vcm;
layout(location = 2) flat in ivec4 vq;
layout(location = 3) flat in uvec4 vp;
layout(set = 0, binding = 0) uniform Font { uvec4 f[161]; } font;
layout(std430, set = 0, binding = 1) readonly buffer Img { uint px[]; } img;   // все картинки подряд
layout(std430, set = 0, binding = 2) readonly buffer Pl { uvec4 pl[]; } planes;  // плоскости глубины 3D
layout(std430, set = 0, binding = 8) readonly buffer Fr { uint fr[]; } frame;   // кадр RGBA16F (по две половинки в числе) — для шума в конце кадра
layout(location = 0) out vec4 col;
// скругление обрезки (clip_round): углы прямоугольника k срезаны по кругу радиуса kr; kr = 0 — нет (tb_kcov в runtime.h)
// hdr = 1 — кадр RGBA16F: градиент и тень считаются дробно (без ступенек 1/255), в конце кадра — шум (вид 0, m = 4)
layout(push_constant) uniform P { vec2 size; layout(offset = 16) ivec4 k; int kr; int hdr; } pc;
// сторона a→b треугольника: то же правило, что tb_tri_edge в runtime.h
bool edge(ivec2 a, ivec2 b, ivec2 p) {
    int64_t ex = int64_t(b.x - a.x), ey = int64_t(b.y - a.y), e = ex * int64_t(32 * p.y + 16 - 2 * a.y) - ey * int64_t(32 * p.x + 16 - 2 * a.x);   // углы × 16 (доля точки), центр точки 16p + 8
    return e > 0 || (e == 0 && (ey > 0 || (ey == 0 && ex < 0)));
}
// целый корень и покрытие угла / тени — те же формулы, что tb_isqrt, tb_round_cov, tb_shadow_a в runtime.h
uint isq(uint n) {
    uint s = uint(sqrt(float(n)));
    while (s * s > n) s--;
    while ((s + 1u) * (s + 1u) <= n) s++;
    return s;
}
uint round_cov(uint q, int r) {
    int lo = 2 * r - 1, hi = 2 * r + 1;
    if (lo >= 0 && q <= uint(lo * lo)) return 255u;
    if (q >= uint(hi * hi)) return 0u;
    int v = max((2 * r + 1) * 64 - int(isq(q * 4096u)), 0);
    return uint(min((v * 255 + 64) / 128, 255));
}
uint shadow_a(uint q, int r, int size, uint ca) {
    if (q <= uint(4 * r * r)) return ca;
    if (q >= uint(4 * (r + size) * (r + size))) return 0u;
    int g = clamp(((r + size) * 128 - int(isq(q * 4096u))) >> 3, 0, size * 16);
    uint S = uint(size * 16);
    return (ca * uint(g) * uint(g) + S * S / 2u) / (S * S);
}
uint kcov(ivec2 p) {
    int r = pc.kr, ox, oy;
    if (p.x < pc.k.x + r) ox = pc.k.x + r; else if (p.x >= pc.k.z - r) ox = pc.k.z - r; else return 255u;
    if (p.y < pc.k.y + r) oy = pc.k.y + r; else if (p.y >= pc.k.w - r) oy = pc.k.w - r; else return 255u;
    int dx = 2 * (p.x - ox) + 1, dy = 2 * (p.y - oy) + 1;
    return round_cov(uint(dx * dx + dy * dy), r);
}
// градиент и дуга (draw_gradient, draw_arc): те же целые формулы, что tb_fancy_px в runtime.h
uint rrcov(ivec2 p, ivec4 k, int r) {
    int ox, oy;
    if (p.x < k.x + r) ox = k.x + r; else if (p.x >= k.z - r) ox = k.z - r; else return 255u;
    if (p.y < k.y + r) oy = k.y + r; else if (p.y >= k.w - r) oy = k.w - r; else return 255u;
    int dx = 2 * (p.x - ox) + 1, dy = 2 * (p.y - oy) + 1;
    return round_cov(uint(dx * dx + dy * dy), r);
}
uint cap_cov(ivec2 p, int cx16, int cy16, int W) {
    int dx = 16 * p.x + 8 - cx16, dy = 16 * p.y + 8 - cy16, lim = 16 * (W / 2 + 2);
    if (dx <= -lim || dx >= lim || dy <= -lim || dy >= lim) return 0u;
    int v = clamp(W * 32 + 32 - int(isq(uint(dx * dx + dy * dy) * 16u)), 0, 64);
    return uint((v * 255 + 32) / 64);
}
vec3 fcol; float fa = -1.0;   // кадр RGBA16F: точный цвет (0…255) и прозрачность (0…255) градиента или тени; fa < 0 — нет
uint fancy(ivec2 p, uint at, ivec2 o, inout uint c) {
    uvec4 P0 = planes.pl[at], P1 = planes.pl[at + 1u], P2 = planes.pl[at + 2u];
    if (o.x == 0) {
        int64_t e = int64_t(int(P0.x)) * int64_t(2 * p.x + 1) + int64_t(int(P0.y)) * int64_t(2 * p.y + 1) + ((int64_t(int(P0.w)) << 32) + int64_t(P0.z));
        uint t = uint(clamp(e >> 16, int64_t(0), int64_t(4096)));
        uint o2 = 0u;
        for (uint sh = 0u; sh <= 24u; sh += 8u) o2 |= ((((c >> sh) & 255u) * (4096u - t) + ((P2.y >> sh) & 255u) * t + 2048u) >> 12) << sh;
        if (pc.hdr != 0) {
            float tf = float(clamp(e, int64_t(0), int64_t(4096) << 16)) / 268435456.0;
            vec4 c0 = vec4(uvec4((c >> 16) & 255u, (c >> 8) & 255u, c & 255u, c >> 24));
            vec4 c1 = vec4(uvec4((P2.y >> 16) & 255u, (P2.y >> 8) & 255u, P2.y & 255u, P2.y >> 24));
            vec4 m = mix(c0, c1, tf);
            fcol = m.rgb;
            fa = 255.0 - m.a;
            if (P2.x != 0u) fa = fa * float(rrcov(p, ivec4(P1), int(P2.x))) / 255.0;
        }
        c = o2;
        uint a = 255u - (o2 >> 24);
        if (P2.x != 0u) a = (a * rrcov(p, ivec4(P1), int(P2.x)) + 127u) / 255u;
        return a;
    }
    int dx = 2 * p.x + 1 - int(P0.x), dy = 2 * p.y + 1 - int(P0.y), R = int(P0.z), W = int(P0.w);
    int q = dx * dx + dy * dy;
    if (q > 4194303) return 0u;
    int v = clamp(W * 32 + 32 - abs(int(isq(uint(q) * 1024u)) - 64 * R), 0, 64);
    uint cov = uint((v * 255 + 32) / 64);
    if ((o.y & 1) == 0) {
        int cs = int(P1.x) * dy - int(P1.y) * dx, ce = dx * int(P1.w) - dy * int(P1.z);
        bool inside = (o.y & 2) != 0 ? !(cs < 0 && ce < 0) : (cs >= 0 && ce >= 0);
        if (!inside) cov = 0u;
        cov = max(cov, max(cap_cov(p, int(P2.x), int(P2.y), W), cap_cov(p, int(P2.z), int(P2.w), W)));
    }
    return ((255u - (c >> 24)) * cov + 127u) / 255u;
}
// группа (group_end, m = 15): смешивание канала — те же целые формулы, что tb_blend_ch в runtime.h
int blendch(uint mode, int b, int s) {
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
        int D = b <= 63 ? (b * ((16 * b - 3060) * b + 260100) + 32512) / 65025 : (int(isq(uint(4 * b * 255))) + 1) / 2;
        return clamp(b + ((2 * s - 255) * (D - b) + 127) / 255, 0, 255);
    }
    if (mode == 10u) return abs(b - s);
    if (mode == 11u) return b + s - (2 * b * s + 127) / 255;
    if (mode == 12u) return min(b + s, 255);
    return s;
}
// то же дробно (кадр RGBA16F): 0…255 без округления
float blendf(uint mode, float b, float s) {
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
// точка запаса групп (кадр RGBA16F: две половинки на точку): цвет × непрозрачность и непрозрачность, 0…255
vec4 lpx16(uint at) {
    vec2 rg = unpackHalf2x16(frame.fr[2u * at]), ba = unpackHalf2x16(frame.fr[2u * at + 1u]);
    return clamp(vec4(rg, ba), 0.0, 1.0) * 255.0;
}
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    uint m = vcm.y, k = m >> 30;
    if (m == 4u) {   // конец кадра RGBA16F: в 8 бит экрана с шумом — ступенек на плавных переходах не видно
        uint i = uint(p.y) * uint(pc.size.x) + uint(p.x);
        vec2 rg = unpackHalf2x16(frame.fr[2u * i]), ba = unpackHalf2x16(frame.fr[2u * i + 1u]);
        // шум 0.07…0.93 по месту (interleaved gradient noise): уже ровные k/255 остаются собой (половинка точна до ±0.07)
        float n = 0.07 + 0.86 * fract(52.9829189 * fract(0.06711056 * float(p.x) + 0.00583715 * float(p.y)));
        vec3 v = (floor(clamp(vec3(rg, ba.x), 0.0, 1.0) * 255.0 + n) + 0.25) / 255.0;
        gl_FragDepth = 0.0;
        col = vec4(v, 1.0);
        return;
    }
    if (m == 12u || m == 13u) {   // размытие (blur_rect): шатёр по строкам (12) или столбцам (13), копия места — в frame
        ivec2 lo = vq.xy >> 4, hi = (vq.zw >> 4) - 1;
        if (p.x < lo.x || p.y < lo.y || p.x > hi.x || p.y > hi.y) discard;
        if (pc.kr > 0 && kcov(p) < 128u) discard;   // под clip_round: углы снаружи скругления не размываются
        int R = int(vcm.x), W = int(pc.size.x);
        ivec2 d = m == 12u ? ivec2(1, 0) : ivec2(0, 1);
        gl_FragDepth = 0.0;
        if (pc.hdr != 0) {   // кадр RGBA16F: дробно, без округления
            vec3 acc = vec3(0.0);
            for (int t = -2 * R; t <= 2 * R; t++) {
                ivec2 q = clamp(p + d * t, lo, hi);
                uint i = uint(q.y * W + q.x);
                vec2 rg = unpackHalf2x16(frame.fr[2u * i]), ba = unpackHalf2x16(frame.fr[2u * i + 1u]);
                acc += float(2 * R + 1 - abs(t)) * vec3(rg, ba.x);
            }
            col = vec4(acc / float((2 * R + 1) * (2 * R + 1)), 1.0);
            return;
        }
        uint sr = 0u, sg = 0u, sb = 0u;
        for (int t = -2 * R; t <= 2 * R; t++) {
            ivec2 q = clamp(p + d * t, lo, hi);
            uint v = frame.fr[uint(q.y * W + q.x)], wt = uint(2 * R + 1 - abs(t));
            sr += (v >> 16 & 255u) * wt; sg += (v >> 8 & 255u) * wt; sb += (v & 255u) * wt;
        }
        uint S = uint((2 * R + 1) * (2 * R + 1));
        col = vec4((vec3(float((sr + S / 2u) / S), float((sg + S / 2u) / S), float((sb + S / 2u) / S)) + 0.25) / 255.0, 1.0);
        return;
    }
    if (m == 20u) {   // размытие на уменьшенной копии (blur_rect, большая сила): 0 — копия 2×2 → 1, 2 — шатёр по строкам, столбцам → 3 — обратно
        ivec2 lo = vq.xy >> 4, hi = (vq.zw >> 4) - 1;
        if (p.x < lo.x || p.y < lo.y || p.x > hi.x || p.y > hi.y) discard;
        uvec4 P0 = planes.pl[vcm.x], P1 = planes.pl[vcm.x + 1u];
        ivec2 o = ivec2(P0.xy), l = p - o, n = ivec2(P0.zw) - 1, n2 = ivec2((int(P0.z) + 1) / 2, (int(P0.w) + 1) / 2) - 1;
        uint W = uint(pc.size.x), sb = W * uint(pc.size.y) + P1.x, st = P1.z, w2 = uint(n2.x + 1);
        int R = int(P1.y);
        gl_FragDepth = 0.0;
        if (st == 3u && pc.kr > 0 && kcov(p) < 128u) {   // под clip_round: снаружи скругления — как было (копия места)
            uint i = uint(p.y) * W + uint(p.x);
            if (pc.hdr != 0) { vec2 rg = unpackHalf2x16(frame.fr[2u * i]), ba = unpackHalf2x16(frame.fr[2u * i + 1u]); col = vec4(rg, ba.x, 1.0); }
            else { uint v = frame.fr[i]; col = vec4((vec3(float(v >> 16 & 255u), float(v >> 8 & 255u), float(v & 255u)) + 0.25) / 255.0, 1.0); }
            return;
        }
        ivec2 q[4];
        int wt[4], nq = 4, S = 4;
        if (st == 0u) {   // четыре точки места → одна
            ivec2 a = min(2 * l, n), b = min(2 * l + 1, n);
            q[0] = o + a; q[1] = o + ivec2(b.x, a.y); q[2] = o + ivec2(a.x, b.y); q[3] = o + b;
            wt[0] = wt[1] = wt[2] = wt[3] = 1;
        } else if (st == 3u) {   // обратно: ближайшие четыре точки копии с весами 9, 3, 3, 1 (из 16)
            ivec2 i0 = l >> 1, i1 = clamp(i0 + ((l & 1) * 2 - 1), ivec2(0), n2);
            q[0] = i0; q[1] = ivec2(i1.x, i0.y); q[2] = ivec2(i0.x, i1.y); q[3] = i1;
            wt[0] = 9; wt[1] = 3; wt[2] = 3; wt[3] = 1; S = 16;
        } else nq = 0;
        if (pc.hdr != 0) {
            vec3 acc = vec3(0.0);
            if (nq == 0) {
                ivec2 d = st == 1u ? ivec2(1, 0) : ivec2(0, 1);
                for (int t = -2 * R; t <= 2 * R; t++) {
                    ivec2 c = clamp(l + d * t, ivec2(0), n2);
                    uint i = sb + uint(c.y) * w2 + uint(c.x);
                    vec2 rg = unpackHalf2x16(frame.fr[2u * i]), ba = unpackHalf2x16(frame.fr[2u * i + 1u]);
                    acc += float(2 * R + 1 - abs(t)) * vec3(rg, ba.x);
                }
                col = vec4(acc / float((2 * R + 1) * (2 * R + 1)), 1.0);
                return;
            }
            for (int k2 = 0; k2 < 4; k2++) {
                uint i = st == 0u ? uint(q[k2].y) * W + uint(q[k2].x) : sb + uint(q[k2].y) * w2 + uint(q[k2].x);
                vec2 rg = unpackHalf2x16(frame.fr[2u * i]), ba = unpackHalf2x16(frame.fr[2u * i + 1u]);
                acc += float(wt[k2]) * vec3(rg, ba.x);
            }
            col = vec4(acc / float(S), 1.0);
            return;
        }
        uvec3 s = uvec3(0u);
        if (nq == 0) {
            ivec2 d = st == 1u ? ivec2(1, 0) : ivec2(0, 1);
            for (int t = -2 * R; t <= 2 * R; t++) {
                ivec2 c = clamp(l + d * t, ivec2(0), n2);
                uint v = frame.fr[sb + uint(c.y) * w2 + uint(c.x)];
                s += uvec3(v >> 16 & 255u, v >> 8 & 255u, v & 255u) * uint(2 * R + 1 - abs(t));
            }
            S = (2 * R + 1) * (2 * R + 1);
        } else for (int k2 = 0; k2 < 4; k2++) {
            uint v = frame.fr[st == 0u ? uint(q[k2].y) * W + uint(q[k2].x) : sb + uint(q[k2].y) * w2 + uint(q[k2].x)];
            s += uvec3(v >> 16 & 255u, v >> 8 & 255u, v & 255u) * uint(wt[k2]);
        }
        uvec3 r = (s + uint(S) / 2u) / uint(S);
        col = vec4((vec3(r) + 0.25) / 255.0, 1.0);
        return;
    }
    if (m == 15u) {   // группа ложится (group_end): запас — нарисованное, маска, что под ней; планы — место, флаги, фильтры
        ivec2 lo = vq.xy >> 4, hi = vq.zw >> 4;
        if (p.x < lo.x || p.y < lo.y || p.x >= hi.x || p.y >= hi.y) discard;
        uint at = vcm.x;
        uvec4 P0 = planes.pl[at], P1 = planes.pl[at + 1u];
        uint fl = P1.w, op = fl & 255u, bl = (fl >> 8) & 255u, nf = (fl >> 20) & 15u;
        bool top = (fl & 0x10000u) != 0u, hasm = (fl & 0x20000u) != 0u;
        uint base = uint(pc.size.x) * uint(pc.size.y), i = uint(p.y - int(P0.y)) * P0.z + uint(p.x - int(P0.x));
        gl_FragDepth = 0.0;
        uint kc = pc.kr > 0 ? kcov(p) : 255u;
        if (pc.hdr != 0) {
            vec4 L = lpx16(base + P1.x + i);
            float A = L.a; vec3 pp = min(L.rgb, vec3(A));
            if (hasm) { float mk = lpx16(base + P1.y + i).a; A *= mk / 255.0; pp *= mk / 255.0; }
            if (nf == 0u && bl == 0u) { A *= float(op) / 255.0; pp *= float(op) / 255.0; }
            else {
                if (A <= 0.0) discard;
                vec3 sc = min(pp * 255.0 / A, vec3(255.0));
                float a = A;
                for (uint f = 0u; f < nf; f++) {
                    uvec4 r0 = planes.pl[at + 2u + 3u * f], r1 = planes.pl[at + 3u + 3u * f], r2 = planes.pl[at + 4u + 3u * f];
                    if ((fl & (1u << (24u + f))) != 0u) { a = clamp(a * float(int(r0.x)) / 1024.0, 0.0, 255.0); continue; }
                    vec3 n = vec3(dot(vec3(ivec3(r0.xyz)), sc), dot(vec3(ivec3(r1.xyz)), sc), dot(vec3(ivec3(r2.xyz)), sc)) + vec3(float(int(r0.w)), float(int(r1.w)), float(int(r2.w)));
                    sc = clamp(n / 1024.0, 0.0, 255.0);
                }
                a *= float(op) / 255.0;
                if (bl != 0u && a > 0.0) {
                    vec4 U = lpx16(base + P1.z + i);
                    float ua = top ? 255.0 : U.a;
                    if (ua > 0.0) {
                        vec3 ub = top ? U.rgb : min(U.rgb * 255.0 / ua, vec3(255.0));
                        sc = ((255.0 - ua) * sc + ua * vec3(blendf(bl, ub.r, sc.r), blendf(bl, ub.g, sc.g), blendf(bl, ub.b, sc.b))) / 255.0;
                    }
                }
                A = a; pp = sc * a / 255.0;
            }
            A *= float(kc) / 255.0; pp *= float(kc) / 255.0;
            if (A <= 0.0) discard;
            col = vec4(pp, A) / 255.0;
            return;
        }
        uint lp = frame.fr[base + P1.x + i];
        int A = int(lp >> 24);
        ivec3 pp = min(ivec3(int((lp >> 16) & 255u), int((lp >> 8) & 255u), int(lp & 255u)), ivec3(A));
        if (hasm) { int mk = int(frame.fr[base + P1.y + i] >> 24); A = (A * mk + 127) / 255; pp = (pp * mk + 127) / 255; }
        if (nf == 0u && bl == 0u) { A = (A * int(op) + 127) / 255; pp = (pp * int(op) + 127) / 255; }
        else {
            if (A == 0) discard;
            ivec3 sc = min((pp * 255 + A / 2) / A, ivec3(255));
            int a = A;
            for (uint f = 0u; f < nf; f++) {
                ivec4 r0 = ivec4(planes.pl[at + 2u + 3u * f]), r1 = ivec4(planes.pl[at + 3u + 3u * f]), r2 = ivec4(planes.pl[at + 4u + 3u * f]);
                if ((fl & (1u << (24u + f))) != 0u) { a = clamp((a * r0.x + 512) >> 10, 0, 255); continue; }
                ivec3 n = ivec3(r0.x * sc.r + r0.y * sc.g + r0.z * sc.b + r0.w + 512, r1.x * sc.r + r1.y * sc.g + r1.z * sc.b + r1.w + 512,
                                r2.x * sc.r + r2.y * sc.g + r2.z * sc.b + r2.w + 512) >> 10;
                sc = clamp(n, ivec3(0), ivec3(255));
            }
            a = (a * int(op) + 127) / 255;
            if (bl != 0u && a > 0) {
                uint up = frame.fr[base + P1.z + i];
                int ua = top ? 255 : int(up >> 24);
                if (ua > 0) {
                    ivec3 ub = ivec3(int((up >> 16) & 255u), int((up >> 8) & 255u), int(up & 255u));
                    if (ua < 255) ub = min((ub * 255 + ua / 2) / ua, ivec3(255));
                    sc = ((255 - ua) * sc + ua * ivec3(blendch(bl, ub.r, sc.r), blendch(bl, ub.g, sc.g), blendch(bl, ub.b, sc.b)) + 127) / 255;
                }
            }
            A = a;
            pp = (sc * a + 127) / 255;
        }
        if (kc < 255u) { A = (A * int(kc) + 127) / 255; pp = (pp * int(kc) + 127) / 255; }
        if (A == 0) discard;
        col = vec4(vec3(pp), float(A)) / 255.0;
        return;
    }
    float depth = 0.0;
    uint a = 255u;   // прямоугольник и круг: старший байт цвета — прозрачность (rgba)
    uint c = vcm.x;
    if ((k == 0u && m == 0u) || k == 1u) a = 255u - (vcm.x >> 24);
    if (m != 0u && k == 0u) {   // треугольник: m = 1 — плоский, m = 2 | (место << 2) — из сетки (3D), m = 3 — сетка с видеокарты (tb3.vert)
        if (!edge(vq.xy, vq.zw, p) || !edge(vq.zw, vo, p) || !edge(vo, vq.xy, p)) discard;
        if ((m & 2u) != 0u) {   // глубина: та же целая формула, что tb_tri3_depth в runtime.h
            uvec4 P = m == 3u ? vp : planes.pl[m >> 2];
            uint kk = P.z + P.x * uint(2 * p.x + 1) + P.y * uint(2 * p.y + 1);
            depth = float(clamp(int(kk) >> 6, 0, 16777215)) / 16777216.0;
        }
    } else if (k == 1u) {
        int i = p.x - vo.x, j = p.y - vo.y;
        if ((m & (3u << 28)) == (3u << 28)) a = fancy(p, m & 0x0FFFFFFFu, vo, c);   // градиент или дуга
        else if ((m & (3u << 28)) == 0u) {
            int r = int(m & 0x3FFFFFu);
            if (i * i + j * j > r * r + r) discard;
        } else {   // сглаженный угол (бит 29) или угол тени (бит 28): центр vo — угол между точками
            int dx = 2 * i + 1, dy = 2 * j + 1;
            uint q = uint(dx * dx + dy * dy);
            if ((m & (1u << 29)) != 0u) a = (round_cov(q, int(m & 2047u)) * a + 127u) / 255u;
            else {
                int r = int(m & 2047u), size = int((m >> 11) & 2047u);
                if (pc.hdr != 0 && q > uint(4 * r * r) && q < uint(4 * (r + size) * (r + size))) {   // тень дробно: g — в 1/16 точки
                    float g = clamp(float((r + size) * 128 - int(isq(q * 4096u))) / 8.0, 0.0, float(size * 16)), S = float(size * 16);
                    fa = float(a) * g * g / (S * S);
                    fcol = vec3(uvec3((c >> 16) & 255u, (c >> 8) & 255u, c & 255u));
                }
                a = shadow_a(q, r, size, a);
                if (fa > 0.0 && a == 0u) a = 1u;   // дробная тень ещё видна
            }
        }
    } else if (k == 2u) {
        int s = int(m & 0x3FFFFFu), cx = (p.x - vo.x) / s, ry = (p.y - vo.y) / s;
        uint g = (m >> 22) & 255u;
        uint b = (font.f[g][ry >> 2] >> (uint(ry & 3) * 8u)) & 255u;
        if ((b & (0x80u >> uint(cx))) == 0u) discard;
    }
    if (a == 0u) discard;
    if (k == 3u) {
        uint v = img.px[vcm.x + uint(p.y - vo.y) * (m & 0x3FFFFFu) + uint(p.x - vo.x)];
        a = v >> 24;
        if ((m & (1u << 29)) != 0u) { if (a == 0u) discard; }   // буква шрифта: смешать с фоном по прозрачности a
        else { if (a < 128u) discard; a = 255u; }
        c = v;
    }
    if (pc.kr > 0 && !(k == 0u && (m & 2u) != 0u)) {   // 2D под скруглённой обрезкой (3D её не слушает)
        a = (a * kcov(p) + 127u) / 255u;
        if (a == 0u) discard;
    }
    gl_FragDepth = depth;
    // смешивание ONE, ONE_MINUS_SRC_ALPHA: свою часть цвета (c * a / 255) считаем здесь целыми числами,
    // тогда на любой видеокарте точка = своя часть + округлённая часть фона, как в tb_draw_image_a
    if (pc.hdr != 0 && !(k == 0u && (m & 2u) != 0u)) {   // кадр RGBA16F: своя часть цвета без округления
        float af = fa >= 0.0 ? fa : float(a);
        if (fa >= 0.0 && pc.kr > 0) af = af * float(kcov(p)) / 255.0;
        vec3 cf = fa >= 0.0 ? fcol : vec3(uvec3((c >> 16) & 255u, (c >> 8) & 255u, c & 255u));
        col = vec4(cf * (af / 65025.0), af / 255.0);
        return;
    }
    uvec3 kk = (uvec3((c >> 16) & 255u, (c >> 8) & 255u, c & 255u) * a + 127u) / 255u;
    col = vec4(vec3(kk), float(a)) / 255.0;
}
