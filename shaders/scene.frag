#version 450
layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec3 vWorldPos;
layout(location = 2) in vec2 vTexCoord;
layout(location = 0) out vec4 outColor;

layout(push_constant) uniform PushConstant {
    mat4 model;
    vec4 collisionTint;
    vec4 baseColor;
} PC;

layout(binding = 0) uniform SceneUniforms {
    mat4 view;
    mat4 proj;
    vec3 cameraPos;
    float time;
} U;

void main(){
    vec3 N = normalize(vNormal);
    vec3 V = normalize(U.cameraPos - vWorldPos);
    vec3 L = normalize(vec3(1.0,2.0,1.5));
    vec3 H = normalize(L + V);

    // A traveling color wave gives each cube's shared material a visible pulse.
    float flow = 0.5 + 0.5 * sin(U.time * 2.5 - vWorldPos.y * 2.0);
    vec3 waveColor = mix(vec3(0.06, 0.18, 0.8), vec3(0.08, 0.95, 0.65), flow);
    vec3 base = mix(waveColor, PC.collisionTint.rgb, PC.collisionTint.a) * PC.baseColor.rgb;
    float diff = max(dot(N,L), 0.0);
    float spec = pow(max(dot(N,H), 0.0), 48.0);

    float pulse = 0.65 + 0.35 * sin(U.time * 2.5);
    vec3 litColor = base * (0.2 + 0.8 * diff) * pulse + 0.35 * spec;
    outColor = vec4(litColor, PC.baseColor.a);
}
