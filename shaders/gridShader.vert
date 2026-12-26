#version 450 core

layout(binding = 0) uniform Camera {
    mat4 view;
    mat4 projection;
    vec3 cameraWorldPos;
};

layout(location = 0) out vec3 WorldPos;

void main(){
    const vec3 positions[6] = vec3[6](
        vec3(-1.0, 0.0, -1.0), vec3(1.0, 0.0, -1.0), vec3(1.0, 0.0, 1.0),
        vec3(-1.0, 0.0, -1.0), vec3(1.0, 0.0, 1.0), vec3(-1.0, 0.0, 1.0)
    );
    vec4 worldPosition = vec4(positions[gl_VertexIndex] * 500.0, 1.0);

    worldPosition.x += floor(cameraWorldPos.x);
    worldPosition.z += floor(cameraWorldPos.z);

    gl_Position = projection * view * worldPosition;
    WorldPos = worldPosition.xyz;
}
