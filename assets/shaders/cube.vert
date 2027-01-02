#version 450
layout(push_constant) uniform PushConstants {
    mat4 transform;
    vec4 cameraTime;
} pushData;

struct Puff { vec4 posRadius; vec4 params; }; // params: heat, density, kind, seed
layout(std430, set=0, binding=0) readonly buffer Explosion {
    vec4 info; // puff count, loop time
    Puff puffs[64];
    vec4 debris[140];
} sim;

layout(std430, set=0, binding=1) readonly buffer Cars { mat4 part[32]; } cars;
layout(location=4) out vec3 localPosition;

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
        inMaterial.z > 0.5 && inMaterial.y < 0.1 &&
        inColor.b > 0.82 && inColor.r < 0.80;

    vec3 animatedPosition = inPosition;

    if (isSkyVertex) {
        animatedPosition += pushData.cameraTime.xyz;
    } else if (inWind.x < -7.5) {
        // Car parts are placed by their own simulated matrix.
        animatedPosition = (cars.part[int(inWind.y + 0.5)]*vec4(inPosition,1.0)).xyz;
    } else if (inWind.x < -6.5) {
        // HUD vertices are not animated.
    } else if (inWind.x < -3.5) {
        // Ground decal and flash quad stay put.
    } else if (inWind.x < -2.5) {
        animatedPosition = inPosition + sim.debris[int(inWind.y + 0.5)].xyz;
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
    // Screen flash: the quad is already in clip space.
    if (inWind.x < -5.5 && inWind.x > -6.5) gl_Position = vec4(inPosition.xy, 1.0, 1.0);
    // HUD sits on the near plane (reversed depth: near = 1).
    if (inWind.x < -6.5 && inWind.x > -7.5) gl_Position.z = gl_Position.w;
    // The camera-following sky dome is background-only. Pin it to the far
    // depth plane so it cannot write a nearer depth value and hide city
    // buildings or world chunks that are farther than the dome radius.
    if (isSkyVertex) {
        gl_Position.z = gl_Position.w * 0.0000001;
    }
    albedo = inColor * inInstanceColor.rgb;
    worldPosition = isSkyVertex ? inPosition : instancePosition.xyz;
    worldNormal = normalize(mat3(instanceTransform) * inNormal);
    material = inMaterial;
    localPosition = inPosition;
    if (inWind.x < -7.5) {
        int slot = int(inWind.y + 0.5);
        worldNormal = mat3(cars.part[slot])*inNormal;
        // Brake lamps: the car's state slot carries the pedal.
        if (inMaterial.z > -6.5 && inMaterial.z < -5.5)
            material.x = cars.part[(slot/8)*8+7][0][0];
    }
    if (inWind.x < -2.5 && inWind.x > -3.5) albedo = vec3(sim.debris[int(inWind.y + 0.5)].w);
}
