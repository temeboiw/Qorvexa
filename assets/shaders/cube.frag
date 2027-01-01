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
    // Large, slowly varying billows are warped by smaller turbulent
    // structures. This avoids the repeated square-cell look of a single
    // thresholded noise octave and produces rounded cloud masses.
    vec3 p = localPosition * vec3(0.115, 0.42, 0.115);
    vec3 warp = vec3(
        noise3(p * 0.42 + vec3(13.1, 2.7, 8.4)),
        noise3(p * 0.42 + vec3(4.8, 17.2, 21.6)),
        noise3(p * 0.42 + vec3(25.3, 9.1, 3.7))
    ) - 0.5;
    p += warp * 1.65;

    float broad = noise3(p + vec3(11.7, 3.1, 27.4));
    float medium = noise3(p * 2.05 + vec3(4.2, 19.3, 8.6));
    float fine = noise3(p * 4.15 + vec3(18.4, 5.6, 31.2));
    float shapeField = broad * 0.66 + medium * 0.25 + fine * 0.09;

    // Soft cloud boundaries with a broken, cauliflower-like erosion edge.
    float threshold = mix(0.605, 0.690, layerHeight);
    float cloudShape = smoothstep(threshold - 0.075, threshold + 0.075,
                                  shapeField);
    float edgeErosion = smoothstep(0.30, 0.78, fine);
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
    float cameraRadius = length(rayOrigin);
    bool cameraInsideCloudShell = cameraRadius < innerRadius;
    float marchStart = max(0.0, outerNear);
    float marchEnd = outerFar;

    if (cameraInsideCloudShell) {
        // From below the cloud base, upward rays enter at the camera and
        // travel to the outer shell. Downward rays hit the planet first.
        if (direction.y <= 0.0) return backgroundSky;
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

    // Use more samples for shallow rays, whose curved-shell path is longer.
    // Overhead views stay cheaper; horizon clouds retain enough depth samples.
    int marchSteps = int(clamp(
        ceil((marchEnd - marchStart) / 1.35), 12.0, 24.0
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
        float density = 0.000075 * verticalFalloff *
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


vec3 renderGlobalPlanet(vec3 direction, float time, out float hit) {
    const float earthRadiusKm = 6371.0;
    vec3 origin = vec3(
        pushData.cameraTime.x * 0.001,
        earthRadiusKm + pushData.cameraTime.y * 0.001,
        pushData.cameraTime.z * 0.001
    );
    vec3 ray = normalize(direction);
    float b = dot(origin, ray);
    float c = dot(origin, origin) - earthRadiusKm * earthRadiusKm;
    float discriminant = b*b - c;
    hit = 0.0;
    if (discriminant <= 0.0) return vec3(0.0);
    float distanceToSurface = -b - sqrt(discriminant);
    if (distanceToSurface <= 0.0) return vec3(0.0);
    vec3 normal = normalize(origin + ray * distanceToSurface);
    hit = 1.0;

    const vec3 centers[7] = vec3[7](
        vec3(-0.72, 0.24, 0.66), vec3(0.18, 0.78, 0.60),
        vec3(0.83, 0.16,-0.52), vec3(-0.12,-0.66, 0.74),
        vec3(-0.88,-0.22,-0.43), vec3(0.56,-0.58,-0.59),
        vec3(0.02, 0.05,-1.00)
    );
    const float coastCosines[7] = float[7](
        0.690,0.784,0.742,0.716,0.813,0.766,0.834
    );
    const float innerCosines[7] = float[7](
        0.797,0.857,0.829,0.812,0.873,0.848,0.878
    );

    // One shared low-frequency field perturbs all coastlines. Avoid the
    // previous fourteen 3D-noise evaluations and seven acos operations
    // in every planet pixel.
    float coastNoise = noise3(normal * 8.5 + vec3(4.1, 13.7, 2.8));
    float land = 0.0;
    for (int i = 0; i < 7; ++i) {
        float facing = dot(normal, centers[i]);
        float perturbedFacing = facing + (coastNoise - 0.5) * 0.075;
        float shape = smoothstep(
            coastCosines[i], innerCosines[i], perturbedFacing
        );
        land = max(land, shape);
    }

    // Broad terrain shading is intentionally low-frequency at orbital scale.
    float broadTerrain = noise3(normal * 13.0 + vec3(2.4, 8.1, 5.7));
    float fineTerrain = noise3(normal * 39.0 + vec3(7.2, 1.8, 14.6));
    float elevation = broadTerrain * 0.78 + fineTerrain * 0.22;
    vec3 ocean = mix(vec3(0.004,0.022,0.075), vec3(0.012,0.075,0.16),
                     smoothstep(0.15,0.82,elevation));
    vec3 lowland = mix(vec3(0.075,0.19,0.065), vec3(0.25,0.34,0.12),
                       smoothstep(0.25,0.72,elevation));
    vec3 highland = mix(vec3(0.22,0.20,0.15), vec3(0.56,0.58,0.53),
                        smoothstep(0.72,0.91,elevation));
    vec3 landColour = mix(lowland, highland, smoothstep(0.62,0.88,elevation));
    float coast = smoothstep(0.02,0.20,land) *
                  (1.0-smoothstep(0.20,0.55,land));
    vec3 surface = mix(ocean, landColour, smoothstep(0.42,0.62,land));
    surface = mix(surface, vec3(0.55,0.48,0.30), coast * 0.42);
    float latitude = abs(normal.y);
    surface = mix(surface, vec3(0.78,0.84,0.88), smoothstep(0.79,0.94,latitude));

    // Large, coherent storm belts and broad cloud decks. A small number of
    // inexpensive spherical noise samples replace the previous six-sample
    // domain-warped cloud field, while much lower thresholds give dense cover.
    vec3 cloudPoint = normal * 4.1 +
        vec3(time * 0.00010, time * 0.000025, -time * 0.000075);
    float cloudBroad = noise3(cloudPoint);
    float cloudDetail = noise3(cloudPoint * 2.0 + vec3(9.3, 3.7, 15.1));
    float cloudField = cloudBroad * 0.78 + cloudDetail * 0.22;
    float cloudCoverage = smoothstep(0.525, 0.755, cloudField);
    float cloudBanks = smoothstep(0.625, 0.855, cloudDetail);
    // Keep broad weather systems visible without allowing cloud cover to
    // bleach the entire globe into a featureless white sphere.
    float clouds = clamp(cloudCoverage * 0.22 + cloudBanks * 0.035, 0.0, 0.28);

    float sunlight = max(dot(normal, SUN_DIRECTION), 0.0);
    float dayFactor = smoothstep(-0.12, 0.16, dot(normal, SUN_DIRECTION));
    float ambient = mix(0.012, 0.075, dayFactor);
    vec3 diffuse = surface * (ambient + 1.12 * sunlight);

    // Subtle night-side illumination over land, like distant settlements.
    float settlementPattern = noise3(normal * 185.0 + vec3(31.0, 7.0, 19.0));
    float settlementMask = smoothstep(0.57, 0.78, settlementPattern) *
                           smoothstep(0.45, 0.72, land);
    vec3 nightLights = vec3(1.0, 0.48, 0.16) *
                       settlementMask * (1.0 - dayFactor) * 0.22;
    diffuse += nightLights;

    // Cloud tops are bright in sunlight, but retain blue-grey storm shadows.
    float cloudSun = smoothstep(0.02, 0.72, sunlight);
    vec3 cloudShadow = vec3(0.035, 0.055, 0.085);
    vec3 cloudLit = mix(vec3(0.48, 0.57, 0.68),
                        vec3(0.88, 0.92, 0.97), cloudSun);
    vec3 cloudColour = mix(cloudShadow, cloudLit,
                           0.30 + 0.70 * cloudDetail);
    vec3 planet = mix(diffuse, cloudColour, clouds);

    // A restrained ocean glint gives the sunlit water a directional sheen.
    vec3 viewDirection = -ray;
    vec3 halfVector = normalize(SUN_DIRECTION + viewDirection);
    float oceanMask = 1.0 - smoothstep(0.35, 0.68, land);
    float oceanGlint = pow(max(dot(normal, halfVector), 0.0), 72.0) *
                       oceanMask * sunlight;
    planet += vec3(0.30, 0.43, 0.58) * oceanGlint * 0.42;

    // Thin blue atmospheric limb, strongest at the edge of the globe.
    float limb = pow(1.0 - max(dot(-ray, normal), 0.0), 5.0);
    planet += vec3(0.045, 0.20, 0.52) * limb * 0.72;
    return planet;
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

    // Atmospheric scattering fades with altitude. Space is a true dark
    // background; the same distant Sun remains visible in front of it.
    float altitudeMetres = max(pushData.cameraTime.y, 0.0);
    float spaceBlend = smoothstep(12000.0, 85000.0, altitudeMetres);
    vec3 space = deepSpaceSky(direction);
    float aboveHorizon = smoothstep(-0.035, 0.12, direction.y);
    space *= aboveHorizon;
    sky = mix(sky, space, spaceBlend);

    // Orbital background LOD: nearby terrain remains the detailed playable
    // mesh, while the curved global planet appears beyond the atmosphere.
    float orbitalBlend = smoothstep(8000.0, 24000.0, altitudeMetres);
    if (orbitalBlend > 0.001) {
        float planetHit = 0.0;
        vec3 planet = renderGlobalPlanet(direction, pushData.cameraTime.w, planetHit);
        sky = mix(sky, planet, planetHit * orbitalBlend);
    }

    // A compact atmospheric aureole is scattering, not a fake solar texture.
    // It naturally vanishes with the atmosphere while the stellar disc stays.
    float atmosphericGlow = exp(-angularSun * 18.0) *
                            (1.0 - spaceBlend);
    sky += vec3(1.0, 0.72, 0.43) * atmosphericGlow * 0.075;
    sky += solarRadiance * solarDisc;

    // The local kilometre-scale volumetric deck is only needed near the
    // atmosphere. At orbital altitude the spherical global cloud layer above
    // already represents the weather; skipping this raymarch avoids dozens
    // of 3D-noise samples for every space-background pixel.
    if (altitudeMetres < 12000.0) {
        sky = renderVolumetricClouds(direction, sky, pushData.cameraTime.w);
    }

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
    // Directional sunlight uses a stable, exposure-normalized solar irradiance.
    // SUN_DIRECTION is the apparent direction from the local planet surface;
    // the real 1 AU distance is represented by the solar angular diameter.
    const vec3 solarIrradiance = vec3(4.0, 3.86, 3.58);
    vec3 direct = (kd*base/PI+spec) *
        solarIrradiance * max(dot(N,L),0.0);

    float skyFill = mix(0.22,0.42,clamp(N.y*0.5+0.5,0.0,1.0));
    vec3 ambient = base*vec3(0.22,0.34,0.48)*skyFill;

    vec3 surfaceColour = direct + ambient;
    vec3 foggedColour = integrateVolumetricFog(
        surfaceColour, pushData.cameraTime.xyz, worldPosition);
    outColor = vec4(aces(foggedColour),1.0);
}
