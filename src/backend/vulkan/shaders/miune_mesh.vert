// Miune Vulkan backend — vertex shader for meshes.
//
// A mesh stays in GPU memory as bare positions; the transform and the color of
// each draw come as push constants. The fragment shader is the one all other
// primitives use, with the "solid" flag: edges are antialiased by multisampling.
#version 450

layout(location = 0) in vec2 aPos;   // in the mesh's own coordinates

layout(push_constant) uniform Push {
    vec2 scale;        // DIP -> physical pixels
    vec2 fbSize;       // framebuffer size, physical pixels
    vec4 gammaRatios;  // (fragment stage)
    vec2 contrast;     // (fragment stage)
    vec4 matrix;       // a, b, c, d of the transform to the canvas (DIP)
    vec2 move;         // tx, ty
    vec4 color;
} pc;

layout(location = 0) out vec2 vUV;
layout(location = 1) out vec4 vColor;
layout(location = 2) flat out vec4 vShape;
layout(location = 3) out vec2 vLocal;
layout(location = 4) flat out vec2 vRectSize;

void main() {
    vUV = vec2(0.0);
    vColor = pc.color;
    vShape = vec4(0.0, 0.0, 8.0, 0.0);   // kShapeFlagSolid
    vLocal = vec2(0.0);
    vRectSize = vec2(0.0);
    vec2 dip = pc.matrix.xy * aPos.x + pc.matrix.zw * aPos.y + pc.move;
    gl_Position = vec4(dip * pc.scale / pc.fbSize * 2.0 - 1.0, 0.0, 1.0);
}
