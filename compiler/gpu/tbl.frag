#version 450
#extension GL_ARB_gpu_shader_int64 : require
// Tachbit: «новый» треугольник 3D — свет по углам (солнце, лампы, блики, свечение), тени, туман, прозрачность.
// Та же целая формула, что tb_lit_px в runtime.h: кадр совпадает с процессором точка в точку.
// Значение в точке = (e0·v0·W0 + e1·v1·W1 + e2·v2·W2) / (e0·W0 + e1·W1 + e2·W2): e — стороны треугольника
// для этой точки (как в edge), W — 1/z угла
layout(location = 0) flat in ivec2 vo;
layout(location = 1) flat in uvec2 vcm;
layout(location = 2) flat in ivec4 vq;
layout(location = 3) flat in uvec4 vp;
layout(std430, set = 0, binding = 1) readonly buffer Img { uint px[]; } img;
layout(std430, set = 0, binding = 2) readonly buffer Pl { uvec4 pl[]; } planes;
layout(std430, set = 0, binding = 5) readonly buffer Tex { ivec4 t[]; } tex;
layout(std430, set = 0, binding = 6) readonly buffer Lit { int r[]; } lit;     // tb_glit_t: 48 чисел на треугольник
layout(std430, set = 0, binding = 7) readonly buffer Sm { uint d[]; } sm;      // карты теней
layout(location = 0) out vec4 col;
bool edge(ivec2 a, ivec2 b, ivec2 p) {
    int64_t ex = int64_t(b.x - a.x), ey = int64_t(b.y - a.y), e = ex * int64_t(32 * p.y + 16 - 2 * a.y) - ey * int64_t(32 * p.x + 16 - 2 * a.x);   // углы × 16 (доля точки), центр точки 16p + 8
    return e > 0 || (e == 0 && (ey > 0 || (ey == 0 && ex < 0)));
}
int64_t ledge(ivec2 a, ivec2 b, ivec2 p) {
    return (int64_t(b.x - a.x) * int64_t(32 * p.y + 16 - 2 * a.y) - int64_t(b.y - a.y) * int64_t(32 * p.x + 16 - 2 * a.x)) >> 8;
}
int64_t fdiv(int64_t a, int64_t b) {
    if (a >= 0l) return int64_t(uint64_t(a) / uint64_t(b));
    return -int64_t((uint64_t(-a) + uint64_t(b) - 1ul) / uint64_t(b));
}
int64_t i64(int lo, int hi) { return (int64_t(hi) << 32) | int64_t(uint(lo)); }
// анизотропная фильтрация: то же, что tb_tex_px в runtime.h (уменьшенные копии, плавно между точками и копиями,
// до 16 проб вдоль следа точки)
uint64_t isq64(uint64_t n) {
    uint64_t r = uint64_t(sqrt(float(n)));
    while (r * r > n) r--;
    while ((r + 1ul) * (r + 1ul) <= n) r++;
    return r;
}
// цвет → линейная яркость i · (i + 2) и обратно — как tb_lin_of / tb_srgb_enc в runtime.h
uint lin_of(uint i) { return i * (i + 2u); }
uint srgb_enc(uint64_t v) {
    uint64_t r = isq64(v + 1ul);
    uint64_t lo = r > 0ul ? r - 1ul : 0ul;
    if (lo > 255ul) lo = 255ul;
    if (lo < 255ul && (lo + 1ul) * (lo + 3ul) - v < v - lo * (lo + 2ul)) lo++;
    return uint(lo);
}
uint mip_lv(ivec4 t3, int k, inout int64_t w, inout int64_t h) {
    uint o = uint(t3.x);
    w = int64_t(uint(t3.y)); h = int64_t(uint(t3.z));
    if (k > 0) {
        o = uint(t3.w);
        for (int j = 1; j < k; j++) o += uint(max(w >> j, 1l) * max(h >> j, 1l));
        w = max(w >> k, 1l); h = max(h >> k, 1l);
    }
    return o;
}
void bilin(uint o, int64_t w, int64_t h, int k, int64_t U, int64_t V, uint64_t wt, int64_t sc, inout u64vec4 s) {
    int64_t x = (U >> k) - 128l, y = (V >> k) - 128l;
    int64_t x0 = x >> 8, y0 = y >> 8, fx = x & 255l, fy = y & 255l;
    if (sc != 256l) { fx = clamp(fdiv((fx - 128l) * 256l, sc) + 128l, 0l, 256l); fy = clamp(fdiv((fy - 128l) * 256l, sc) + 128l, 0l, 256l); }
    if (x0 < 0l || x0 >= w) x0 -= fdiv(x0, w) * w;
    if (y0 < 0l || y0 >= h) y0 -= fdiv(y0, h) * h;
    int64_t x1 = x0 + 1l == w ? 0l : x0 + 1l, y1 = y0 + 1l == h ? 0l : y0 + 1l;
    for (int j = 0; j < 4; j++) {
        int64_t xx = (j & 1) != 0 ? x1 : x0, yy = (j >> 1) != 0 ? y1 : y0;
        uint64_t g = uint64_t((j & 1) != 0 ? fx : 256l - fx) * uint64_t((j >> 1) != 0 ? fy : 256l - fy) * wt;
        uint t = img.px[o + uint(yy) * uint(w) + uint(xx)];
        uint64_t a = uint64_t(t >> 24) * g;
        s.x += a; s.y += uint64_t(lin_of((t >> 16) & 255u)) * a; s.z += uint64_t(lin_of((t >> 8) & 255u)) * a; s.w += uint64_t(lin_of(t & 255u)) * a;
    }
}
int64_t tex_at(int64_t a, int64_t b, int64_t c, int d, int64_t X, int64_t Y) {
    int64_t W = int64_t((16777216 - d) >> 4);
    if (W < 1l) W = 1l;
    return fdiv(((c + a * X + b * Y) >> 6) * 16l, W);
}
int dep(uvec4 P, int x, int y) {
    uint kk = P.z + P.x * uint(2 * x + 1) + P.y * uint(2 * y + 1);
    return clamp(int(kk) >> 6, 0, 16777215);
}
bool tex_px(int r, uvec4 P, int d, ivec2 p, out uint tp) {
    ivec4 t0 = tex.t[r], t1 = tex.t[r + 1], t2 = tex.t[r + 2], t3 = tex.t[r + 3];
    int64_t au = i64(t0.x, t0.y), bu = i64(t0.z, t0.w), cu = i64(t1.x, t1.y), av = i64(t1.z, t1.w), bv = i64(t2.x, t2.y), cv = i64(t2.z, t2.w);
    int64_t X = int64_t(2 * p.x + 1), Y = int64_t(2 * p.y + 1);
    int64_t U = tex_at(au, bu, cu, d, X, Y), V = tex_at(av, bv, cv, d, X, Y);
    int64_t w = int64_t(uint(t3.y)), h = int64_t(uint(t3.z));
    if (t3.w == 0) {   // TB_ANISO=0: одна ближайшая точка
        int64_t u = fdiv(U, 256l), v = fdiv(V, 256l);
        u -= fdiv(u, w) * w;
        v -= fdiv(v, h) * h;
        tp = img.px[uint(t3.x) + uint(v) * uint(w) + uint(u)];
        return (tp >> 24) >= 128u;
    }
    int dx = dep(P, p.x + 1, p.y), dy = dep(P, p.x, p.y + 1);
    int64_t ux = clamp(tex_at(au, bu, cu, dx, X + 2l, Y) - U, -16777216l, 16777216l), vx = clamp(tex_at(av, bv, cv, dx, X + 2l, Y) - V, -16777216l, 16777216l);
    int64_t uy = clamp(tex_at(au, bu, cu, dy, X, Y + 2l) - U, -16777216l, 16777216l), vy = clamp(tex_at(av, bv, cv, dy, X, Y + 2l) - V, -16777216l, 16777216l);
    int64_t lx = ux * ux + vx * vx, ly = uy * uy + vy * vy;
    int64_t mj = lx > ly ? lx : ly, mn = lx > ly ? ly : lx, du = lx > ly ? ux : uy, dv = lx > ly ? vx : vy;
    int64_t L = int64_t(isq64(uint64_t(mj))), S = int64_t(isq64(uint64_t(mn))), m = max(S, 256l);
    int64_t N = clamp((L + m - 1l) / m, 1l, 16l);
    int64_t f = max(L / N, S), big = max(w, h);
    int k = 0;
    while (f >= 512l && (big >> (k + 1)) > 0l) { f >>= 1; k++; }
    int64_t fr = f >= 256l && f < 512l && (big >> (k + 1)) > 0l ? f - 256l : 0l;
    int64_t sc = k == 0 && L < 256l ? max(L, 1l) : 256l;
    u64vec4 s = u64vec4(0ul);
    int64_t w0 = 1l, h0 = 1l, w1 = 1l, h1 = 1l;
    uint o0 = mip_lv(t3, k, w0, h0), o1 = fr != 0l ? mip_lv(t3, k + 1, w1, h1) : 0u;
    for (int64_t i = 0l; i < N; i++) {
        int64_t q = 2l * i + 1l - N;
        int64_t tu = U + fdiv(du * q, 2l * N), tv = V + fdiv(dv * q, 2l * N);
        bilin(o0, w0, h0, k, tu, tv, uint64_t(256l - fr), sc, s);
        if (fr != 0l) bilin(o1, w1, h1, k + 1, tu, tv, uint64_t(fr), 256l, s);
    }
    uint64_t tot = uint64_t(N) << 24, A = (s.x + tot / 2ul) / tot;
    if (A < 128ul) return false;
    tp = uint(A << 24) | srgb_enc((s.y + s.x / 2ul) / s.x) << 16 | srgb_enc((s.z + s.x / 2ul) / s.x) << 8 | srgb_enc((s.w + s.x / 2ul) / s.x);
    return true;
}
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    ivec2 A = vq.xy, B = vq.zw, C = vo;
    if (!edge(A, B, p) || !edge(B, C, p) || !edge(C, A, p)) discard;
    uvec4 P = planes.pl[(vcm.y & 0x07FFFFFFu) >> 2];
    uint kk = P.z + P.x * uint(2 * p.x + 1) + P.y * uint(2 * p.y + 1);
    int d = clamp(int(kk) >> 6, 0, 16777215);
    int R = int(P.w) * 48;
    int flags = lit.r[R + 3];
    if ((flags & 4) != 0) d = (d & ~1) | ((flags >> 3) & 1);   // mesh_taa: младший бит глубины — метка «тонкая»
    uint base = vcm.x;
    int ti = lit.r[R + 43];
    if (ti >= 0) {   // картинка: как tbt.frag
        uint tp;
        if (!tex_px(ti * 4, P, d, p, tp)) discard;
        base = ((((tp >> 16) & 255u) * ((base >> 16) & 255u) + 127u) / 255u) << 16 | ((((tp >> 8) & 255u) * ((base >> 8) & 255u) + 127u) / 255u) << 8
             | (((tp & 255u) * (base & 255u) + 127u) / 255u);
    }
    int64_t e0 = ledge(B, C, p), e1 = ledge(C, A, p), e2 = ledge(A, B, p);
    int64_t dn = e0 * int64_t(lit.r[R]) + e1 * int64_t(lit.r[R + 1]) + e2 * int64_t(lit.r[R + 2]);
    if (dn < 1l) dn = 1l;
    int64_t v[11];
    int nv = (flags & 1) != 0 ? 11 : 8;
    for (int k = 0; k < nv; k++)
        v[k] = fdiv(e0 * int64_t(lit.r[R + 4 + k]) + e1 * int64_t(lit.r[R + 16 + k]) + e2 * int64_t(lit.r[R + 28 + k]), dn);
    int64_t sh = 256l;
    if ((flags & 1) != 0) {
        int64_t N = int64_t(lit.r[R + 44]), lx = v[8] - 8l, ly = v[9] - 8l, ld = v[10], mb = int64_t(lit.r[R + 45]);
        int64_t nx = (v[8] - int64_t(lit.r[R + 46])) * 4l - 8l, ny = (v[9] - int64_t(lit.r[R + 47])) * 4l - 8l;
        if ((nx >> 4) >= 1l && (nx >> 4) + 2l < N && (ny >> 4) >= 1l && (ny >> 4) + 2l < N) { lx = nx; ly = ny; mb += N * N; }
        int64_t ix = lx >> 4, fx = lx & 15l, iy = ly >> 4, fy = ly & 15l;
        sh = 0l;
        for (int k = 0; k < 16; k++) {
            int64_t a = int64_t(k & 3), b = int64_t(k >> 2), i = ix - 1l + a, j = iy - 1l + b;
            int64_t w = (a == 0l ? 16l - fx : a == 3l ? fx : 16l) * (b == 0l ? 16l - fy : b == 3l ? fy : 16l);
            if (i < 0l || j < 0l || i >= N || j >= N || ld <= int64_t(sm.d[uint(mb + j * N + i)])) sh += w;
        }
        sh = (sh * 256l + 1152l) / 2304l;
    }
    int64_t ft = 0l;
    if ((flags & 2) != 0) {
        int64_t zq = fdiv(205l << 24, 16777216l - int64_t(d)), fn = int64_t(lit.r[R + 41]), ff = int64_t(lit.r[R + 42]);
        ft = zq <= fn ? 0l : zq >= ff ? 256l : (zq - fn) * 256l / (ff - fn);
    }
    uint a = uint(flags >> 8) & 255u, fc = uint(lit.r[R + 40]);
    uvec3 o;
    for (int k = 0; k < 3; k++) {
        int s = 16 - 8 * k;
        int64_t cb = int64_t((base >> uint(s)) & 255u), M = v[k] + ((v[6] * sh) >> 8), Ad = v[3 + k] + ((v[7] * sh) >> 8);
        int64_t r = ((cb * M + 128l) >> 8) + ((Ad + 8l) >> 4);
        if (r > 255l) r = 255l;
        if ((flags & 2) != 0) r = (r * (256l - ft) + int64_t((fc >> uint(s)) & 255u) * ft + 128l) >> 8;
        o[k] = uint(r);
    }
    gl_FragDepth = float(d) / 16777216.0;
    // прозрачный: своя часть цвета (c · a / 255) здесь, фон смешивает видеокарта (как tb_draw_image_a)
    uvec3 kk3 = (o * a + 127u) / 255u;
    col = vec4(vec3(kk3), float(a)) / 255.0;
}
