#version 450

layout(push_constant) uniform PushConstants {
    mat4 transform;
    vec4 cameraTime;
} pushData;

layout(location=0) in vec3 albedo;
layout(location=1) in vec3 worldPosition;
layout(location=2) in vec3 worldNormal;
layout(location=3) in vec3 material;
layout(location=0) out vec4 outColor;

const float PI = 3.14159265359;
const vec3 SUN_DIRECTION = normalize(vec3(-0.40, 0.52, -0.75));

float sceneTime() {
    float encoded = pushData.cameraTime.w;
    return encoded > 50000.0 ? encoded-100000.0 : encoded;
}

bool testGroundEffectsEnabled() {
    return pushData.cameraTime.w > 50000.0;
}

float hash31(vec3 p) {
    p = fract(p * 0.1031);
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}

float noise3(vec3 p) {
    vec3 i = floor(p);
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash31(i);
    float b = hash31(i + vec3(1,0,0));
    float c = hash31(i + vec3(0,1,0));
    float d = hash31(i + vec3(1,1,0));
    float e = hash31(i + vec3(0,0,1));
    float f1 = hash31(i + vec3(1,0,1));
    float g = hash31(i + vec3(0,1,1));
    float h = hash31(i + vec3(1,1,1));
    return mix(
        mix(mix(a,b,f.x),mix(c,d,f.x),f.y),
        mix(mix(e,f1,f.x),mix(g,h,f.x),f.y),
        f.z
    );
}

