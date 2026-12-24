#version 450

layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aColor;

layout(push_constant) uniform PushConstants {
    vec2 uScreen;
    float uMode;
} pc;

layout(location = 0) out vec2 vUv;
layout(location = 1) out vec4 vColor;

void main() {
    vec2 ndc = (aPos / pc.uScreen) * 2.0 - 1.0;
    // Vulkan clip-space Y already points downward, matching screen coordinates directly.
    gl_Position = vec4(ndc.x, ndc.y, 0.0, 1.0);
    vUv = aUv;
    vColor = aColor;
}
