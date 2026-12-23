#version 440

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float elapsedSec;       // Monotonic compositor-synchronized elapsed seconds (0.0 -> totalSec)
    float totalSec;         // Signature preset: 2.05s (0-400ms frost | 400-1700ms single wave | 1700-2050ms restore)
    float aspect;           // Display width / height (W / H)
    float refractAmp;       // Radial displacement amplitude in display-height UV units (~0.0165 default)
    float waveHalfWidth;    // Half-width of the single radial wavefront (~0.175 display-height units)
    float frostStrength;    // Spatial frosted-glass target depth (0.0 -> 1.0, default 1.0 = full sigma~13.6px frost)
    float highlightSubtle;  // Extremely subtle water-slope specular differential (~0.020 max)
    float hasSnapshot;      // 1.0 = authorized event-scoped desktop texture bound, 0.0 = fallback
    float tintR;            // Adaptive glass tint R (subtle ~3.2% optical glass depth)
    float tintG;            // Adaptive glass tint G
    float tintB;            // Adaptive glass tint B
};

layout(binding = 1) uniform sampler2D sharpBackdrop;
layout(binding = 2) uniform sampler2D midFrostBackdrop;
layout(binding = 3) uniform sampler2D deepFrostBackdrop;

// C2-continuous quintic Perlin smootherstep: 6u^5 - 15u^4 + 10u^3
float smoother(float edge0, float edge1, float x) {
    float u = clamp((x - edge0) / max(0.0001, edge1 - edge0), 0.0, 1.0);
    return u * u * u * (u * (u * 6.0 - 15.0) + 10.0);
}

// Continuous multi-scale spatial Gaussian progression:
//   f = 0.0 -> 100% sharp (sigma = 0 px)
//   f = 0.5 -> 100% mid-frost (sigma ~ 6.4 px)
//   f = 1.0 -> 100% deep-frost (sigma ~ 13.6 px, 0% sharp bleed-through!)
vec3 sampleFrostedGlass(vec2 uv, float f) {
    float fc = clamp(f, 0.0, 1.0);
    if (fc <= 0.5) {
        vec3 s0 = texture(sharpBackdrop, uv).rgb;
        vec3 s1 = texture(midFrostBackdrop, uv).rgb;
        return mix(s0, s1, fc * 2.0);
    } else {
        vec3 s1 = texture(midFrostBackdrop, uv).rgb;
        vec3 s2 = texture(deepFrostBackdrop, uv).rgb;
        return mix(s1, s2, (fc - 0.5) * 2.0);
    }
}

