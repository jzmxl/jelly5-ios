#version 300 es
// Jelly5's liquid glass pane (upstream app/shaders/liquid_glass.pipe). SPDX-License-Identifier: GPL-3.0-or-later
precision highp float;
in vec2 uv; out vec4 out_color;
uniform vec4 g[6];   /* rect, shape, light, tone, tint, more */
uniform sampler2D uSource;
vec4 S(vec2 px) { vec2 t = px * g[1].zw; return texture(uSource, vec2(t.x, 1.0 - t.y)); }
void main() {
    vec2 px = vec2(uv.x, 1.0 - uv.y) / g[1].zw;
    vec2 lo = g[0].xy, hi = g[0].zw;
    vec2 c = 0.5 * (lo + hi), half_size = 0.5 * (hi - lo);
    float r = min(g[1].x, min(half_size.x, half_size.y));

    /* Signed distance to the rounded box (negative inside) and its outward normal. */
    vec2 rel = px - c;
    vec2 q = abs(rel) - (half_size - vec2(r));
    vec2 qo = max(q, vec2(0.0));
    float d = length(qo) + min(max(q.x, q.y), 0.0) - r;
    vec2 n;
    if (qo.x > 0.0 || qo.y > 0.0)
        n = normalize(qo);
    else
        n = q.x > q.y ? vec2(1.0, 0.0) : vec2(0.0, 1.0);
    n *= sign(rel + vec2(1e-4));

    float coverage = clamp(0.5 - d, 0.0, 1.0);
    if (coverage <= 0.0)
        discard;

    /* Refraction after OverShifted/LiquidGlass (MIT): with t the depth into the
     * pane (0 at the rim, 1 a half-height in), the picture is sampled pulled in
     * along the normal by h * (1 - f(t)^3), f(t) = 1 - b * (c e)^(-d t - a): a
     * thick lens, strongly bent at the rim and flat inside. */
    float h = max(min(half_size.x, half_size.y), 1.0);
    float t = max(-d, 0.0) / h;
    float f = 1.0 - 2.3 * pow(5.2 * 2.718281828, -6.9 * t - 0.7);
    float pull = h * (1.0 - pow(clamp(f, 0.0, 1.0), 3.0)) * g[2].w;
    /* The drop is a lens: it magnifies what lies under its middle as well. */
    vec2 off = -n * pull - rel * (g[5].z / (1.0 + g[5].z));
    /* Dispersion along the rim: red bends least, blue most - the rainbow edge. */
    vec2 spread = -n * pull * g[5].w;
    vec3 col;
    col.r = S((px + off - spread)).r;
    col.g = S((px + off)).g;
    col.b = S((px + off + spread)).b;

    /* Vibrancy, then the tint. */
    float luma = dot(col, vec3(0.2126, 0.7152, 0.0722));
    col = mix(vec3(luma), col, g[3].x) * g[3].y;
    col = mix(col, g[4].rgb, g[3].z);
    /* Legibility: over a bright picture the glass darkens itself, so white text
     * on it still reads (Apple's clear glass does the same); a dark one is left. */
    col *= 1.0 - g[5].y * smoothstep(0.42, 0.9, luma);
    /* The focus drop: the same glass, lifted toward white. */
    col = mix(col, vec3(1.0), 0.09 * g[5].x);

    vec2 L = normalize(g[2].xy);
    float lit = dot(n, L);
    /* Glow along the rim, by angle: brightest toward the light, darker opposite. */
    float edge = 1.0 - smoothstep(0.0, 0.12 * h, -d);
    float ang = dot(normalize(rel / max(half_size, vec2(1.0))), L);
    col *= 1.0 + 0.32 * g[2].z * ang * edge;
    /* Thickness: a soft inner shadow just inside the rim, deepest away from the
     * light, as the pane's edge turns away. */
    float inner = smoothstep(1.5, 4.0, -d) * (1.0 - smoothstep(4.0, 14.0, -d));
    col *= 1.0 - inner * (0.10 + 0.12 * max(-lit, 0.0)) * g[2].z;
    /* The rim: not a drawn line but a soft band of light where the pane turns -
     * broad toward the light, fainter opposite where the light leaves it - with
     * only a hairline of its own. */
    float band = 1.0 - smoothstep(0.0, max(0.22 * h, 3.0), -d);
    float hair = 1.0 - smoothstep(0.0, 1.4, -d);
    /* Mostly on the side toward the light, faint opposite, nothing in between: a
     * light all the way round read as a white frame. */
    float side = 0.45 * pow(max(lit, 0.0), 1.5) + 0.12 * pow(max(-lit, 0.0), 1.5);
    col += vec3((band * band * side * 0.45 + hair * side * 0.6) * g[2].z * (1.0 + 0.5 * g[5].x));
    /* Sheen from above, and a little grain so it reads as a material. */
    float from_top = (px.y - lo.y) / max(hi.y - lo.y, 1.0);
    col += vec3((1.0 - smoothstep(0.0, 0.5, from_top)) * g[4].a);
    col += (fract(sin(dot(px, vec2(12.9898, 78.233))) * 43758.5453) - 0.5) * 0.02 * (1.0 - g[5].x);

    float a = coverage * g[3].w;
    float behind = S(px).a;
    out_color = vec4(clamp(col, 0.0, 1.0) * a, a * mix(0.62, 1.0, behind));
}