float hash21(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float noise2(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float cloudFbm(vec2 p) {
    float value = 0.0;
    float amplitude = 0.55;
    value += noise2(p) * amplitude;
    p = p * 2.03 + vec2(17.1, 9.2);
    amplitude *= 0.5;
    value += noise2(p) * amplitude;
    p = p * 2.01 + vec2(7.7, 23.4);
    amplitude *= 0.5;
    value += noise2(p) * amplitude;
    return value / 0.9625;
}

// Cloud coordinates are kilometres in a local planet-centred frame.
// The layer represents low/mid-level cumulus, with a 1.8 km base and
// a 4.4 km top. Two 3D noise scales shape billows and erode their edges.
float volumetricCloudDensity(vec3 planetPositionKm, float time) {
    const float planetRadiusKm = 6371.0;
    float altitudeKm = length(planetPositionKm) - planetRadiusKm;
    float layerHeight = (altitudeKm - 1.8) / 2.6;
    if (layerHeight <= 0.0 || layerHeight >= 1.0) {
        return 0.0;
    }

    // Low/mid-level clouds advect with a steady 24 km/h prevailing wind.
    // The drift is applied in 3D density space, not to a flat screen texture.
    vec3 localPosition = vec3(
        planetPositionKm.x - time * 0.0062,
        altitudeKm,
        planetPositionKm.z + time * 0.0031
    );
    // Two-octave domain shaping keeps broad billows and smaller cloud
    // structure while avoiding six expensive 3D-noise evaluations per sample.
    vec3 p = localPosition * vec3(0.115, 0.42, 0.115);
    vec3 warp = vec3(
        sin(p.z * 0.37 + 1.3),
        sin(p.x * 0.41 + 2.1),
        sin((p.x + p.z) * 0.29 + 0.7)
    ) - 0.5;
    p += warp * 0.95;

    float broad = noise3(p + vec3(11.7, 3.1, 27.4));
    float detail = noise3(p * 2.15 + vec3(4.2, 19.3, 8.6));
    float shapeField = broad * 0.76 + detail * 0.24;

    // Soft cloud boundaries retain broken, rounded billow edges.
    float threshold = mix(0.605, 0.690, layerHeight);
    float cloudShape = smoothstep(threshold - 0.075, threshold + 0.075,
                                  shapeField);
    float edgeErosion = smoothstep(0.28, 0.78, detail);
    cloudShape *= mix(0.78, 1.0, edgeErosion);

    float verticalShape =
        smoothstep(0.0, 0.17, layerHeight) *
        (1.0 - smoothstep(0.72, 1.0, layerHeight));

    return cloudShape * verticalShape * 1.15;
}

// Intersect the view ray with a curved atmospheric shell and integrate
// density front-to-back. The planet radius keeps the cloud deck at a
// consistent real-world altitude and naturally hides it below the horizon.
vec3 renderVolumetricClouds(
    vec3 direction, vec3 backgroundSky, float time
) {
    const float planetRadiusKm = 6371.0;
    const float cloudBaseKm = 1.8;
    const float cloudTopKm = 4.4;
    // Start the cloud ray at the actual camera position in the curved
    // planet frame. This keeps the cloud deck visible and correctly parallaxed
    // as the player flies around the 124 km island.
    vec3 rayOrigin = vec3(
        pushData.cameraTime.x * 0.001,
        planetRadiusKm + pushData.cameraTime.y * 0.001,
        pushData.cameraTime.z * 0.001
    );
    const float innerRadius = planetRadiusKm + cloudBaseKm;
    float cameraRadius = length(rayOrigin);

    // From below the cloud deck, downward-facing sky pixels cannot intersect
    // the near cloud layer: they hit the planet first. Reject them before
    // sphere intersections, square roots, and the density march.
    if (cameraRadius < innerRadius && direction.y <= 0.0) {
        return backgroundSky;
    }

    float originProjection = dot(rayOrigin, direction);
    float outerRadius = planetRadiusKm + cloudTopKm;
    float outerC = dot(rayOrigin, rayOrigin) - outerRadius * outerRadius;
    float outerDiscriminant =
        originProjection * originProjection - outerC;

    if (outerDiscriminant <= 0.0) {
        return backgroundSky;
    }

    float outerRoot = sqrt(outerDiscriminant);
    float outerNear = -originProjection - outerRoot;
    float outerFar = -originProjection + outerRoot;

    float innerC = dot(rayOrigin, rayOrigin) - innerRadius * innerRadius;
    float innerDiscriminant =
        originProjection * originProjection - innerC;

    // The camera normally starts below the cloud base, inside the inner
    // sphere. In that case march from the camera, not from the far-side exit
    // of the inner sphere; the previous choice skipped overhead clouds.
    float innerNear = innerDiscriminant >= 0.0
        ? -originProjection - sqrt(innerDiscriminant)
        : -1.0;
    float innerFar = innerDiscriminant >= 0.0
        ? -originProjection + sqrt(innerDiscriminant)
        : -1.0;
    bool cameraInsideCloudShell = cameraRadius < innerRadius;
    float marchStart = max(0.0, outerNear);
    float marchEnd = outerFar;

    if (cameraInsideCloudShell) {
        // From below the cloud base, upward rays enter at the camera and
        // travel to the outer shell. Downward rays hit the planet first.
        marchStart = 0.0;
    } else if (innerDiscriminant >= 0.0) {
        // From orbit, integrate the NEAR cloud shell, not the far-side exit.
        // If the camera is inside the cloud layer, begin at the camera.
        if (innerNear > 0.0) {
            marchStart = max(0.0, outerNear);
            marchEnd = innerNear;
        } else if (innerFar > 0.0) {
            marchStart = 0.0;
            marchEnd = innerFar;
        }
    }

    if (marchEnd <= marchStart || marchEnd <= 0.0) {
        return backgroundSky;
    }

    // A compact mobile march: the two-octave density field needs fewer
    // samples than the previous six-noise version. Shallow rays still get
    // more samples than overhead rays, with a strict upper bound.
    int marchSteps = int(clamp(
        ceil((marchEnd - marchStart) / 2.1), 8.0, 14.0
    ));
    float stepLength = (marchEnd - marchStart) / float(marchSteps);
    float transmittance = 1.0;
    vec3 scatteredLight = vec3(0.0);
    float sunForward = pow(
        max(dot(direction, SUN_DIRECTION), 0.0), 7.0
    );

    for (int step = 0; step < marchSteps; ++step) {
        float distanceAlongRay =
            marchStart + (float(step) + 0.5) * stepLength;
        vec3 samplePosition =
            rayOrigin + direction * distanceAlongRay;

        float density = volumetricCloudDensity(samplePosition, time);
        if (density > 0.001) {
            float sampleAlpha =
                1.0 - exp(-density * stepLength * 0.42);

            float altitudeKm =
                length(samplePosition) - planetRadiusKm;
            float cloudHeight = clamp(
                (altitudeKm - cloudBaseKm) /
                (cloudTopKm - cloudBaseKm), 0.0, 1.0
            );

            // Top-lit silver-white edges, blue-grey shadowed bases,
            // warm forward scattering towards the Sun and soft powdering.
            float lighting = clamp(
                0.48 + cloudHeight * 0.34 + sunForward * 0.20,
                0.0, 1.0
            );
            vec3 cloudColour = mix(
                vec3(0.27, 0.34, 0.44),
                vec3(0.94, 0.96, 0.98),
                lighting
            );
            cloudColour += vec3(1.0, 0.69, 0.43) *
                           sunForward * 0.055;
            float powder = 1.0 - exp(-density * 1.8);
            cloudColour *= 0.88 + 0.12 * powder;

            scatteredLight +=
                transmittance * sampleAlpha * cloudColour;
            transmittance *= 1.0 - sampleAlpha;

            if (transmittance < 0.025) {
                break;
            }
        }
    }

    return backgroundSky * transmittance + scatteredLight;
}

vec3 fresnelSchlick(float c, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - c, 0.0, 1.0), 5.0);
}

