#version 450
layout(push_constant) uniform PushConstants { mat4 transform; } pushData;
layout(location=0) in vec3 inPosition;
layout(location=1) in vec3 inColor;
layout(location=2) in vec3 inNormal;
layout(location=3) in vec3 inMaterial;
layout(location=0) out vec3 albedo;
layout(location=1) out vec3 worldPosition;
layout(location=2) out vec3 worldNormal;
layout(location=3) out vec3 material;
void main() {
    gl_Position=pushData.transform*vec4(inPosition,1.0);
    albedo=inColor;
    worldPosition=inPosition;
    worldNormal=normalize(inNormal);
    material=inMaterial;
}
