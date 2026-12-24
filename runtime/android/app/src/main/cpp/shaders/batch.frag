#version 450

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec4 vColor;

layout(push_constant) uniform PushConstants {
    vec2 uScreen;
    float uMode;
} pc;

layout(set = 0, binding = 0) uniform sampler2D uTex;

layout(location = 0) out vec4 fragColor;

void main() {
    if (pc.uMode > 0.5) {
        // Signed Distance Field text: smooth anti-aliased edges at any scale via fwidth().
        float dist = texture(uTex, vUv).a;
        float w = max(fwidth(dist) * 0.75, 0.004);
        float alpha = smoothstep(0.5 - w, 0.5 + w, dist);
        fragColor = vec4(vColor.rgb, vColor.a * alpha);
    } else {
        fragColor = texture(uTex, vUv) * vColor;
    }
}