float distributionGGX(vec3 N, vec3 H, float r) {
    float a = r*r;
    float a2 = a*a;
    float n = max(dot(N,H),0.0);
    float n2 = n*n;
    float d = n2*(a2-1.0)+1.0;
    return a2/max(PI*d*d,0.0001);
}

float geometrySchlickGGX(float n, float r) {
    float k = (r+1.0);
    k = k*k/8.0;
    return n/max(n*(1.0-k)+k,0.0001);
}

float geometrySmith(vec3 N, vec3 V, vec3 L, float r) {
    return geometrySchlickGGX(max(dot(N,V),0.0),r) *
           geometrySchlickGGX(max(dot(N,L),0.0),r);
}

// Integrate participating media between the camera and the shaded surface.
// Density falls with altitude and is modulated by low-frequency 3D noise,
// producing depth-dependent fog banks rather than a distance-only colour lerp.
vec3 integrateVolumetricFog(vec3 surfaceColour, vec3 rayOrigin, vec3 rayEnd) {
    vec3 rayVector = rayEnd - rayOrigin;
    float rayLength = length(rayVector);
    if (rayLength < 0.5) return surfaceColour;

    vec3 rayDirection = rayVector / rayLength;
    // Four analytic integration samples replace twelve noise-heavy samples.
    // The altitude profile retains depth fog while a cheap animated wave
    // provides broad weather variation without eight-corner 3D noise.
    const int FOG_STEPS = 4;
    float stepLength = rayLength / float(FOG_STEPS);
    float transmittance = 1.0;
    vec3 inScattering = vec3(0.0);
    float sunPhase = pow(max(dot(rayDirection, SUN_DIRECTION), 0.0), 10.0);
    vec3 fogColour = vec3(0.57, 0.69, 0.79) +
                     vec3(1.0, 0.58, 0.34) * sunPhase * 0.20;

    for (int i = 0; i < FOG_STEPS; ++i) {
        float t = (float(i) + 0.5) / float(FOG_STEPS);
        vec3 samplePosition = rayOrigin + rayVector * t;
        float altitude = max(samplePosition.y, 0.0);
        float verticalFalloff = exp(-altitude / 1550.0);
        float weatherWave = 0.5 + 0.25 *
            sin(samplePosition.x * 0.00031 + sceneTime() * 0.018) +
            0.25 * sin(samplePosition.z * 0.00027 - sceneTime() * 0.013);
        float density = 0.000075 * verticalFalloff *
                        (0.82 + 0.36 * weatherWave);
        float stepTransmittance = exp(-density * stepLength);
        float stepScattering = transmittance * (1.0 - stepTransmittance);
        inScattering += fogColour * stepScattering;
        transmittance *= stepTransmittance;
        if (transmittance < 0.015) break;
    }

    return surfaceColour * transmittance + inScattering;
}

