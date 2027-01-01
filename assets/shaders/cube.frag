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
    vec3 broadCoordinates = localPosition * vec3(0.22, 0.82, 0.22);
    float billows = noise3(broadCoordinates + vec3(11.7, 3.1, 27.4));
    float erosion = noise3(
        broadCoordinates * 2.15 + vec3(4.2, 19.3, 8.6)
    );

    float cloudShape = smoothstep(
        0.49, 0.69,
        billows + (erosion - 0.5) * 0.22
    );
    float verticalShape =
        smoothstep(0.015, 0.20, layerHeight) *
        (1.0 - smoothstep(0.70, 1.0, layerHeight));

    return cloudShape * verticalShape * 2.35;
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

    float innerRadius = planetRadiusKm + cloudBaseKm;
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
    bool cameraInsideCloudShell = length(rayOrigin) < innerRadius;
    float marchStart = cameraInsideCloudShell
        ? max(0.0, outerNear)
        : (innerFar > 0.0 ? innerFar : max(0.0, outerNear));
    float marchEnd = outerFar;
    if (cameraInsideCloudShell && direction.y > 0.0) {
        marchStart = 0.0;
    }
    // Downward rays intersect the ground before the cloud shell can be seen.
    if (direction.y <= 0.0 && cameraInsideCloudShell) {
        return backgroundSky;
    }

    if (marchEnd <= marchStart || marchEnd <= 0.0) {
        return backgroundSky;
    }

    // Use more samples for shallow rays, whose curved-shell path is longer.
    // Overhead views stay cheaper; horizon clouds retain enough depth samples.
    int marchSteps = int(clamp(
        ceil((marchEnd - marchStart) / 1.3), 8.0, 24.0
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
                1.0 - exp(-density * stepLength * 0.72);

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
    const int FOG_STEPS = 12;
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
        vec3 noisePosition = samplePosition * 0.00115 +
                             vec3(pushData.cameraTime.w * 0.006, 0.0,
                                  -pushData.cameraTime.w * 0.003);
        float weatherNoise = noise3(noisePosition);
        float density = 0.00034 * verticalFalloff *
                        (0.72 + 0.56 * weatherNoise);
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

// Procedural deep-space background. Stars are generated on a spherical
// direction map, so they remain fixed in the sky as the camera rotates.
vec3 deepSpaceSky(vec3 direction) {
    vec3 d = normalize(direction);
    vec2 uv = vec2(atan(d.z, d.x) / (2.0 * PI) + 0.5,
                   asin(clamp(d.y, -1.0, 1.0)) / PI + 0.5);
    vec2 starGrid = uv * vec2(1900.0, 950.0);
    vec2 cell = floor(starGrid);
    vec2 local = fract(starGrid) - 0.5;
    float seed = hash21(cell);
    float starRadius = mix(0.055, 0.19, hash21(cell + 17.3));
    float starDisc = 1.0 - smoothstep(starRadius * 0.45,
                                      starRadius,
                                      length(local));
    float starExists = step(0.9968, seed);
    float brightness = mix(0.35, 2.8, pow(hash21(cell + 41.7), 3.0));
    vec3 starTint = mix(vec3(0.62, 0.73, 1.0),
                        vec3(1.0, 0.86, 0.68),
                        hash21(cell + 83.1));
    vec3 stars = starTint * starDisc * starExists * brightness;

    // A broad, tilted galactic plane with layered dust and nebula structure.
    vec3 galaxyAxis = normalize(vec3(0.34, 0.82, -0.46));
    float galacticLatitude = abs(dot(d, galaxyAxis));
    float band = exp(-galacticLatitude * 10.5);
    float longitude = atan(d.z, d.x);
    float dust = noise2(vec2(longitude * 5.2, galacticLatitude * 34.0));
    float clouds = noise2(vec2(longitude * 13.0 + 4.7,
                               galacticLatitude * 72.0 + 2.1));
    float nebula = band * smoothstep(0.28, 0.78, dust * 0.72 + clouds * 0.28);
    vec3 milkyWay = vec3(0.075, 0.085, 0.15) * nebula +
                    vec3(0.035, 0.045, 0.09) * band * dust;

    // A small number of brighter stars receive a restrained diffraction glow.
    float brightStar = starDisc * starExists *
                       smoothstep(0.82, 0.98, hash21(cell + 9.4));
    vec3 glow = starTint * brightStar * 0.45;
    return milkyWay + stars + glow;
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
    sky = renderVolumetricClouds(direction, sky, pushData.cameraTime.w);

    // The Sun is part of the sky itself, not a nearby sphere inside the
    // atmosphere dome. Its angular size matches the real solar disc (~0.53 deg).
    const float solarAngularRadius = 0.00465;
    const float solarEdgeSoftness = 0.00055;
    float solarDisc = smoothstep(
        cos(solarAngularRadius + solarEdgeSoftness),
        cos(max(solarAngularRadius - solarEdgeSoftness, 0.0)),
        cosineSun
    );

    // Procedural photosphere: fine granulation, broader convection patterns,
    // subtle mottling and limb darkening create an image-like solar surface.
    float granulation = noise3(direction * 10500.0) * 0.68
                      + noise3(direction * 21500.0) * 0.32;
    float convection = noise3(direction * 1850.0);
    float mottling = noise3(direction * 620.0);
    float solarRadius = clamp(angularSun / solarAngularRadius, 0.0, 1.0);
    float limbDarkening = 0.76 + 0.24 *
        pow(max(1.0 - solarRadius * solarRadius, 0.0), 0.42);
    float granuleBrightness = 0.82 + granulation * 0.34;
    float convectionTint = smoothstep(0.28, 0.72, convection);
    vec3 solarColor = mix(
        vec3(1.0, 0.31, 0.055),
        vec3(1.0, 0.94, 0.70),
        smoothstep(0.30, 0.72, granulation)
    );
    solarColor *= granuleBrightness * (0.94 + mottling * 0.10);
    solarColor = mix(solarColor, solarColor * vec3(1.0, 0.78, 0.56),
                     convectionTint * 0.16);
    solarColor *= limbDarkening;
    sky = mix(sky, solarColor * 3.2, solarDisc);

    // Directional atmospheric rays and a restrained aureole remain outside
    // the photosphere, so the disc reads as a distant celestial object.
    vec3 referenceUp = abs(SUN_DIRECTION.y) < 0.94
        ? vec3(0.0,1.0,0.0) : vec3(1.0,0.0,0.0);
    vec3 tangent = normalize(cross(SUN_DIRECTION, referenceUp));
    vec3 bitangent = normalize(cross(SUN_DIRECTION, tangent));
    float radialAngle = atan(dot(direction,bitangent),dot(direction,tangent));
    float rayPattern = pow(abs(sin(radialAngle*34.0 +
                                  sin(radialAngle*7.0)*1.8)), 13.0);
    float rayEnvelope = exp(-angularSun*2.5) *
                        (1.0-smoothstep(0.025,0.34,angularSun));
    float sunRays = rayPattern * rayEnvelope * (0.035 + 0.10*(1.0-elevation));
    sky += vec3(1.0,0.78,0.49) * sunRays;

    float innerGlow = exp(-angularSun*28.0);
    float outerGlow = exp(-angularSun*5.0);
    sky += vec3(1.0,0.72,0.40) * (innerGlow*0.12 + outerGlow*0.045);

    // Atmospheric scattering fades with altitude. By the Karman-line
    // region the sky is black and stars and the Milky Way become visible.
    float altitudeMetres = max(pushData.cameraTime.y, 0.0);
    float spaceBlend = smoothstep(12000.0, 85000.0, altitudeMetres);
    vec3 space = deepSpaceSky(direction);
    float aboveHorizon = smoothstep(-0.035, 0.12, direction.y);
    space *= aboveHorizon;
    sky = mix(sky, space, spaceBlend);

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
        } else {
            outColor = vec4(aces(albedo*1.18),1.0);
        }
        return;
    }

    vec3 N = normalize(worldNormal);
    vec3 V = normalize(pushData.cameraTime.xyz-worldPosition);
    vec3 L = SUN_DIRECTION;
    vec3 H = normalize(V+L);

    float detail = noise3(worldPosition*2.4)*0.72 +
                   noise3(worldPosition*9.0)*0.28;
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
    vec3 direct = (kd*base/PI+spec) *
        vec3(3.2,2.95,2.55) * max(dot(N,L),0.0);

    float skyFill = mix(0.22,0.42,clamp(N.y*0.5+0.5,0.0,1.0));
    vec3 ambient = base*vec3(0.22,0.34,0.48)*skyFill;

    vec3 surfaceColour = direct + ambient;
    vec3 foggedColour = integrateVolumetricFog(
        surfaceColour, pushData.cameraTime.xyz, worldPosition);
    outColor = vec4(aces(foggedColour),1.0);
}
