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
    } else if (inWind.x < -4.5) {
        // Heat-haze shell: tiny, fast, irregular deformations suggest shimmer.
        const vec3 center = vec3(0.0,5.0,-35.0);
        vec3 local = inPosition-center;
        float shimmer = sin(time*13.0+inPosition.y*3.7+inWind.y*6.2831)*0.018 +
                        sin(time*8.1+inPosition.x*4.9)*0.012;
        animatedPosition = center + local*(1.0+shimmer);
    } else if (inWind.x < -3.5) {
        // Ground dust rolls outward, lifts slightly, and returns to its
        // starting shape at the end of each ten-second visual cycle.
        const vec3 center = vec3(0.0,5.0,-35.0);
        float loopTime = mod(max(time,0.0),10.0);
        float phase = inWind.y*6.2831853;
        vec3 local = inPosition-center;
        float expansion = 0.82 + 0.12*loopTime;
        local.xz *= expansion;
        local.x += sin(time*1.1+phase)*0.24;
        local.z += cos(time*0.9+phase)*0.24;
        local.y *= 1.0 + 0.025*sin(time*2.0+phase);
        local.y += 0.10*sin(time*1.4+phase);
        animatedPosition = center+local;
    } else if (inWind.x < -2.5) {
        // Decorative ember drift: buoyant-looking rise and gentle sideways
        // wandering, with a ten-second reset for the test-ground loop.
        float phase = inWind.y * 6.2831853;
        float age = mod(max(time,0.0)*0.72 + inWind.y*5.0,7.0);
        animatedPosition.y += age*0.72;
        animatedPosition.x += sin(time*2.1+phase)*0.34*age;
        animatedPosition.z += cos(time*1.7+phase*1.3)*0.27*age;
    } else if (inWind.x < -1.5) {
        // Art-directed rising smoke billows with soft turbulent displacement.
        float loopTime = mod(max(time,0.0),10.0);
        float growthStage = floor(loopTime/2.0);
        float phase = inWind.y*6.2831853;
        float age = loopTime;
        float lifeIn = smoothstep(0.0,0.35,loopTime);
        float lifeOut = 1.0-smoothstep(8.8,10.0,loopTime);
        float widening = 1.0 + growthStage*0.105;
        vec3 local = inPosition - vec3(0.0,5.0,-35.0);
        local.xz *= widening;
        float turbulence =
            sin(time*1.25 + inPosition.y*0.73 + phase)*0.24 +
            sin(time*0.71 + inPosition.x*1.17 - phase)*0.16;
        local.x += turbulence + sin(time*0.38+phase)*0.22;
        local.z += cos(time*0.43+phase)*0.20;
        local.y += age*(0.12+0.035*inWind.y)*lifeIn*lifeOut;
        animatedPosition = vec3(0.0,5.0,-35.0)+local;
        animatedPosition += normalize(inNormal)*turbulence*0.16;
    } else if (inWind.x < -0.5) {
        // Fire envelope expands in five visible two-second stages and then
        // loops. Surface flicker is visual noise, not a physical blast model.
        const vec3 explosionCenter = vec3(0.0, 5.0, -35.0);
        float loopTime = mod(max(time, 0.0), 10.0);
        float growthStage = floor(loopTime / 2.0);
        float stageProgress = fract(loopTime / 2.0);
        float stagedGrowth = 1.0 + growthStage*0.56 + stageProgress*0.18;
        // Five two-second growth beats, followed by a smooth return to the
        // initial envelope during the final 1.2 seconds of the loop.
        float reset = 1.0-smoothstep(8.8,10.0,loopTime);
        float growth = mix(1.0,stagedGrowth,reset);
        vec3 local = inPosition-explosionCenter;
        float flicker = 1.0 +
            0.075*sin(time*8.0+inPosition.y*3.1+inPosition.x*2.7) +
            0.045*sin(time*13.0+inPosition.z*4.3);
        animatedPosition = explosionCenter + local*growth*flicker;
        animatedPosition.y += 0.12*sin(time*6.0+inPosition.x*2.0);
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
