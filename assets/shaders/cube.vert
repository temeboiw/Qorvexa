#version 450
layout(push_constant) uniform PushConstants {
    mat4 transform;
    vec4 cameraTime;
} pushData;

layout(location=0) in vec3 inPosition;
layout(location=1) in vec3 inColor;
layout(location=2) in vec3 inNormal;
layout(location=3) in vec3 inMaterial;
layout(location=4) in vec4 inWind;

layout(location=0) out vec3 albedo;
layout(location=1) out vec3 worldPosition;
layout(location=2) out vec3 worldNormal;
layout(location=3) out vec3 material;

void main() {
    bool isSkyVertex =
        inMaterial.z > 0.5 && inColor.b > 0.82 && inColor.r < 0.80;

    // Palm vertex positions are updated by the CPU spring-mass simulation.
    // The shader only makes the atmospheric dome camera-relative.
    vec3 animatedPosition = inPosition;
    if (isSkyVertex) {
        animatedPosition += pushData.cameraTime.xyz;
    }

    gl_Position = pushData.transform * vec4(animatedPosition, 1.0);
    albedo = inColor;
    worldPosition = isSkyVertex ? inPosition : animatedPosition;
    worldNormal = normalize(inNormal);
    material = inMaterial;
}
