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
    float time = pushData.cameraTime.w;
    bool isSkyVertex =
        inMaterial.z > 0.5 && inColor.b > 0.82 && inColor.r < 0.80;

    vec3 animatedPosition = inPosition;

    if (isSkyVertex) {
        // Keep the sky dome centred on the camera. Its direction remains
        // local, so the sky has no visible parallax as the player walks.
        animatedPosition += pushData.cameraTime.xyz;
    } else if (inWind.x > 0.001) {
        float heightWeight = inWind.x;
        float treePhase = inWind.y;
        float leafWeight = inWind.z;
        float individualPhase = inWind.w;

        // A slow gust bends the trunk and the whole crown together.
        float broadGust =
            sin(time * 0.72 + treePhase + inPosition.y * 0.19) * 0.66 +
            sin(time * 1.13 + treePhase * 1.7) * 0.34;
        float secondaryGust =
            sin(time * 0.43 + treePhase * 2.3 + inPosition.x * 0.12);

        float bend = heightWeight * heightWeight *
                     (0.24 * broadGust + 0.105 * secondaryGust);

        // Palm fronds flex more than the trunk; each leaflet has its own
        // phase and faster flutter layered on top of the branch movement.
        float frondFlex = leafWeight * heightWeight *
            sin(time * 1.85 + treePhase * 2.1 + inPosition.y * 0.8);
        float leafletFlutter = leafWeight *
            sin(time * 4.1 + individualPhase * 2.7 + treePhase);

        vec2 windDirection = normalize(vec2(0.83, 0.56));
        float lateralMotion =
            bend + frondFlex * 0.105 + leafletFlutter * 0.052;

        animatedPosition.x += windDirection.x * lateralMotion;
        animatedPosition.z += windDirection.y * lateralMotion;

        // Flexible leaflets lift and settle independently instead of moving
        // as a rigid flat sheet.
        animatedPosition.y +=
            leafWeight * heightWeight *
            (frondFlex * 0.045 + leafletFlutter * 0.075);

        // A small cross-wind component gives the crown a natural 3D sway.
        float crossMotion =
            heightWeight * (0.045 * secondaryGust) +
            leafWeight * leafletFlutter * 0.025;
        animatedPosition.x += -windDirection.y * crossMotion;
        animatedPosition.z += windDirection.x * crossMotion;
    }

    gl_Position = pushData.transform * vec4(animatedPosition, 1.0);
    albedo = inColor;
    worldPosition = isSkyVertex ? inPosition : animatedPosition;
    worldNormal = normalize(inNormal);
    material = inMaterial;
}
