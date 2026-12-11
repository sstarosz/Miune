// Miune Vulkan backend — fragment shader for all 2D primitives.
//
// Flags (aShape.z):
//   bit 0 (1)  textured quad: sample the glyph/image atlas
//   bit 1 (2)  stroke: rounded-rect RING (fill is the solid rounded rect)
//   bit 2 (4)  ClearType glyph: the atlas holds per-channel (R,G,B) coverage
//   bit 3 (8)  solid: just the color (polygons and meshes)
//   bit 4 (16) mask: a piece of a line, which a later draw gives its color
//
// A line is made of overlapping pieces, and should show its color only once.
// Its pieces write 1 - opacity * coverage to the target's alpha, where the
// blending keeps the smallest; everything here is opaque, so that was 1. Then
// a quad over all of them blends by that alpha, and sets it to 1 again.
//
// The target is multisampled, which antialiases the edges of polygons and
// rotated images. Shapes compute their own, finer coverage below.
//
// Output is PREMULTIPLIED alpha (blending: ONE / ONE_MINUS_SRC_ALPHA), like
// the Direct2D backend, so the two backends composite identically.
//
// Built twice and embedded as C headers by tools/embed_spv.py:
//   miune2dFrag      plain
//   miune2dFragDual  dual-source (-DMIUNE_DUAL_SOURCE)
// The dual-source variant writes a second, per-channel blend weight so
// ClearType text can blend each color channel with its own coverage
// (blending: ONE / ONE_MINUS_SRC1_COLOR). It needs the dualSrcBlend device
// feature; without it text is grayscale.
//
// Text contrast and gamma correction follow DirectWrite's own blending
// (adapted from Microsoft Terminal's dwrite.hlsl, MIT license,
// https://github.com/microsoft/terminal, Copyright (c) Microsoft Corporation).
#version 450

layout(location = 0) in vec2 vUV;
layout(location = 1) in vec4 vColor;
layout(location = 2) flat in vec4 vShape;
layout(location = 3) in vec2 vLocal;
layout(location = 4) flat in vec2 vRectSize;

layout(binding = 0) uniform sampler2DArray uAtlas;    // glyph pages (RGBA coverage)
layout(binding = 1) uniform sampler2DArray uImages;   // image pages (RGBA)

layout(push_constant) uniform Push {
    vec2 scale;        // DIP -> physical pixels (vertex stage)
    vec2 fbSize;       // framebuffer size, physical pixels (vertex stage)
    vec4 gammaRatios;  // DirectWrite gamma-correction ratios
    vec2 contrast;     // x = grayscale, y = ClearType enhanced contrast
} pc;

#ifdef MIUNE_DUAL_SOURCE
layout(location = 0, index = 0) out vec4 outColor;
layout(location = 0, index = 1) out vec4 outBlend;   // per-channel coverage
#else
layout(location = 0) out vec4 outColor;
#endif

// ---- DirectWrite-style text contrast / gamma (see header) ----
float colorBrightness(vec3 c) { return dot(c, vec3(0.30, 0.59, 0.11)); }
float lightOnDarkContrast(float k, vec3 c) {
    return k * clamp(4.0 * (0.75 - colorBrightness(c)), 0.0, 1.0);
}
float enhanceContrast(float a, float k) { return a * (k + 1.0) / (a * k + 1.0); }
vec3 enhanceContrast3(vec3 a, float k) { return a * (k + 1.0) / (a * k + 1.0); }
float alphaCorrection(float a, float b, vec4 g) {
    return a + a * (1.0 - a) * ((g.x * b + g.y) * a + (g.z * b + g.w));
}
vec3 alphaCorrection3(vec3 a, vec3 b, vec4 g) {
    return a + a * (1.0 - a) * ((g.x * b + g.y) * a + (g.z * b + g.w));
}

// Signed distance to a rounded rect centered at the origin.
float sdRoundRect(vec2 p, vec2 halfSize, float r) {
    vec2 q = abs(p) - halfSize + vec2(r);
    return min(max(q.x, q.y), 0.0) + length(max(q, vec2(0.0))) - r;
}

