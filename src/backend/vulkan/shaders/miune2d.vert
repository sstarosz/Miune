// Miune Vulkan backend — shared vertex shader for all 2D primitives.
//
// One vertex format for everything: each vertex carries its corner position
// (DIP), the rect it belongs to (origin + size, same for all four corners),
// UV + texture page for textured quads, the color, and the shape parameters
// (corner radius, stroke width, flags). The fragment shader evaluates the
// rounded-rect SDF (or samples the atlas for textured quads).
#version 450

layout(location = 0) in vec2 aPos;      // corner position, DIP
layout(location = 1) in vec2 aRectXY;   // rect origin, DIP (same for all 4 verts)
layout(location = 2) in vec2 aRectSize; // rect size, DIP
layout(location = 3) in vec2 aUV;
layout(location = 4) in vec4 aColor;
layout(location = 5) in vec4 aShape;    // x=cornerRadius, y=strokeWidth, z=flags, w=texPage
layout(location = 6) in vec4 aShape2;   // x=rotation(rad), y=pivotX, z=pivotY (fraction of rect)

layout(push_constant) uniform Push {
    vec2 scale;        // DIP -> physical pixels
    vec2 fbSize;       // framebuffer size, physical pixels
    vec4 gammaRatios;  // text gamma correction (fragment stage)
    vec2 contrast;     // text enhanced contrast (fragment stage)
} pc;

layout(location = 0) out vec2 vUV;
layout(location = 1) out vec4 vColor;
layout(location = 2) flat out vec4 vShape;
layout(location = 3) out vec2 vLocal;   // interpolated pos relative to rect origin
layout(location = 4) flat out vec2 vRectSize;

void main() {
    vUV = aUV;
    vColor = aColor;
    vShape = aShape;
    vLocal = aPos - aRectXY;
    vRectSize = aRectSize;

    // Textured (image) quads may rotate around a pivot inside the rect.
    vec2 corner = aPos;
    if (aShape2.x != 0.0) {
        vec2 pivot = aRectXY + aRectSize * vec2(aShape2.y, aShape2.z);
        float c = cos(aShape2.x);
        float s = sin(aShape2.x);
        vec2 d = corner - pivot;
        corner = vec2(c * d.x - s * d.y, s * d.x + c * d.y) + pivot;
    }

    vec2 px = corner * pc.scale;             // physical pixels
    vec2 ndc = px / pc.fbSize * 2.0 - 1.0;
    // Vulkan's NDC y is framebuffer-down (y+1 maps to the viewport BOTTOM),
    // matching the canvas's top-left origin — no flip is needed.
    gl_Position = vec4(ndc, 0.0, 1.0);
}