vec3 aces(vec3 c) {
    return clamp((c*(2.51*c+0.03))/(c*(2.43*c+0.59)+0.14),0.0,1.0);
}

float rayleighPhase(float cosineAngle) {
    return 0.75 * (1.0 + cosineAngle*cosineAngle);
}

float miePhase(float cosineAngle) {
    const float g = 0.78;
    float g2 = g*g;
    float denominator = pow(max(1.0 + g2 - 2.0*g*cosineAngle, 0.025), 1.5);
    return (1.0-g2) / (4.0*PI*denominator);
}

vec3 atmosphericSky(vec3 direction) {
    float elevation = clamp(direction.y, 0.0, 1.0);
    float cosineSun = clamp(dot(direction, SUN_DIRECTION), -1.0, 1.0);
    float angularSun = acos(cosineSun);

    // Direction-based skybox atmosphere: a deep Rayleigh-blue zenith,
    // a pale horizon and a subtle ozone band near the horizon.
    float horizonAmount = pow(1.0-elevation, 3.65);
    vec3 zenith = vec3(0.035, 0.105, 0.285);
    vec3 horizon = vec3(0.57, 0.69, 0.79);
    vec3 sky = mix(zenith, horizon, horizonAmount);
    float ozoneBand = exp(-pow((elevation-0.19)/0.115, 2.0));
    sky += vec3(0.035, 0.055, 0.095) * ozoneBand;

    // Approximate atmospheric optical depth: blue wavelengths scatter more
    // strongly, while the long path through the horizon warms the sky.
    float airMass = 1.0 / max(elevation + 0.12, 0.12);
    vec3 betaRayleigh = vec3(0.18, 0.075, 0.028);
    vec3 transmittance = exp(-betaRayleigh * min(airMass, 8.0));
    float phaseR = rayleighPhase(cosineSun);
    float phaseM = miePhase(cosineSun);
    vec3 inScattering =
        vec3(0.16, 0.34, 0.72) * phaseR * 0.24 +
        vec3(1.0, 0.61, 0.34) * phaseM * 0.18;
    sky = sky * (0.72 + 0.28*transmittance) + inScattering;

    // Warm low-angle light creates a natural horizon glow around the sun.
    float solarHaze = exp(-angularSun * 5.2) * (0.10 + 0.22*horizonAmount);
    sky += vec3(1.0, 0.53, 0.25) * solarHaze;

    // Volumetric cumulus are ray-marched through a curved cloud shell
    // at real-world low/mid cloud altitudes instead of painted on the dome.

    // Astronomical solar scale. The local world is measured in metres,
    // while these constants preserve the real Sun/Earth system in kilometres.
    const float SOLAR_RADIUS_KM = 696340.0;
    const float EARTH_ORBIT_DISTANCE_KM = 149597870.7;
    const float solarAngularRadius =
        atan(SOLAR_RADIUS_KM, EARTH_ORBIT_DISTANCE_KM);
    const float solarEdgeSoftness = 0.000035;
    float solarDisc = smoothstep(
        cos(solarAngularRadius + solarEdgeSoftness),
        cos(max(solarAngularRadius - solarEdgeSoftness, 0.0)),
        cosineSun
    );
    float solarRadius = clamp(angularSun / solarAngularRadius, 0.0, 1.0);

    // The photosphere is intentionally not painted with procedural texture:
    // this is a distant, unresolved stellar disc. Limb darkening gives its
    // edge a restrained falloff; the disc is nearly neutral white in space.
    float limbDarkening = 0.72 + 0.28 *
        pow(max(1.0 - solarRadius * solarRadius, 0.0), 0.45);
    vec3 solarRadiance = vec3(1.0, 0.965, 0.89) * (4.0 * limbDarkening);

    // Qorvexa is a surface-scale open-world game, not an orbital simulator.
    // The global planet, star field and space transition are removed.
    float atmosphericGlow = exp(-angularSun * 18.0);

    // A restrained atmospheric aureole around the distant physical Sun.
    sky += vec3(1.0, 0.72, 0.43) * atmosphericGlow * 0.075;
    sky += solarRadiance * solarDisc;

    // The local volumetric cloud layer remains part of the surface-world sky.
    // Cloud coverage and density are controlled inside the cloud renderer.
    sky = renderVolumetricClouds(direction, sky, sceneTime());

    return sky;
}

