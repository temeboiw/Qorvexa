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
layout(location=5) in vec4 inInstance0;
layout(location=6) in vec4 inInstance1;
layout(location=7) in vec4 inInstance2;
layout(location=8) in vec4 inInstance3;
layout(location=9) in vec4 inInstanceColor;

layout(location=0) out vec3 albedo;
layout(location=1) out vec3 worldPosition;
layout(location=2) out vec3 worldNormal;
layout(location=3) out vec3 material;

float smoothNoise(float x) {
    return sin(x) * 0.72 + sin(x * 0.47 + 1.7) * 0.28;
}

void main() {
    float time = pushData.cameraTime.w;
    bool isSkyVertex =
        inMaterial.z > 0.5 && inColor.b > 0.82 && inColor.r < 0.80;

    vec3 animatedPosition = inPosition;

    if (isSkyVertex) {
        animatedPosition += pushData.cameraTime.xyz;
    } else if (inWind.x < -3.5) {
        // Ground decal stays put.
    } else if (inWind.x < -2.5) {
        // Embers burst outward, fall under gravity and settle on the ground.
        float t = mod(time > 50000.0 ? time-100000.0 : time, 10.0);
        float h1 = fract(inWind.y*17.31), h2 = fract(inWind.y*41.77);
        float angle = inWind.y*613.0;
        float speed = 3.0 + 9.0*h1;
        float age = max(t - h2*0.35, 0.0);
        float travel = speed*(1.0-exp(-age*0.9))/0.9;
        animatedPosition.xz += vec2(cos(angle),sin(angle))*travel;
        animatedPosition.y = max(
            inPosition.y + (5.0+11.0*h2)*age - 4.9*age*age, 0.12+(inPosition.y-2.0));
        // Burnt-out embers collapse to nothing.
        if (age > 1.5+3.0*h1) animatedPosition = vec3(0.0,-100.0,-35.0);
    } else if (inWind.x < -0.5) {
        // Volume bounds stay put; all motion happens in the fragment shader.
    } else if (inWind.x > 0.001) {
        float height = clamp(inWind.x, 0.0, 1.25);
        float treePhase = inWind.y;
        float isLeaf = inWind.z;
        float leafletPhase = inWind.w;

        // A slowly changing gust envelope, layered with faster turbulent
        // fluctuations. Delayed samples approximate elastic response rather
        // than making every part of the tree follow the wind in lockstep.
        float gustEnvelope = 0.5 + 0.5 *
            smoothNoise(time * 0.48 + treePhase);
        float broadWind = smoothNoise(time * 0.72 + treePhase * 1.31);
        float delayedWind = smoothNoise(time * 0.72 + treePhase * 1.31 - 0.92);
        float fastWind = smoothNoise(time * 1.83 + treePhase * 2.7);
        float microWind = smoothNoise(time * 4.7 + leafletPhase * 6.2831);

        vec2 windDirection = normalize(vec2(0.83, 0.56));
        vec2 crossWind = vec2(-windDirection.y, windDirection.x);

        // Trunk: the base remains almost fixed while bending increases
        // smoothly towards the crown, like a flexible tapered cantilever.
        float trunkWeight = pow(clamp(height, 0.0, 1.0), 2.15);
        float trunkResponse =
            (broadWind * 0.66 + delayedWind * 0.34) *
            (0.12 + gustEnvelope * 0.12);
        vec2 trunkOffset = windDirection *
            (trunkWeight * trunkResponse);

        // Fronds inherit the crown movement, then flex more strongly along
        // their length. Their slower response prevents a rigid fan-like sway.
        float frondWeight = isLeaf * pow(height, 1.15);
        float frondResponse =
            broadWind * 0.105 + delayedWind * 0.075 + fastWind * 0.025;
        vec2 frondOffset = windDirection *
            (frondWeight * frondResponse);

        // Individual leaflets flutter around the parent frond axis. The
        // phase is shared by the three vertices of a blade, so triangles
        // stay coherent instead of tearing apart.
        float leafletFlex = isLeaf *
            (0.012 * fastWind + 0.018 * microWind) *
            (0.25 + 0.75 * height);
        vec2 leafletOffset = crossWind * leafletFlex;

        animatedPosition.xz += trunkOffset + frondOffset + leafletOffset;
        animatedPosition.y +=
            isLeaf * height *
            (0.018 * fastWind + 0.025 * microWind);

        // Tiny secondary motion gives the canopy a soft, layered response
        // without rotating individual leaves around arbitrary pivots.
        float secondary = isLeaf *
            sin(time * 2.25 + leafletPhase * 6.2831 + treePhase) *
            0.009 * height;
        animatedPosition.xz += crossWind * secondary;
    }

    mat4 instanceTransform = mat4(inInstance0,inInstance1,inInstance2,inInstance3);
    vec4 instancePosition = instanceTransform * vec4(animatedPosition,1.0);
    gl_Position = pushData.transform * instancePosition;
    // The camera-following sky dome is background-only. Pin it to the far
    // depth plane so it cannot write a nearer depth value and hide city
    // buildings or world chunks that are farther than the dome radius.
    if (isSkyVertex) {
        gl_Position.z = gl_Position.w * 0.99999;
    }
    albedo = inColor * inInstanceColor.rgb;
    worldPosition = isSkyVertex ? inPosition : instancePosition.xyz;
    worldNormal = normalize(mat3(instanceTransform) * inNormal);
    material = inMaterial;
}