void main() {
    vec2 uv = qt_TexCoord0;
    float dur = max(0.60, totalSec);
    float t = clamp(elapsedSec, 0.0, dur);

    // =========================================================================
    // 1. EXACT TOP-CENTER DISPLAY-SPACE GEOMETRY: Origin = (0.50, 0.00)
    // =========================================================================
    float safeAspect = clamp(aspect, 0.50, 4.20);
    vec2 p = vec2((uv.x - 0.50) * safeAspect, uv.y);
    float r2 = dot(p, p);
    float r = sqrt(r2);

    // Smooth C-infinity radial unit vector (vanishes cleanly at r = 0 -> zero cone/pinch!)
    vec2 ur = p / sqrt(r2 + 0.0016);
    float coreRegularizer = smoother(0.0, 0.13, r);

    // Exact distance from (0.50 * W, 0) to both farthest bottom corners (0, H) and (W, H)
    float rCorner = length(vec2(0.50 * safeAspect, 1.0));

    // =========================================================================
    // 2. SIGNATURE 2.05s TIMELINE
    //    0 -  400 ms : Progressive spatial frosted-glass formation (NO glow/cone!)
    //  400 - 1700 ms : ONE continuous radial refractive water ripple past corners
    // 1700 - 2050 ms : Smooth spatial clarity restoration & request card reveal
    // =========================================================================
    float tFrostDone = (0.400 / 2.050) * dur;
    float tWaveDone  = (1.700 / 2.050) * dur;
    float tWaveExit  = (1.840 / 2.050) * dur;

    float frostIn  = smoother(0.0, tFrostDone, t);
    float frostOut = 1.0 - smoother(tWaveDone, dur * 0.985, t);
    float envFrost = frostIn * frostOut * clamp(frostStrength, 0.0, 1.0);

    // =========================================================================
    // 3. SINGLE COMPACT-SUPPORT SOLITARY WATER-DROPLET WAVEFRONT
    //    H(s) = (1 - s^2)^4 for |s| < 1, identically 0 for |s| >= 1.
    //    Slope D(s) = -dH/ds = 8 * s * (1 - s^2)^3:
    //      - Ahead of wave (s >= +1) : 0.0 displacement (undisturbed frosted sheet)
    //      - Leading flank           : natural optical compression
    //      - Across convex crest     : natural convex water-lens expansion
    //      - Trailing flank          : smooth relaxation back to 0.0
    //      - Behind wave (s <= -1)   : 0.0 displacement (still glass, zero extra rings!)
    // =========================================================================
    float uWave = clamp((t - tFrostDone) / max(0.001, tWaveExit - tFrostDone), 0.0, 1.0);
    float pWave = mix(uWave, 1.0 - pow(1.0 - uWave, 1.38), 0.42);

    float wHalf = clamp(waveHalfWidth, 0.08, 0.32) * (0.92 + 0.22 * pWave);
    float rCenter = mix(-0.03, rCorner + wHalf * 1.12, pWave);

    float envWaveBirth = smoother(tFrostDone, tFrostDone + 0.065 * dur, t);
    float envWaveFade  = 1.0 - smoother(tWaveDone, tWaveExit + 0.04 * dur, t);
    float radialAtten  = inversesqrt(1.0 + 0.26 * r2);
    float waveEnv      = envWaveBirth * envWaveFade * radialAtten * coreRegularizer;

    float s = (r - rCenter) / wHalf;
    float slopeNorm = 0.0;
    float crestHeight = 0.0;
    if (abs(s) < 1.0) {
        float m = 1.0 - s * s;
        float m3 = m * m * m;
        slopeNorm = (8.0 * s * m3) / 1.893658;
        crestHeight = m3 * m;
    }

    // Radial texture-coordinate displacement (strictly diffeomorphic: compression + expansion, zero folding)
    float dispMag = slopeNorm * clamp(refractAmp, 0.0, 0.035) * waveEnv;
    vec2 uvOffset = -dispMag * vec2(ur.x / safeAspect, ur.y);

    float bezelGuard = smoother(0.0, 0.015, uv.x) * smoother(0.0, 0.015, 1.0 - uv.x)
                     * smoother(0.0, 0.015, uv.y) * smoother(0.0, 0.015, 1.0 - uv.y);
    vec2 sampleUv = clamp(uv + uvOffset * mix(0.35, 1.0, bezelGuard), vec2(0.0005), vec2(0.9995));

    if (hasSnapshot > 0.5) {
        // Subtle optical water-lens focusing across the convex droplet crest (<= 14% local clarity shift)
        float localFrost = clamp(envFrost * (1.0 - 0.14 * crestHeight * waveEnv), 0.0, 1.0);
        vec3 refracted = sampleFrostedGlass(sampleUv, localFrost);

        // Subtle optical depth of translucent frosted glass (<= 3.2% adaptive glass sheen, zero opaque wash!)
        vec3 glassTint = mix(vec3(0.88, 0.94, 0.99), clamp(vec3(tintR, tintG, tintB), vec3(0.25), vec3(1.0)), 0.35);
        refracted = mix(refracted, mix(refracted, glassTint, 0.24), envFrost * 0.13);
        float fresnelSheen = (1.0 - uv.y * 0.55) * 0.010 * envFrost;

        // Extremely subtle water-surface optical caustics (<= 2.2% delta; zero glowing rings, zero neon!)
        float waterMicroSheen = slopeNorm * clamp(highlightSubtle, 0.0, 0.045) * waveEnv;
        refracted = clamp(refracted + vec3(fresnelSheen + waterMicroSheen), 0.0, 1.0);

        // Immediate smooth composite entry & smooth clarity exit
        float liveBlendIn  = smoother(0.0, 0.012 * dur, t);
        float liveBlendOut = 1.0 - smoother((1.840 / 2.050) * dur, dur, t);
        float outAlpha = clamp(liveBlendIn * liveBlendOut * qt_Opacity, 0.0, 1.0);

        fragColor = vec4(refracted * outAlpha, outAlpha);
    } else {
        float fallbackAlpha = (envFrost * 0.06 + abs(slopeNorm) * 0.065 * waveEnv) * qt_Opacity;
        fragColor = vec4(vec3(0.92, 0.96, 1.0) * fallbackAlpha, fallbackAlpha);
    }
}