void main() {
    float rough = clamp(material.x,0.045,1.0);
    float metal = clamp(material.y,0.0,1.0);

    if (material.z > 0.5) {
        // The sky dome uses blue values above 0.82; the sun and HUD retain
        // their original emissive vertex colors.
        bool isSky = albedo.b > 0.82 && albedo.r < 0.80;
        if (isSky) {
            vec3 skyDirection = normalize(worldPosition);
            outColor = vec4(aces(atmosphericSky(skyDirection)),1.0);
        } else if (material.y > 3.0) {
            // Hot, short-lived decorative embers.
            float flicker = 1.25 + 0.75*sin(sceneTime()*17.0+worldPosition.y*8.0);
            outColor = vec4(aces(albedo*flicker*2.2),1.0);
        } else if (material.y > 2.8) {
            // Semi-transparent ground dust: broad, low-frequency rolling
            // structure with warm light near the ground plane.
            float t=sceneTime();
            float n=noise3(worldPosition*0.34+vec3(t*0.08,0.0,-t*0.05));
            float loopTime=mod(max(t,0.0),10.0);
            float fade=smoothstep(0.0,0.45,loopTime)*
                       (1.0-smoothstep(8.7,10.0,loopTime));
            float density=clamp(0.24+n*0.30,0.08,0.58);
            vec3 dust=mix(vec3(0.17,0.12,0.085),vec3(0.47,0.34,0.22),n);
            outColor=vec4(aces(dust*1.15),density*fade);
        } else if (material.y > 2.5) {
            // Semi-transparent rising smoke billows with animated turbulence.
            // Noise and rim light create a volumetric impression without a
            // physically calibrated gas or combustion simulation.
            float t = sceneTime();
            float n0 = noise3(worldPosition*0.48+vec3(0.0,t*0.075,0.0));
            float n1 = noise3(worldPosition*1.35+vec3(t*0.11,0.0,-t*0.06));
            float density = clamp(0.48+n0*0.38+n1*0.20,0.10,0.92);
            float loopTime=mod(max(t,0.0),10.0);
            float life=smoothstep(0.0,0.35,loopTime)*
                       (1.0-smoothstep(8.8,10.0,loopTime));
            vec3 viewDir = normalize(pushData.cameraTime.xyz-worldPosition);
            float rim = pow(1.0-max(dot(normalize(worldNormal),viewDir),0.0),2.0);
            vec3 smokeBase = mix(vec3(0.055,0.061,0.070),
                                 vec3(0.31,0.30,0.28),density);
            smokeBase += vec3(0.10,0.085,0.065)*rim;
            float lightVariation = 0.78+0.22*max(normalize(worldNormal).y,0.0);
            outColor = vec4(aces(smokeBase*lightVariation),
                            clamp((0.20+density*0.34)*life,0.0,0.58));
        } else if (material.y > 1.3 && material.y < 1.5) {
            // Warm refractive-looking air shimmer. This is a stylized
            // translucent heat layer, not screen-space scene refraction.
            float t=sceneTime();
            float n=noise3(worldPosition*3.1+vec3(t*0.7,-t*1.2,t*0.4));
            float ripple=0.5+0.5*sin(t*12.0+worldPosition.y*5.0+n*4.0);
            float loopTime=mod(max(t,0.0),10.0);
            float fade=1.0-smoothstep(8.5,10.0,loopTime);
            vec3 haze=mix(vec3(1.0,0.18,0.025),vec3(1.0,0.72,0.31),ripple);
            outColor=vec4(aces(haze*(0.18+n*0.10)),0.055*fade);
        } else if (material.y > 1.5) {
            // Flickering orange-white core and turbulent outer flame shading.
            float t = sceneTime();
            float loopTime=mod(max(t,0.0),10.0);
            float life=smoothstep(0.0,0.35,loopTime)*
                       (1.0-smoothstep(8.8,10.0,loopTime));
            float n = noise3(worldPosition*2.8+vec3(0.0,-t*1.7,t*0.55));
            float pulse = 1.0+0.20*sin(t*9.0+worldPosition.y*2.8);
            float heat = clamp(0.70+n*0.48+pulse*0.22,0.35,1.65);
            vec3 flame = mix(vec3(1.0,0.12,0.012),
                             vec3(1.0,0.88,0.30),
                             clamp(0.35+n*0.65,0.0,1.0));
            outColor = vec4(aces(flame*heat*1.9),life);
        } else if (material.y > 0.5) {
            // Traffic signals use opposing 18-second phases: green for 8 s,
            // amber for 2 s, then red for 8 s. The second direction is offset
            // by 10 seconds so crossing approaches do not show green together.
            float phaseOffset = material.y > 0.9 ? 10.0 : 0.0;
            float signalPhase = mod(sceneTime() + phaseOffset, 18.0);
            bool redAspect = albedo.r > 0.7 && albedo.g < 0.25;
            bool greenAspect = albedo.g > 0.5 && albedo.r < 0.25;
            bool activeAspect = redAspect ? signalPhase >= 10.0 :
                (greenAspect ? signalPhase < 8.0 :
                               (signalPhase >= 8.0 && signalPhase < 10.0));
            float lampIntensity = activeAspect ? 2.8 : 0.075;
            outColor = vec4(aces(albedo * lampIntensity),1.0);
        } else {
            outColor = vec4(aces(albedo*1.18),1.0);
        }
        return;
    }

    vec3 N = normalize(worldNormal);
    vec3 V = normalize(pushData.cameraTime.xyz-worldPosition);
    vec3 L = SUN_DIRECTION;
    vec3 H = normalize(V+L);

    // One medium-scale octave preserves subtle material breakup while
    // avoiding a second eight-corner 3D noise evaluation per surface pixel.
    float detail = noise3(worldPosition * 2.4);
    vec3 base = max(
        albedo*(1.0+(detail-0.5)*(rough>0.5?0.075:0.018)),
        vec3(0.0)
    );

    vec3 F0 = mix(vec3(0.04),base,metal);
    vec3 F = fresnelSchlick(max(dot(H,V),0.0),F0);
    float D = distributionGGX(N,H,rough);
    float G = geometrySmith(N,V,L,rough);
    vec3 spec = (D*G*F) /
        max(4.0*max(dot(N,V),0.0)*max(dot(N,L),0.0),0.0001);
    vec3 kd = (vec3(1.0)-F)*(1.0-metal);
    // Directional sunlight uses a stable, exposure-normalized solar irradiance.
    // SUN_DIRECTION is the apparent direction from the local planet surface;
    // the real 1 AU distance is represented by the solar angular diameter.
    const vec3 solarIrradiance = vec3(4.0, 3.86, 3.58);
    vec3 direct = (kd*base/PI+spec) *
        solarIrradiance * max(dot(N,L),0.0);

    float skyFill = mix(0.22,0.42,clamp(N.y*0.5+0.5,0.0,1.0));
    vec3 ambient = base*vec3(0.22,0.34,0.48)*skyFill;

    vec3 surfaceColour = direct + ambient;
    // A short-lived local orange light illuminates nearby test-ground
    // geometry. It is gated by the test-ground time marker and never appears
    // in the normal open world.
    if(testGroundEffectsEnabled()) {
        float loopTime=mod(max(sceneTime(),0.0),10.0);
        float lightFade=1.0-smoothstep(8.4,10.0,loopTime);
        float lightPulse=0.76+0.24*sin(loopTime*2.8);
        vec3 lightVector=worldPosition-vec3(0.0,5.0,-35.0);
        float lightDistance=length(lightVector);
        float attenuation=exp(-(lightDistance*lightDistance)/(2.0*18.0*18.0));
        surfaceColour += vec3(3.8,1.30,0.30)*attenuation*lightPulse*lightFade;
    }
    vec3 foggedColour = integrateVolumetricFog(
        surfaceColour, pushData.cameraTime.xyz, worldPosition);
    outColor = vec4(aces(foggedColour),1.0);
}
