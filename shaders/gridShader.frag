#version 450 core

layout(location = 0) in vec3 WorldPos;
layout(location = 0) out vec4 FragColor;

// ── UBO ──
layout(binding = 1) uniform GridParams {
    float gridScale;
    float subdivisions;
    vec4  majorColor;
    vec4  minorColor;
};

float grid_intensity(float coord, float scale, float lineThickness) {
    float scaledCoord  = coord / scale;
    float antiAlias    = fwidth(scaledCoord);
    float frac         = fract(scaledCoord);
    float distanceToLine = min(frac, 1.0 - frac);

    return 1.0 - smoothstep(0.0, antiAlias * lineThickness, distanceToLine);
}

void main() {
    float majorX = grid_intensity(WorldPos.x, gridScale, 1.5);
    float majorZ = grid_intensity(WorldPos.z, gridScale, 1.5);
    float majorGrid = max(majorX, majorZ);

    float minorScale = gridScale / subdivisions;
    float minorX = grid_intensity(WorldPos.x, minorScale, 1.0);
    float minorZ = grid_intensity(WorldPos.z, minorScale, 1.0);
    float minorGrid = max(minorX, minorZ) * (1.0 - majorGrid);

    float distance = length(WorldPos);
    float minorFade = smoothstep(50.0, 100.0, distance);
    minorGrid *= (1.0 - minorFade);

    float totalIntensity = max(majorGrid, minorGrid);
    vec4 lineColor = mix(minorColor, majorColor, majorGrid);
    vec4 transparentBlack = vec4(0.0);
    vec4 finalColor = mix(transparentBlack, lineColor, totalIntensity);

    const float axisWorldThickness = 0.02;

    float axisAA = fwidth(WorldPos.z);
    float axisZ_intensity = 1.0 - smoothstep(0.0, axisWorldThickness + axisAA, abs(WorldPos.z));
    vec4 xAxisColor = vec4(0.5, 0.0, 0.0, 0.2);

    axisAA = fwidth(WorldPos.x);
    float axisX_intensity = 1.0 - smoothstep(0.0, axisWorldThickness + axisAA, abs(WorldPos.x));
    vec4 zAxisColor = vec4(0.0, 0.5, 0.0, 0.2);

    finalColor = mix(finalColor, xAxisColor, axisZ_intensity);
    finalColor = mix(finalColor, zAxisColor, axisX_intensity);

    FragColor = finalColor;

    if (WorldPos.y < -0.1 || WorldPos.y > 0.1) {
        discard;
    }
}
