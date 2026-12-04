#version 450
// Tachbit: одна фигура кадра = один «экземпляр» (instance). Вершины — 4 угла прямоугольника.
// q = x0, y0, x1, y1 (уже обрезан окном, в точках), o = начало фигуры, cm = цвет и вид
layout(location = 0) in ivec4 q;
layout(location = 1) in ivec2 o;
layout(location = 2) in uvec2 cm;
layout(push_constant) uniform P { vec2 size; } pc;
layout(location = 0) flat out ivec2 vo;
layout(location = 1) flat out uvec2 vcm;
layout(location = 2) flat out ivec4 vq;
layout(location = 3) flat out uvec4 vp;   // плоскость глубины сетки на видеокарте (tb3.vert); здесь не нужна
void main() {
    int v = gl_VertexIndex;
    ivec4 b = q;
    if (cm.y != 0u && (cm.y >> 30) == 0u) {   // треугольник (2D и 3D): углы q.xy, q.zw, o — квадрат вокруг, внутри решает tb.frag
        b.xy = min(min(q.xy, q.zw), o) >> 4;          // углы — в 1/16 точки
        b.zw = (max(max(q.xy, q.zw), o) >> 4) + 1;
        b = clamp(b, ivec4(0), ivec4(ivec2(pc.size), ivec2(pc.size)));
    }
    vec2 p = vec2((v & 1) != 0 ? b.z : b.x, (v & 2) != 0 ? b.w : b.y);
    gl_Position = vec4(p / pc.size * 2.0 - 1.0, 0.0, 1.0);
    vo = o;
    vcm = cm;
    vq = q;
    vp = uvec4(0u);
}