// How much of the pixel around p the rounded rect covers (0..1). The distance
// is measured in pixels along the edge's own direction, so edges are one pixel
// soft at any scale, also when x and y are scaled differently.
float coverage(vec2 p, vec2 halfSize, float r) {
    vec2 q = abs(p) - halfSize + vec2(r);
    vec2 n = min(q.x, q.y) > 0.0 ? normalize(q)
                                 : (q.x > q.y ? vec2(1.0, 0.0) : vec2(0.0, 1.0));
    n *= vec2(p.x < 0.0 ? -1.0 : 1.0, p.y < 0.0 ? -1.0 : 1.0);
    float px = max(length(vec2(dot(n, dFdx(p)), dot(n, dFdy(p)))), 1e-6);
    float d = sdRoundRect(p, halfSize, r);
    // Minus what reaches past the opposite edge: shapes thinner than a pixel
    // fade out instead of staying half visible.
    float across = 2.0 * min(halfSize.x, halfSize.y);
    return clamp(0.5 - d / px, 0.0, 1.0) - clamp(0.5 - (d + across) / px, 0.0, 1.0);
}

void emit(vec4 premul, vec3 channelCoverage) {
    outColor = premul;
#ifdef MIUNE_DUAL_SOURCE
    outBlend = vec4(channelCoverage, premul.a);
#endif
}

void main() {
    const int flags = int(vShape.z + 0.5);

    if ((flags & 1) != 0) {
        // Textured quad: glyph atlas pages < 256, image pages >= 256. At a
        // partly covered pixel vUV may lie outside of the quad: stay within
        // the picture (vRectSize = its first texel, vShape.xy = its last).
        vec2 uv = clamp(vUV, vRectSize, vShape.xy);
        if (vShape.w < 256.0) {
            vec3 cov = texture(uAtlas, vec3(uv, vShape.w)).rgb;
            vec3 fg = vColor.rgb;
#ifdef MIUNE_DUAL_SOURCE
            if ((flags & 4) != 0) {
                // ClearType: each channel blends with its own coverage.
                float k = lightOnDarkContrast(pc.contrast.y, fg);
                vec3 w = alphaCorrection3(enhanceContrast3(cov, k), fg, pc.gammaRatios);
                w = clamp(w, 0.0, 1.0) * vColor.a;
                float a = max(w.r, max(w.g, w.b));
                if (a <= 0.0) discard;
                outColor = vec4(fg * w, a);
                outBlend = vec4(w, a);
                return;
            }
#endif
            float k = lightOnDarkContrast(pc.contrast.x, fg);
            float a = alphaCorrection(enhanceContrast(cov.g, k), colorBrightness(fg),
                                      pc.gammaRatios);
            a = clamp(a, 0.0, 1.0) * vColor.a;
            if (a <= 0.0) discard;
            emit(vec4(fg * a, a), vec3(a));
            return;
        }
        vec4 col = texture(uImages, vec3(uv, vShape.w - 256.0)) * vColor;
        if (col.a <= 0.0) discard;
        emit(col, vec3(col.a));
        return;
    }

    if ((flags & 8) != 0) {
        emit(vec4(vColor.rgb * vColor.a, vColor.a), vec3(vColor.a));
        return;
    }

    vec2 p = vLocal - vRectSize * 0.5;             // relative to the center
    float alpha = coverage(p, vRectSize * 0.5, vShape.x);
    if ((flags & 2) != 0) {
        // Ring: inside the outer edge, outside the inner edge.
        vec2 inner = vRectSize * 0.5 - vec2(vShape.y);
        if (min(inner.x, inner.y) > 0.0)
            alpha = max(alpha - coverage(p, inner, max(vShape.x - vShape.y, 0.0)), 0.0);
    }

    vec4 col = vec4(vColor.rgb * vColor.a, vColor.a) * alpha;
    if (col.a <= 0.0) discard;
    if ((flags & 16) != 0) col = vec4(1.0 - col.a);
    emit(col, vec3(col.a));
}
