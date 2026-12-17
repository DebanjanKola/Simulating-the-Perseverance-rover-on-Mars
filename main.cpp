#include <glad/glad.h>
#include <GLFW/glfw3.h>

// Dear ImGui headers (uses imgui_draw.cpp, imgui_tables.cpp, imgui_widgets.cpp, imgui_demo.cpp)
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"

#include <iostream>
#include <vector>
#include <array>
#include <cmath>
#include <algorithm>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#undef STB_IMAGE_IMPLEMENTATION // Prevent duplicate implementation when Model.h includes stb_image.h!

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include "Model.h"

// ============================================================================
// 1. NATURAL MARTIAN SKY DOME SHADERS (Calibrated to NASA Mastcam-Z Panoramas)
// ============================================================================
const char* skyVertexShaderSource = R"glsl(
    #version 410 core
    layout (location = 0) in vec2 aPos;
    out vec2 vNDC;
    void main() {
        vNDC = aPos;
        gl_Position = vec4(aPos, 0.9999, 1.0);
    }
)glsl";

const char* skyFragmentShaderSource = R"glsl(
    #version 410 core
    in vec2 vNDC;
    out vec4 FragColor;

    uniform mat4 invViewProj;
    uniform vec3 cameraPos;
    uniform vec3 sunDir;
    uniform float dustDensity;

    void main() {
        vec4 worldFar = invViewProj * vec4(vNDC, 1.0, 1.0);
        vec3 rayDir = normalize(worldFar.xyz / worldFar.w - cameraPos);

        float elevation = clamp(rayDir.y, -0.15, 1.0);
        float horizonFactor = pow(1.0 - clamp(elevation, 0.0, 1.0), 2.2);

        // Authentic NASA Perseverance natural-color sky (warm butterscotch-tan horizon, muted dusty-taupe zenith)
        vec3 zenithColor  = vec3(0.36, 0.27, 0.22);
        vec3 midSkyColor  = vec3(0.58, 0.45, 0.36);
        vec3 horizonColor = vec3(0.78, 0.65, 0.53);

        vec3 sky = mix(zenithColor, midSkyColor, smoothstep(1.0, 0.22, clamp(elevation, 0.0, 1.0)));
        sky = mix(sky, horizonColor, horizonFactor);

        float sunTheta = max(dot(rayDir, normalize(sunDir)), 0.0);
        float mieHalo  = pow(sunTheta, 5.0) * 0.28 + pow(sunTheta, 30.0) * 0.25;
        float sunDisc  = smoothstep(0.9992, 0.99985, sunTheta);

        sky += vec3(1.0, 0.93, 0.84) * mieHalo * (0.7 + 0.3 * dustDensity);
        sky = mix(sky, vec3(1.0, 0.98, 0.94), sunDisc);

        sky = (sky * (2.51 * sky + 0.03)) / (sky * (2.43 * sky + 0.59) + 0.14);
        FragColor = vec4(clamp(sky, 0.0, 1.0), 1.0);
    }
)glsl";

// ============================================================================
// 2. PHOTOREALISTIC MASTCAM-Z TERRAIN SHADERS (Zero Woodgrain Stripes!)
//    Uses pre-baked vertex geology (crater rim ejecta vs bowl dust) +
//    height-attenuated 3D wheel contact shadows so lifted wheels don't leave dark spots
// ============================================================================
const char* terrainVertexShaderSource = R"glsl(
    #version 410 core
    layout (location = 0) in vec3 aPos;      // Pre-baked (x, elevationY, z)
    layout (location = 1) in vec3 aNormal;   // Pre-baked analytical surface normal
    layout (location = 2) in vec2 aGeoData;  // x = craterRimEjectaFactor, y = craterBowlDustFactor

    uniform mat4 model;
    uniform mat4 view;
    uniform mat4 projection;

    out vec3 FragPos;
    out vec3 Normal;
    out vec2 vGeoData;
    out float vSlope;

    void main() {
        FragPos  = vec3(model * vec4(aPos, 1.0));
        Normal   = aNormal;
        vGeoData = aGeoData;
        vSlope   = 1.0 - clamp(aNormal.y, 0.0, 1.0);

        gl_Position = projection * view * vec4(FragPos, 1.0);
    }
)glsl";

const char* terrainFragmentShaderSource = R"glsl(
    #version 410 core
    out vec4 FragColor;

    in vec3 Normal;
    in vec3 FragPos;
    in vec2 vGeoData;
    in float vSlope;

    uniform vec3 cameraPos;
    uniform vec3 roverPos;
    uniform vec3 wheelWorldPos[6];
    uniform vec3 sunDir;
    uniform float dustDensity;
    uniform sampler2D detailTex;   // Pre-generated 1024x1024 high-res Martian regolith/pebble/basalt map
    uniform int hasExternalMarsTex;
    uniform sampler2D terrainTex;

    vec2 rotateUV(vec2 uv, float cosA, float sinA) {
        return vec2(uv.x * cosA - uv.y * sinA, uv.x * sinA + uv.y * cosA);
    }

    void main() {
        vec2 uvMacro  = FragPos.xz * 0.018;
        vec2 uvMedium = rotateUV(FragPos.xz * 0.11, 0.866, 0.500);
        vec2 uvMicro  = rotateUV(FragPos.xz * 0.65, 0.643, -0.766);

        vec4 dMacro  = texture(detailTex, uvMacro);
        vec4 dMedium = texture(detailTex, uvMedium);
        vec4 dMicro  = texture(detailTex, uvMicro);

        // 1. Authentic NASA Perseverance Mastcam-Z Natural-Color Palette
        vec3 fineTanSand     = vec3(0.60, 0.47, 0.37);
        vec3 rustyRegolith   = vec3(0.47, 0.34, 0.26);
        vec3 paleMudstone    = vec3(0.55, 0.46, 0.39);
        vec3 darkGreyBasalt  = vec3(0.25, 0.23, 0.22);

        float soilPatch = smoothstep(0.28, 0.72, dMacro.r * 0.65 + dMedium.r * 0.35);
        vec3 baseSoil   = mix(rustyRegolith, fineTanSand, soilPatch);

        float bowlDust = clamp(vGeoData.y, 0.0, 1.0);
        baseSoil = mix(baseSoil, fineTanSand * 1.06, bowlDust * 0.65);

        float rimEjecta  = clamp(vGeoData.x, 0.0, 1.0);
        float rockMask   = clamp(smoothstep(0.05, 0.24, vSlope) + rimEjecta * 0.65 + smoothstep(0.62, 0.85, dMacro.b) * 0.35, 0.0, 1.0);
        float basaltMask = clamp(smoothstep(0.16, 0.42, vSlope) + rimEjecta * 0.55 + smoothstep(0.55, 0.80, dMedium.b) * 0.45, 0.0, 1.0);

        vec3 outcropColor = mix(paleMudstone, darkGreyBasalt, basaltMask);
        vec3 albedo = mix(baseSoil, outcropColor, rockMask);

        float pebbleSpecs = smoothstep(0.64, 0.78, dMicro.g * 0.6 + dMedium.g * 0.4) * (1.0 - bowlDust * 0.5);
        albedo = mix(albedo, darkGreyBasalt * 0.90, pebbleSpecs * 0.55);

        albedo *= (0.86 + 0.28 * (dMicro.r * 0.6 + dMedium.r * 0.4));

        if (hasExternalMarsTex == 1) {
            vec3 extTex = texture(terrainTex, uvMedium * 0.5).rgb;
            float extLuma = dot(extTex, vec3(0.299, 0.587, 0.114));
            albedo *= (0.88 + 0.24 * extLuma);
        }

        // 2. Crisp Micro-Normal Perturbation from the 4-Channel Detail Texture Gradients
        vec3 norm = normalize(Normal);
        float distToCam = length(cameraPos - FragPos);
        if (distToCam < 120.0) {
            float fade = 1.0 - (distToCam / 120.0);
            vec2 gritGrad = (dMicro.rg - vec2(0.5)) * 0.42 + (dMedium.ba - vec2(0.5)) * 0.35 * rockMask;
            norm = normalize(norm + vec3(gritGrad.x, 0.0, gritGrad.y) * fade);
        }

        // 3. Balanced Natural Solar & Sky Lighting
        vec3 L = normalize(sunDir);
        vec3 V = normalize(cameraPos - FragPos);
        vec3 H = normalize(L + V);

        float NdotL = max(dot(norm, L), 0.0);
        float roughness = mix(0.88, 0.48, rockMask);
        float backScatter = pow(max(dot(-L, V), 0.0), 2.0) * 0.14 * roughness;
        float spec = pow(max(dot(norm, H), 0.0), 32.0) * mix(0.02, 0.16, rockMask);

        vec3 sunLight = (NdotL + backScatter) * vec3(1.02, 0.96, 0.90);
        vec3 skyLight = (0.5 + 0.5 * norm.y) * 0.34 * vec3(0.72, 0.60, 0.50);
        vec3 bounce   = max(-norm.y, 0.0) * 0.12 * vec3(0.52, 0.40, 0.32);

        vec3 litColor = (sunLight + skyLight + bounce) * albedo + spec * vec3(0.95, 0.90, 0.85);

        // 4. Height-Attenuated Contact Shadows (Fades out naturally when a wheel lifts off the ground!)
        vec2 dRover = FragPos.xz - roverPos.xz;
        if (dot(dRover, dRover) < 18.0) {
            float chassisAO = mix(0.46, 1.0, smoothstep(0.5, 2.4, length(dRover)));
            float wheelAO = 1.0;
            for (int i = 0; i < 6; ++i) {
                float dWheel = length(FragPos.xz - wheelWorldPos[i].xz);
                float wheelAltitude = max(0.0, wheelWorldPos[i].y - FragPos.y);
                float contactStrength = smoothstep(0.95, 0.28, wheelAltitude);
                float wShadow = mix(1.0, mix(0.22, 1.0, smoothstep(0.14, 0.56, dWheel)), contactStrength);
                wheelAO = min(wheelAO, wShadow);
            }
            litColor *= min(chassisAO, wheelAO);
        }

        // 5. Atmospheric Horizon Haze
        vec3 fogColor = vec3(0.76, 0.63, 0.51);
        float fogFactor = clamp(exp(-0.0019 * dustDensity * distToCam), 0.0, 1.0);
        vec3 finalColor = mix(fogColor, litColor, fogFactor);

        finalColor = (finalColor * (2.51 * finalColor + 0.03)) / (finalColor * (2.43 * finalColor + 0.59) + 0.14);
        FragColor = vec4(clamp(finalColor, 0.0, 1.0), 1.0);
    }
)glsl";

// ============================================================================
// 3. ROVER SHADERS (Cook-Torrance Microfacet PBR + Natural Martian Dust)
// ============================================================================
const char* roverVertexShaderSource = R"glsl(
    #version 410 core
    layout (location = 0) in vec3 aPos;
    layout (location = 1) in vec2 aTexCoord;
    layout (location = 2) in vec3 aNormal;
    layout (location = 3) in vec3 aTangent;

    uniform mat4 model;
    uniform mat4 view;
    uniform mat4 projection;

    out vec3 FragPos;
    out vec3 Normal;
    out vec2 TexCoord;

    void main() {
        vec4 worldPos = model * vec4(aPos, 1.0);
        FragPos  = worldPos.xyz;
        Normal   = normalize(mat3(model) * aNormal);
        TexCoord = aTexCoord;
        gl_Position = projection * view * worldPos;
    }
)glsl";

const char* roverFragmentShaderSource = R"glsl(
    #version 410 core
    out vec4 FragColor;

    in vec3 Normal;
    in vec3 FragPos;
    in vec2 TexCoord;

    uniform vec3 cameraPos;
    uniform vec3 roverPos;
    uniform vec3 sunDir;
    uniform float dustDensity;

    uniform vec3 materialColor;
    uniform float uMetallic;
    uniform float uRoughness;
    uniform float uAO;
    uniform int uHasAlbedoMap;
    uniform sampler2D uAlbedoMap;

    const float PI = 3.14159265359;

    float DistributionGGX(vec3 N, vec3 H, float roughness) {
        float a  = roughness * roughness;
        float a2 = a * a;
        float NdotH  = max(dot(N, H), 0.0);
        float NdotH2 = NdotH * NdotH;
        float denom = (NdotH2 * (a2 - 1.0) + 1.0);
        denom = PI * denom * denom;
        return a2 / max(denom, 0.0001);
    }

    float GeometrySchlickGGX(float NdotV, float roughness) {
        float r = (roughness + 1.0);
        float k = (r * r) / 8.0;
        return NdotV / (NdotV * (1.0 - k) + k);
    }

    float GeometrySmith(vec3 N, vec3 V, vec3 L, float roughness) {
        float NdotV = max(dot(N, V), 0.0);
        float NdotL = max(dot(N, L), 0.0);
        return GeometrySchlickGGX(NdotV, roughness) * GeometrySchlickGGX(NdotL, roughness);
    }

    vec3 FresnelSchlick(float cosTheta, vec3 F0) {
        return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
    }

    void main() {
        vec3 albedo = materialColor;
        if (uHasAlbedoMap == 1) {
            albedo *= texture(uAlbedoMap, TexCoord).rgb;
        }

        float heightAboveGround = clamp(FragPos.y - roverPos.y, 0.0, 1.5);
        float wheelDustFactor = smoothstep(0.55, 0.05, heightAboveGround) * 0.32;
        vec3 martianDustColor = vec3(0.56, 0.42, 0.32);
        albedo = mix(albedo, martianDustColor, wheelDustFactor);
        float roughness = clamp(mix(uRoughness, 0.85, wheelDustFactor), 0.08, 0.95);
        float metallic  = clamp(uMetallic * (1.0 - wheelDustFactor * 0.7), 0.0, 1.0);

        vec3 N = normalize(Normal);
        vec3 V = normalize(cameraPos - FragPos);
        vec3 L = normalize(sunDir);
        vec3 H = normalize(V + L);

        vec3 F0 = mix(vec3(0.04), albedo, metallic);

        float NDF = DistributionGGX(N, H, roughness);
        float G   = GeometrySmith(N, V, L, roughness);
        vec3  F   = FresnelSchlick(max(dot(H, V), 0.0), F0);

        vec3 numerator    = NDF * G * F;
        float denominator = 4.0 * max(dot(N, V), 0.0) * max(dot(N, L), 0.0) + 0.0001;
        vec3 specular     = numerator / denominator;

        vec3 kS = F;
        vec3 kD = (vec3(1.0) - kS) * (1.0 - metallic);

        float NdotL = max(dot(N, L), 0.0);
        vec3 sunRadiance = vec3(2.3, 2.15, 2.00);
        vec3 Lo = (kD * albedo / PI + specular) * sunRadiance * NdotL;

        vec3 skyIrradiance    = vec3(0.70, 0.58, 0.48);
        vec3 groundIrradiance = vec3(0.45, 0.34, 0.26);
        vec3 hemiAmbient      = mix(groundIrradiance, skyIrradiance, N.y * 0.5 + 0.5) * albedo * 0.44 * uAO;

        float rim = pow(1.0 - max(dot(N, V), 0.0), 4.0);
        vec3 rimLight = rim * vec3(0.76, 0.63, 0.51) * (1.0 - roughness) * 0.32;

        vec3 color = hemiAmbient + Lo + rimLight;

        vec3 fogColor = vec3(0.76, 0.63, 0.51);
        float distance = length(cameraPos - FragPos);
        float fogFactor = clamp(exp(-0.0019 * dustDensity * distance), 0.0, 1.0);
        color = mix(fogColor, color, fogFactor);

        color = (color * (2.51 * color + 0.03)) / (color * (2.43 * color + 0.59) + 0.14);
        FragColor = vec4(clamp(color, 0.0, 1.0), 1.0);
    }
)glsl";

// ============================================================================
// 4. REALISTIC JEZERO CRATER GEOLOGY ENGINE + EXACT TRIANGLE HEIGHT INTERPOLATOR
// ============================================================================
float craterDepthScale = 1.0f;
float hillHeightScale  = 1.0f;

// Stored pre-baked grid heights so CPU queries match the OpenGL triangle rasterizer to 0.0000 m!
int   gTerrainGridSize    = 420;
float gTerrainGridSpacing = 1.5f;
std::vector<float> gBakedGridHeights;

float hashCPU(glm::vec2 p) {
    glm::vec2 pm = glm::mod(p, 289.0f);
    float d = glm::dot(pm, glm::vec2(12.9898f, 78.233f));
    return glm::fract(std::sin(d) * 43758.5453f);
}

glm::vec2 hash2CPU(glm::vec2 p) {
    glm::vec2 pm = glm::mod(p, 289.0f);
    return glm::fract(glm::sin(glm::vec2(
        glm::dot(pm, glm::vec2(127.1f, 311.7f)),
        glm::dot(pm, glm::vec2(269.5f, 183.3f))
    )) * 43758.5453f);
}

float noiseCPU(glm::vec2 p) {
    glm::vec2 i = glm::floor(p);
    glm::vec2 f = glm::fract(p);
    glm::vec2 u = f * f * (3.0f - 2.0f * f);

    return glm::mix(
        glm::mix(hashCPU(i + glm::vec2(0.0f, 0.0f)), hashCPU(i + glm::vec2(1.0f, 0.0f)), u.x),
        glm::mix(hashCPU(i + glm::vec2(0.0f, 1.0f)), hashCPU(i + glm::vec2(1.0f, 1.0f)), u.x), u.y);
}

float fbmCPU(glm::vec2 p, int octaves = 5) {
    float value = 0.0f;
    float amplitude = 0.5f;
    float frequency = 1.0f;
    const glm::mat2 rot(0.8f, -0.6f, 0.6f, 0.8f);
    for (int i = 0; i < octaves; i++) {
        value += amplitude * noiseCPU(p * frequency);
        p = rot * p;
        frequency *= 2.03f;
        amplitude *= 0.5f;
    }
    return value;
}

float ridgedNoiseCPU(glm::vec2 p, int octaves = 4) {
    float value = 0.0f;
    float amplitude = 0.5f;
    float frequency = 1.0f;
    float weight = 1.0f;
    const glm::mat2 rot(0.8f, -0.6f, 0.6f, 0.8f);
    for (int i = 0; i < octaves; i++) {
        float n = 1.0f - std::abs(noiseCPU(p * frequency) * 2.0f - 1.0f);
        n = n * n * weight;
        weight = std::clamp(n * 2.0f, 0.0f, 1.0f);
        value += n * amplitude;
        p = rot * p;
        frequency *= 2.1f;
        amplitude *= 0.5f;
    }
    return value;
}

float evaluateSingleCrater(glm::vec2 p, glm::vec2 center, float radius, float depth,
                           float* outRimMask = nullptr, float* outBowlDust = nullptr) {
    glm::vec2 d = p - center;
    float rSq = glm::dot(d, d);
    float maxInfluenceR = radius * 2.3f;
    if (rSq >= maxInfluenceR * maxInfluenceR) return 0.0f;

    float r = std::sqrt(rSq) / radius;

    float bowl = 0.0f;
    if (r < 1.0f) {
        float t = r * r;
        bowl = -depth * (1.0f - glm::smoothstep(0.0f, 1.0f, t * (2.0f - t)));
        if (outBowlDust && r < 0.72f) {
            *outBowlDust = std::max(*outBowlDust, 1.0f - (r / 0.72f));
        }
    }

    float rimWidth = 0.28f;
    float rimDiff  = (r - 1.03f) / rimWidth;
    float rimBell  = std::exp(-rimDiff * rimDiff);
    float rimHeight = depth * 0.34f * rimBell;

    if (outRimMask && r >= 0.78f && r <= 1.85f) {
        *outRimMask = std::max(*outRimMask, rimBell);
    }

    return bowl + rimHeight;
}

float evaluateCraterFieldCPU(glm::vec2 p, float* outRimMask = nullptr, float* outBowlDust = nullptr) {
    float h = 0.0f;

    struct LandmarkCrater { glm::vec2 center; float radius; float depth; };
    static const std::array<LandmarkCrater, 8> landmarks = {{
        { glm::vec2( 28.0f, -34.0f), 18.0f, 3.2f },
        { glm::vec2(-22.0f, -24.0f), 11.5f, 2.1f },
        { glm::vec2(-58.0f,  42.0f), 32.0f, 4.8f },
        { glm::vec2( 52.0f,  28.0f), 22.0f, 3.6f },
        { glm::vec2(  8.0f,  36.0f), 13.0f, 2.3f },
        { glm::vec2(-85.0f, -75.0f), 42.0f, 6.2f },
        { glm::vec2( 95.0f, -82.0f), 36.0f, 5.4f },
        { glm::vec2(-14.0f,  15.0f),  6.5f, 1.1f }
    }};

    for (const auto& c : landmarks) {
        h += evaluateSingleCrater(p, c.center, c.radius, c.depth, outRimMask, outBowlDust);
    }

    auto sampleGridCraterLayer = [&](float cellSize, float maxRadiusFrac, float maxDepth, float seedOffset) {
        glm::vec2 cell = glm::floor((p + glm::vec2(seedOffset)) / cellSize);
        if (glm::length(cell * cellSize) < 14.0f) return 0.0f;

        float spawnProb = hashCPU(cell + glm::vec2(19.3f, 47.1f));
        if (spawnProb < 0.35f) return 0.0f;

        glm::vec2 jitter = hash2CPU(cell + glm::vec2(73.1f, 11.7f));
        glm::vec2 center = (cell + 0.25f + 0.50f * jitter) * cellSize - glm::vec2(seedOffset);
        float radius = cellSize * (0.14f + (maxRadiusFrac - 0.14f) * jitter.x);
        float depth  = maxDepth * (0.55f + 0.45f * jitter.y);
        return evaluateSingleCrater(p, center, radius, depth, outRimMask, outBowlDust);
    };

    h += sampleGridCraterLayer(55.0f, 0.30f, 2.8f,  13.5f);
    h += sampleGridCraterLayer(24.0f, 0.28f, 1.15f, 91.2f);

    return h * craterDepthScale;
}

float getElevationCPU(glm::vec2 p, float* outRimMask = nullptr, float* outBowlDust = nullptr) {
    if (outRimMask)  *outRimMask  = 0.0f;
    if (outBowlDust) *outBowlDust = 0.0f;

    float micro = fbmCPU(p * 0.11f, 4) * 0.85f;

    float rawHills    = fbmCPU(p * 0.0f, 4);
    float ridges      = ridgedNoiseCPU(p * 0.011f, 3);
    float mesaProfile = glm::smoothstep(0.42f, 0.72f, rawHills);
    float hills       = (rawHills * 4.5f + ridges * 2.6f + mesaProfile * 4.0f) * hillHeightScale;

    float craters = evaluateCraterFieldCPU(p, outRimMask, outBowlDust);

    float dist = glm::length(p);
    float craterWall    = glm::smoothstep(135.0f, 380.0f, dist);
    float mountainPeaks = ridgedNoiseCPU(p * 0.00f, 4) * 0.0f + fbmCPU(p * 0.0f, 4) * 22.0f;
    float rim = craterWall * (10.0f + mountainPeaks);

    return micro + hills + craters + rim;
}

// CRITICAL FIX FOR EXACT WHEEL-TO-TRIANGLE CONTACT:
// Evaluates the exact barycentric height on the rendered OpenGL triangle grid!
// Because OpenGL rasterizes flat triangles between grid vertices, sampling the exact
// triangle plane eliminates the 2-6cm chord gap/sink over bumps and dips!
float getRenderedMeshHeightCPU(glm::vec2 worldXZ) {
    if (gBakedGridHeights.empty()) {
        return getElevationCPU(worldXZ);
    }

    float halfGrid = gTerrainGridSize * 0.5f;
    float gx = (worldXZ.x / gTerrainGridSpacing) + halfGrid;
    float gz = (worldXZ.y / gTerrainGridSpacing) + halfGrid;

    int ix = static_cast<int>(std::floor(gx));
    int iz = static_cast<int>(std::floor(gz));

    if (ix < 0 || ix >= gTerrainGridSize - 1 || iz < 0 || iz >= gTerrainGridSize - 1) {
        return getElevationCPU(worldXZ);
    }

    float fx = gx - static_cast<float>(ix);
    float fz = gz - static_cast<float>(iz);

    float hTL = gBakedGridHeights[iz * gTerrainGridSize + ix];
    float hTR = gBakedGridHeights[iz * gTerrainGridSize + (ix + 1)];
    float hBL = gBakedGridHeights[(iz + 1) * gTerrainGridSize + ix];
    float hBR = gBakedGridHeights[(iz + 1) * gTerrainGridSize + (ix + 1)];

    // Matches the exact EBO triangle split:
    // Triangle 1: (topLeft, bottomLeft, topRight) -> fx + fz <= 1.0
    // Triangle 2: (topRight, bottomLeft, bottomRight) -> fx + fz > 1.0
    if (fx + fz <= 1.0f) {
        return hTL + fx * (hTR - hTL) + fz * (hBL - hTL);
    } else {
        return hBR + (1.0f - fx) * (hBL - hBR) + (1.0f - fz) * (hTR - hBR);
    }
}

glm::vec3 getSurfaceNormalCPU(glm::vec2 p) {
    float eps = 0.25f;
    float hL = getElevationCPU(p - glm::vec2(eps, 0.0f));
    float hR = getElevationCPU(p + glm::vec2(eps, 0.0f));
    float hD = getElevationCPU(p - glm::vec2(0.0f, eps));
    float hU = getElevationCPU(p + glm::vec2(0.0f, eps));
    return glm::normalize(glm::vec3(hL - hR, 2.0f * eps, hD - hU));
}

unsigned int generateProceduralMarsDetailTexture() {
    const int texSize = 1024;
    std::vector<unsigned char> pixels(texSize * texSize * 4);

    auto tileHash = [](int x, int y, int period, unsigned int seed) -> float {
        unsigned int ux = static_cast<unsigned int>((x % period + period) % period);
        unsigned int uy = static_cast<unsigned int>((y % period + period) % period);
        unsigned int h = ux * 374761393u + uy * 668265263u + seed * 1442695041u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return static_cast<float>(h & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
    };

    auto tileNoise = [&](float fx, float fy, int period, unsigned int seed) -> float {
        int ix = static_cast<int>(std::floor(fx));
        int iy = static_cast<int>(std::floor(fy));
        float tx = fx - ix;
        float ty = fy - iy;
        float u = tx * tx * (3.0f - 2.0f * tx);
        float v = ty * ty * (3.0f - 2.0f * ty);
        float n00 = tileHash(ix,     iy,     period, seed);
        float n10 = tileHash(ix + 1, iy,     period, seed);
        float n01 = tileHash(ix,     iy + 1, period, seed);
        float n11 = tileHash(ix + 1, iy + 1, period, seed);
        return glm::mix(glm::mix(n00, n10, u), glm::mix(n01, n11, u), v);
    };

    for (int y = 0; y < texSize; ++y) {
        for (int x = 0; x < texSize; ++x) {
            float u = static_cast<float>(x) / texSize;
            float v = static_cast<float>(y) / texSize;

            float soil = tileNoise(u * 16.0f,  v * 16.0f,  16,  11u) * 0.50f
                       + tileNoise(u * 32.0f,  v * 32.0f,  32,  23u) * 0.30f
                       + tileNoise(u * 64.0f,  v * 64.0f,  64,  37u) * 0.20f;

            float p1 = tileNoise(u * 96.0f,  v * 96.0f,  96,  53u);
            float p2 = tileNoise(u * 192.0f, v * 192.0f, 192, 71u);
            float pebbles = glm::smoothstep(0.35f, 0.85f, p1 * 0.65f + p2 * 0.35f);

            float c1 = 1.0f - std::abs(tileNoise(u * 24.0f, v * 24.0f, 24, 97u) * 2.0f - 1.0f);
            float c2 = 1.0f - std::abs(tileNoise(u * 48.0f, v * 48.0f, 48, 131u) * 2.0f - 1.0f);
            float cracks = std::pow(c1 * 0.65f + c2 * 0.35f, 2.0f);

            float microSlope = tileNoise(u * 128.0f, v * 128.0f, 128, 173u);

            size_t idx = static_cast<size_t>((y * texSize + x) * 4);
            pixels[idx + 0] = static_cast<unsigned char>(std::clamp(soil * 255.0f,       0.0f, 255.0f));
            pixels[idx + 1] = static_cast<unsigned char>(std::clamp(pebbles * 255.0f,    0.0f, 255.0f));
            pixels[idx + 2] = static_cast<unsigned char>(std::clamp(cracks * 255.0f,     0.0f, 255.0f));
            pixels[idx + 3] = static_cast<unsigned char>(std::clamp(microSlope * 255.0f, 0.0f, 255.0f));
        }
    }

    unsigned int texID = 0;
    glGenTextures(1, &texID);
    glBindTexture(GL_TEXTURE_2D, texID);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, texSize, texSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    return texID;
}

void buildPrebakedTerrainVBO(unsigned int terrainVBO, unsigned int terrainEBO,
                             std::vector<float>& vertices, std::vector<unsigned int>& indices,
                             int gridSize, float gridSpacing, bool buildIndices) {
    gTerrainGridSize    = gridSize;
    gTerrainGridSpacing = gridSpacing;
    gBakedGridHeights.resize(gridSize * gridSize);

    vertices.clear();
    vertices.reserve(gridSize * gridSize * 8);

    for (int z = 0; z < gridSize; ++z) {
        for (int x = 0; x < gridSize; ++x) {
            float wx = (x - (gridSize / 2.0f)) * gridSpacing;
            float wz = (z - (gridSize / 2.0f)) * gridSpacing;
            float rimMask  = 0.0f;
            float bowlDust = 0.0f;
            float wy = getElevationCPU(glm::vec2(wx, wz), &rimMask, &bowlDust);
            glm::vec3 n = getSurfaceNormalCPU(glm::vec2(wx, wz));

            gBakedGridHeights[z * gridSize + x] = wy;

            vertices.push_back(wx);
            vertices.push_back(wy);
            vertices.push_back(wz);
            vertices.push_back(n.x);
            vertices.push_back(n.y);
            vertices.push_back(n.z);
            vertices.push_back(rimMask);
            vertices.push_back(bowlDust);
        }
    }

    glBindBuffer(GL_ARRAY_BUFFER, terrainVBO);
    glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(float), vertices.data(), GL_STATIC_DRAW);

    if (buildIndices) {
        indices.clear();
        indices.reserve((gridSize - 1) * (gridSize - 1) * 6);
        for (int z = 0; z < gridSize - 1; ++z) {
            for (int x = 0; x < gridSize - 1; ++x) {
                int topLeft     = (z * gridSize) + x;
                int topRight    = topLeft + 1;
                int bottomLeft  = ((z + 1) * gridSize) + x;
                int bottomRight = bottomLeft + 1;

                indices.push_back(topLeft);
                indices.push_back(bottomLeft);
                indices.push_back(topRight);
                indices.push_back(topRight);
                indices.push_back(bottomLeft);
                indices.push_back(bottomRight);
            }
        }
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, terrainEBO);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, indices.size() * sizeof(unsigned int), indices.data(), GL_STATIC_DRAW);
    }
}

// ============================================================================
// 5. SIMULATION, TERRAMECHANICS & ROLLOVER PHYSICS STATE
// ============================================================================
enum CameraMode {
    CAM_ORBIT_FOLLOW = 0,
    CAM_FREE_FLY     = 1,
    CAM_MAST_POV     = 2
};

CameraMode currentCameraMode = CAM_ORBIT_FOLLOW;
bool cursorUnlockedForUI     = false; // Toggle with TAB or M key
bool showTelemetryWindow     = true;  // Toggle with I key to show/hide information chart
bool showImGuiDemoWindow     = false;
bool benchSpinWheelsInPlace  = false;

// Free-Fly & Orbit Camera State
glm::vec3 cameraPos   = glm::vec3(0.0f, 6.0f, 9.0f);
glm::vec3 cameraFront = glm::vec3(0.0f, -0.25f, -1.0f);
glm::vec3 cameraUp    = glm::vec3(0.0f, 1.0f, 0.0f);
float orbitDistance   = 6.8f;

// Timing
float deltaTime = 0.0f;
float lastFrame = 0.0f;

// Rover Drive & Terramechanics Physics State
const float MARS_GRAVITY = 3.721f;   // m/s^2 on Mars (Perseverance mass = 1025 kg)
float roverX             = 0.0f;
float roverZ             = 0.0f;
float roverYaw           = 0.0f;
float roverVelocity      = 0.0f;     // Longitudinal ground speed (m/s)
float lateralSlideVel    = 0.0f;     // Sideways downhill slip velocity on steep slopes (m/s)
float maxDriveSpeed      = 3.8f;     // Flat-ground max speed (m/s)
float driveAcceleration  = 6.2f;     // Motor drive acceleration (m/s^2)
float driveDrag          = 3.8f;     // Rolling resistance on regolith
float slopeGravityScale  = 2.2f;     // Amplifies Martian slope gravity feel for crater climbing
float wheelSlipRatio     = 0.0f;     // 0.0 = full grip, 0.85 = spinning in loose crater sand
float maxSteerAngleDeg   = 28.0f;
float roverSteerAngle    = 0.0f;
float wheelRotationRad   = 0.0f;
float wheelSpinSpeedMul  = 1.6f;
float totalOdometryM     = 0.0f;
bool  parkingBrakeOn     = false;    // Toggle with SPACE key

// Chassis Suspension & Rollover / Tip-Over Dynamics State
float smoothedChassisY    = 0.0f;
float smoothedPitchRad    = 0.0f;    // Terrain-following pitch
float smoothedRollRad     = 0.0f;    // Terrain-following roll
float suspensionStiffness = 14.0f;
bool  chassisInitialized  = false;

// Dynamic Center-of-Gravity Tip-Over & Flip State
float criticalTiltDeg     = 36.0f;   // Slope angle where uphill wheels unload and rover begins tipping!
float dynamicTipRollRad   = 0.0f;    // Extra overturning roll angle when tipping/flipped
float dynamicTipPitchRad  = 0.0f;    // Extra overturning pitch angle when tipping/flipped
float tipRollAngularVel   = 0.0f;    // Rollover angular velocity (rad/s)
float tipPitchAngularVel  = 0.0f;    // Pitch-over angular velocity (rad/s)
float totalSlopeDeg       = 0.0f;    // Current combined tilt angle (deg)
float stabilityMarginPct  = 100.0f;  // 100% = level ground, 0% = tipping over!
bool  isRoverTipping      = false;
bool  isRoverFlipped      = false;
bool  isRecoveringUpright = false;   // Smooth animated righting when R is pressed
std::array<float, 6> wheelLoadNewtons = { 635.0f, 635.0f, 635.0f, 635.0f, 635.0f, 635.0f };
std::array<bool, 6>  wheelLiftedOff   = { false, false, false, false, false, false };

// Environment & Lighting Controls
float sunElevationDeg = 35.0f;
float sunAzimuthDeg   = 48.0f;
float dustDensity     = 1.0f;

// Mouse Input State
bool  firstMouse = true;
float yaw        = -90.0f;
float pitch      = -20.0f;
float lastX      = 1280.0f / 2.0f;
float lastY      = 720.0f / 2.0f;

void recoverRoverUpright() {
    isRecoveringUpright = true;
    isRoverFlipped      = false;
    isRoverTipping      = false;
    tipRollAngularVel   = 0.0f;
    tipPitchAngularVel  = 0.0f;
    roverVelocity       = 0.0f;
    lateralSlideVel     = 0.0f;
}

void framebuffer_size_callback(GLFWwindow* window, int width, int height) {
    glViewport(0, 0, width, height);
}

void key_callback(GLFWwindow* window, int key, int scancode, int action, int mods) {
    if (action == GLFW_PRESS) {
        if (key == GLFW_KEY_ESCAPE) {
            glfwSetWindowShouldClose(window, true);
        }
        // Press I to show or hide the Telemetry Information Chart for a clear view
        if (key == GLFW_KEY_I) {
            showTelemetryWindow = !showTelemetryWindow;
        }
        if (key == GLFW_KEY_TAB || key == GLFW_KEY_M) {
            cursorUnlockedForUI = !cursorUnlockedForUI;
            glfwSetInputMode(window, GLFW_CURSOR, cursorUnlockedForUI ? GLFW_CURSOR_NORMAL : GLFW_CURSOR_DISABLED);
            firstMouse = true;
        }
        if (key == GLFW_KEY_C) {
            currentCameraMode = static_cast<CameraMode>((currentCameraMode + 1) % 3);
        }
        if (key == GLFW_KEY_SPACE) {
            parkingBrakeOn = !parkingBrakeOn;
        }
        if (key == GLFW_KEY_R) {
            recoverRoverUpright();
        }
    }
}

void scroll_callback(GLFWwindow* window, double xoffset, double yoffset) {
    if (cursorUnlockedForUI) return;
    orbitDistance = std::clamp(orbitDistance - static_cast<float>(yoffset) * 0.6f, 2.5f, 25.0f);
}

void mouse_callback(GLFWwindow* window, double xposIn, double yposIn) {
    if (cursorUnlockedForUI) return;

    float xpos = static_cast<float>(xposIn);
    float ypos = static_cast<float>(yposIn);

    if (firstMouse) {
        lastX = xpos;
        lastY = ypos;
        firstMouse = false;
    }

    float xoffset = (xpos - lastX) * 0.12f;
    float yoffset = (lastY - ypos) * 0.12f;
    lastX = xpos;
    lastY = ypos;

    yaw   += xoffset;
    pitch  = std::clamp(pitch + yoffset, -85.0f, 85.0f);

    glm::vec3 front;
    front.x = std::cos(glm::radians(yaw)) * std::cos(glm::radians(pitch));
    front.y = std::sin(glm::radians(pitch));
    front.z = std::sin(glm::radians(yaw)) * std::cos(glm::radians(pitch));
    cameraFront = glm::normalize(front);
}

void processInputAndTerramechanics(GLFWwindow *window, float wheelRadius) {
    // 1. Read Throttle & Steering Input (Disabled if Rover is Flipped on its side)
    float throttleInput = 0.0f;
    if (!isRoverFlipped && !parkingBrakeOn) {
        if (glfwGetKey(window, GLFW_KEY_UP) == GLFW_PRESS)   throttleInput += 1.0f;
        if (glfwGetKey(window, GLFW_KEY_DOWN) == GLFW_PRESS) throttleInput -= 1.0f;
    }

    float targetSteer = 0.0f;
    float maxSteerRad = glm::radians(maxSteerAngleDeg);
    if (!isRoverFlipped) {
        if (glfwGetKey(window, GLFW_KEY_LEFT) == GLFW_PRESS)  targetSteer =  maxSteerRad;
        if (glfwGetKey(window, GLFW_KEY_RIGHT) == GLFW_PRESS) targetSteer = -maxSteerRad;
    }
    roverSteerAngle = glm::mix(roverSteerAngle, targetSteer, std::min(1.0f, 10.0f * deltaTime));

    // 2. Calculate Uphill/Downhill Slope Gravity & Loose Regolith Wheel Slip
    float pitchSin = std::sin(smoothedPitchRad);
    float rollSin  = std::sin(smoothedRollRad);

    bool climbingAgainstGravity = (throttleInput * pitchSin > 0.02f);
    if (climbingAgainstGravity && totalSlopeDeg > 14.0f) {
        float targetSlip = std::clamp((totalSlopeDeg - 14.0f) / (criticalTiltDeg - 8.0f), 0.0f, 0.82f);
        wheelSlipRatio = glm::mix(wheelSlipRatio, targetSlip, std::min(1.0f, 6.0f * deltaTime));
    } else {
        wheelSlipRatio = glm::mix(wheelSlipRatio, 0.0f, std::min(1.0f, 8.0f * deltaTime));
    }

    float tractionEfficiency = 1.0f - wheelSlipRatio * 0.68f;
    float motorAccel         = throttleInput * driveAcceleration * tractionEfficiency;
    float gravityLongAccel   = -MARS_GRAVITY * slopeGravityScale * pitchSin;

    if (parkingBrakeOn) {
        if (totalSlopeDeg > criticalTiltDeg) {
            roverVelocity += gravityLongAccel * 0.4f * deltaTime;
        } else {
            roverVelocity *= std::exp(-15.0f * deltaTime);
            if (std::abs(roverVelocity) < 0.02f) roverVelocity = 0.0f;
        }
    } else if (isRoverFlipped) {
        roverVelocity += gravityLongAccel * 0.25f * deltaTime;
        roverVelocity *= std::exp(-4.5f * deltaTime);
    } else {
        roverVelocity += (motorAccel + gravityLongAccel) * deltaTime;

        if (std::abs(throttleInput) < 0.01f) {
            roverVelocity *= std::exp(-driveDrag * deltaTime);
            if (std::abs(roverVelocity) < 0.02f && std::abs(gravityLongAccel) < 0.45f) {
                roverVelocity = 0.0f;
            }
        }
    }

    float uphillPenaltyFactor = (roverVelocity > 0.0f && pitchSin > 0.0f)
        ? std::clamp(1.0f - pitchSin * 1.15f, 0.22f, 1.0f)
        : ((roverVelocity < 0.0f && pitchSin < 0.0f) ? std::clamp(1.0f + pitchSin * 1.15f, 0.22f, 1.0f) : 1.18f);

    float effectiveMaxSpeed = maxDriveSpeed * uphillPenaltyFactor;
    roverVelocity = std::clamp(roverVelocity, -effectiveMaxSpeed * 0.75f, effectiveMaxSpeed);

    // 3. Lateral Downhill Side-Slip on Steep Side-Slopes (|Roll| > 22 deg)
    if (!isRoverFlipped && std::abs(glm::degrees(smoothedRollRad)) > 22.0f) {
        float sideGravityAccel = -MARS_GRAVITY * slopeGravityScale * 0.55f * rollSin;
        lateralSlideVel += sideGravityAccel * deltaTime;
        lateralSlideVel *= std::exp(-3.5f * deltaTime);
    } else {
        lateralSlideVel *= std::exp(-6.5f * deltaTime);
        if (std::abs(lateralSlideVel) < 0.01f) lateralSlideVel = 0.0f;
    }

    // 4. Advance Rover World Position
    float stepFwd  = roverVelocity * deltaTime;
    float stepSide = lateralSlideVel * deltaTime;

    roverX += (-std::sin(roverYaw) * stepFwd) + ( std::cos(roverYaw) * stepSide);
    roverZ += (-std::cos(roverYaw) * stepFwd) + (-std::sin(roverYaw) * stepSide);
    totalOdometryM += std::abs(stepFwd);

    // 5. Corner Wheel Steering & Spot-Turn Rotation
    float turnRate = 0.0f;
    if (!isRoverFlipped && std::abs(roverSteerAngle) > 0.005f) {
        turnRate = (std::abs(roverVelocity) > 0.15f)
            ? (roverVelocity / 2.2f) * std::tan(roverSteerAngle)
            : (roverSteerAngle / maxSteerRad) * 1.15f;
        roverYaw += turnRate * deltaTime;
        if (std::abs(roverVelocity) <= 0.15f) {
            wheelRotationRad += (turnRate * 1.1f * deltaTime) / std::max(0.15f, wheelRadius) * wheelSpinSpeedMul;
        }
    }

    // 6. Wheel Spin
    float motorWheelSpeed = (std::abs(throttleInput) > 0.01f)
        ? glm::mix(roverVelocity, throttleInput * maxDriveSpeed * 0.75f, wheelSlipRatio)
        : roverVelocity;
    wheelRotationRad += (motorWheelSpeed * deltaTime / std::max(0.15f, wheelRadius)) * wheelSpinSpeedMul;

    if (benchSpinWheelsInPlace) {
        wheelRotationRad += 4.5f * deltaTime * wheelSpinSpeedMul;
    }

    // 7. Free-Fly Camera Movement
    if (currentCameraMode == CAM_FREE_FLY) {
        float camSpeed = 14.0f * deltaTime;
        if (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS) camSpeed *= 2.5f;
        glm::vec3 rightVec = glm::normalize(glm::cross(cameraFront, cameraUp));
        if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS) cameraPos += camSpeed * cameraFront;
        if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS) cameraPos -= camSpeed * cameraFront;
        if (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS) cameraPos -= rightVec * camSpeed;
        if (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS) cameraPos += rightVec * camSpeed;
        if (glfwGetKey(window, GLFW_KEY_E) == GLFW_PRESS) cameraPos += camSpeed * cameraUp;
        if (glfwGetKey(window, GLFW_KEY_Q) == GLFW_PRESS) cameraPos -= camSpeed * cameraUp;
    }
}

unsigned int compileShaderProgram(const char* vsSrc, const char* fsSrc, const char* label) {
    auto compileStage = [&](GLenum type, const char* src) {
        unsigned int shader = glCreateShader(type);
        glShaderSource(shader, 1, &src, NULL);
        glCompileShader(shader);
        int success = 0;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
        if (!success) {
            char infoLog[1024];
            glGetShaderInfoLog(shader, 1024, NULL, infoLog);
            std::cerr << "[Shader Error - " << label << "]: " << infoLog << std::endl;
        }
        return shader;
    };

    unsigned int vs = compileStage(GL_VERTEX_SHADER, vsSrc);
    unsigned int fs = compileStage(GL_FRAGMENT_SHADER, fsSrc);
    unsigned int prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    return prog;
}

int main() {
    if (!glfwInit()) {
        std::cerr << "Failed to initialize GLFW" << std::endl;
        return -1;
    }

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
    glfwWindowHint(GLFW_COCOA_RETINA_FRAMEBUFFER, GL_TRUE);

    GLFWwindow* window = glfwCreateWindow(1280, 720, "Mars Perseverance Rover - Jezero Crater & Terramechanics Simulator", NULL, NULL);
    if (!window) {
        std::cerr << "Failed to create GLFW window" << std::endl;
        glfwTerminate();
        return -1;
    }

    glfwMakeContextCurrent(window);
    glfwSetFramebufferSizeCallback(window, framebuffer_size_callback);
    glfwSetCursorPosCallback(window, mouse_callback);
    glfwSetScrollCallback(window, scroll_callback);
    glfwSetKeyCallback(window, key_callback);
    glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
    glfwSwapInterval(1);

    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)) {
        std::cerr << "Failed to initialize GLAD" << std::endl;
        return -1;
    }

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);

    // 2. Compile Shaders
    unsigned int skyShaderProgram     = compileShaderProgram(skyVertexShaderSource, skyFragmentShaderSource, "SkyDome");
    unsigned int terrainShaderProgram = compileShaderProgram(terrainVertexShaderSource, terrainFragmentShaderSource, "Terrain");
    unsigned int roverShaderProgram   = compileShaderProgram(roverVertexShaderSource, roverFragmentShaderSource, "RoverPBR");

    // 3. Setup Fullscreen Quad VAO for Procedural Martian Sky Dome
    float skyQuadVertices[] = {
        -1.0f,  1.0f,
        -1.0f, -1.0f,
         1.0f, -1.0f,
        -1.0f,  1.0f,
         1.0f, -1.0f,
         1.0f,  1.0f
    };
    unsigned int skyVAO, skyVBO;
    glGenVertexArrays(1, &skyVAO);
    glGenBuffers(1, &skyVBO);
    glBindVertexArray(skyVAO);
    glBindBuffer(GL_ARRAY_BUFFER, skyVBO);
    glBufferData(GL_ARRAY_BUFFER, sizeof(skyQuadVertices), skyQuadVertices, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), (void*)0);
    glBindVertexArray(0);

    // 4. Setup Dear ImGui Context & Custom Martian Telemetry Theme
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); (void)io;
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 6.0f;
    style.FrameRounding  = 4.0f;
    style.Colors[ImGuiCol_TitleBgActive] = ImVec4(0.55f, 0.35f, 0.22f, 1.0f);
    style.Colors[ImGuiCol_Header]        = ImVec4(0.48f, 0.30f, 0.20f, 0.75f);
    style.Colors[ImGuiCol_SliderGrab]    = ImVec4(0.75f, 0.50f, 0.32f, 1.0f);

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 410 core");

    // 5. Pre-Bake Jezero Crater Terrain Grid (420x420 @ 1.5m spacing = 630m x 630m high-detail basin)
    std::vector<float> vertices;
    std::vector<unsigned int> indices;
    int gridSize = 420;
    float gridSpacing = 1.5f;

    unsigned int terrainVAO, terrainVBO, terrainEBO;
    glGenVertexArrays(1, &terrainVAO);
    glGenBuffers(1, &terrainVBO);
    glGenBuffers(1, &terrainEBO);

    glBindVertexArray(terrainVAO);
    buildPrebakedTerrainVBO(terrainVBO, terrainEBO, vertices, indices, gridSize, gridSpacing, true);

    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)(6 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glBindVertexArray(0);

    // 6. Synthesize High-Resolution 1024x1024 Martian Regolith, Pebble & Basalt Detail Texture
    unsigned int detailTexture = generateProceduralMarsDetailTexture();

    // Optional external mars.jpg texture
    unsigned int terrainTexture = 0;
    bool hasExternalMarsTex = false;
    int texW = 0, texH = 0, texC = 0;
    stbi_set_flip_vertically_on_load(true);
    unsigned char* texData = stbi_load("mars.jpg", &texW, &texH, &texC, 0);
    if (!texData) {
        texData = stbi_load("../mars.jpg", &texW, &texH, &texC, 0);
    }
    if (texData) {
        glGenTextures(1, &terrainTexture);
        glBindTexture(GL_TEXTURE_2D, terrainTexture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        GLenum fmt = (texC == 4) ? GL_RGBA : GL_RGB;
        glTexImage2D(GL_TEXTURE_2D, 0, fmt, texW, texH, 0, fmt, GL_UNSIGNED_BYTE, texData);
        glGenerateMipmap(GL_TEXTURE_2D);
        stbi_image_free(texData);
        hasExternalMarsTex = true;
    }

    // 7. Load Perseverance Model
    Model roverModel("models/Perseverance.glb");

    // Precompute 14 3D Hull Collision Points in Rover-Root Space (6 wheel bottoms + 8 upper chassis corners)
    std::array<glm::vec3, 14> roverHullPoints;
    for (int i = 0; i < 6; ++i) {
        float wBotY = roverModel.wheelSpecs[i].valid
            ? roverModel.wheelSpecs[i].bottomY
            : (roverModel.wheelCentersModelSpace[i].y - roverModel.detectedWheelRadius);
        roverHullPoints[i] = glm::vec3(roverModel.wheelCentersModelSpace[i].x, wBotY, roverModel.wheelCentersModelSpace[i].z);
    }
    glm::vec3 bMin = roverModel.modelBoundsMin;
    glm::vec3 bMax = roverModel.modelBoundsMax;
    float hxMin = bMin.x * 0.92f, hxMax = bMax.x * 0.92f;
    float hyMin = bMin.y + roverModel.modelDimensions.y * 0.28f;
    float hyMax = bMin.y + roverModel.modelDimensions.y * 0.78f;
    float hzMin = bMin.z * 0.88f, hzMax = bMax.z * 0.88f;
    roverHullPoints[6]  = glm::vec3(hxMin, hyMin, hzMin);
    roverHullPoints[7]  = glm::vec3(hxMax, hyMin, hzMin);
    roverHullPoints[8]  = glm::vec3(hxMin, hyMin, hzMax);
    roverHullPoints[9]  = glm::vec3(hxMax, hyMin, hzMax);
    roverHullPoints[10] = glm::vec3(hxMin, hyMax, hzMin);
    roverHullPoints[11] = glm::vec3(hxMax, hyMax, hzMin);
    roverHullPoints[12] = glm::vec3(hxMin, hyMax, hzMax);
    roverHullPoints[13] = glm::vec3(hxMax, hyMax, hzMax);

    const char* wheelNames[6] = {
        "FL (Front-Left)", "FR (Front-Right)",
        "ML (Mid-Left)",   "MR (Mid-Right)",
        "RL (Rear-Left)",  "RR (Rear-Right)"
    };

    // Main Render Loop
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        float currentFrame = static_cast<float>(glfwGetTime());
        deltaTime = std::min(0.05f, currentFrame - lastFrame);
        lastFrame = currentFrame;

        processInputAndTerramechanics(window, roverModel.detectedWheelRadius);

        // ====================================================================
        // 6-WHEEL ROCKER-BOGIE GROUND CONTACT, WEIGHT TRANSFER & ROLLOVER PHYSICS
        // ====================================================================
        float cosYaw = std::cos(roverYaw);
        float sinYaw = std::sin(roverYaw);

        std::array<float, 6> wheelTerrainHeights;
        float avgTerrainHeight = 0.0f;

        for (int i = 0; i < 6; ++i) {
            float wx = roverModel.wheelCentersModelSpace[i].x;
            float wz = roverModel.wheelCentersModelSpace[i].z;

            float worldX = roverX + wx * cosYaw + wz * sinYaw;
            float worldZ = roverZ - wx * sinYaw + wz * cosYaw;

            // Sample exact barycentric height on the rendered OpenGL triangle!
            wheelTerrainHeights[i] = getRenderedMeshHeightCPU(glm::vec2(worldX, worldZ));
            avgTerrainHeight      += wheelTerrainHeights[i];
        }
        avgTerrainHeight /= 6.0f;

        float frontAvg = (wheelTerrainHeights[0] + wheelTerrainHeights[1]) * 0.5f;
        float rearAvg  = (wheelTerrainHeights[4] + wheelTerrainHeights[5]) * 0.5f;
        float wheelbaseZ = std::max(1.0f, std::abs(roverModel.wheelCentersModelSpace[4].z - roverModel.wheelCentersModelSpace[0].z));
        float targetPitchRad = std::atan2(frontAvg - rearAvg, wheelbaseZ);

        float leftAvg  = (wheelTerrainHeights[0] + wheelTerrainHeights[2] + wheelTerrainHeights[4]) / 3.0f;
        float rightAvg = (wheelTerrainHeights[1] + wheelTerrainHeights[3] + wheelTerrainHeights[5]) / 3.0f;
        float trackWidthX = std::max(1.0f, std::abs(roverModel.wheelCentersModelSpace[1].x - roverModel.wheelCentersModelSpace[0].x));
        float targetRollRad = std::atan2(rightAvg - leftAvg, trackWidthX);

        if (!chassisInitialized) {
            smoothedChassisY   = avgTerrainHeight;
            smoothedPitchRad   = targetPitchRad;
            smoothedRollRad    = targetRollRad;
            chassisInitialized = true;
        } else {
            float alpha = std::min(1.0f, suspensionStiffness * deltaTime);
            smoothedChassisY = glm::mix(smoothedChassisY, avgTerrainHeight, alpha);
            smoothedPitchRad = glm::mix(smoothedPitchRad, targetPitchRad, alpha);
            smoothedRollRad  = glm::mix(smoothedRollRad, targetRollRad, alpha);
        }

        // Smooth animated self-righting recovery when [R] is pressed
        if (isRecoveringUpright) {
            dynamicTipRollRad  = glm::mix(dynamicTipRollRad,  0.0f, std::min(1.0f, 7.5f * deltaTime));
            dynamicTipPitchRad = glm::mix(dynamicTipPitchRad, 0.0f, std::min(1.0f, 7.5f * deltaTime));
            if (std::abs(dynamicTipRollRad) < 0.01f && std::abs(dynamicTipPitchRad) < 0.01f) {
                dynamicTipRollRad   = 0.0f;
                dynamicTipPitchRad  = 0.0f;
                isRecoveringUpright = false;
            }
        }

        // Compute Center-of-Gravity Stability Margin & Rollover / Tip-Over Torque
        float effectiveRollRad  = smoothedRollRad  + dynamicTipRollRad;
        float effectivePitchRad = smoothedPitchRad + dynamicTipPitchRad;
        float cosCombinedTilt   = std::cos(effectivePitchRad) * std::cos(effectiveRollRad);
        totalSlopeDeg           = glm::degrees(std::acos(std::clamp(cosCombinedTilt, -1.0f, 1.0f)));

        float critRad = glm::radians(criticalTiltDeg);
        stabilityMarginPct = std::clamp((1.0f - (totalSlopeDeg / criticalTiltDeg)) * 100.0f, 0.0f, 100.0f);

        float centrifugalRollEffect = (roverVelocity * roverVelocity * std::tan(roverSteerAngle) / 2.2f) * 0.06f;
        float netRollStress  = effectiveRollRad - centrifugalRollEffect;
        float netPitchStress = effectivePitchRad;

        const float maxSideRestRad = glm::radians(78.0f);

        if (!isRecoveringUpright && (std::abs(netRollStress) > critRad || std::abs(netPitchStress) > critRad * 1.12f || isRoverFlipped)) {
            isRoverTipping = true;

            if (std::abs(netRollStress) > critRad || isRoverFlipped) {
                float rollSign = (netRollStress >= 0.0f) ? 1.0f : -1.0f;
                tipRollAngularVel += rollSign * 2.8f * deltaTime;
                dynamicTipRollRad += tipRollAngularVel * deltaTime;

                if (std::abs(dynamicTipRollRad) >= maxSideRestRad) {
                    dynamicTipRollRad = (dynamicTipRollRad >= 0.0f) ? maxSideRestRad : -maxSideRestRad;
                    tipRollAngularVel = -tipRollAngularVel * 0.22f;
                    if (std::abs(tipRollAngularVel) < 0.15f) tipRollAngularVel = 0.0f;
                    isRoverFlipped = true;
                }
            }

            if (std::abs(netPitchStress) > critRad * 1.12f) {
                float pitchSign = (netPitchStress >= 0.0f) ? 1.0f : -1.0f;
                tipPitchAngularVel += pitchSign * 2.2f * deltaTime;
                dynamicTipPitchRad += tipPitchAngularVel * deltaTime;

                if (std::abs(dynamicTipPitchRad) >= maxSideRestRad) {
                    dynamicTipPitchRad = (dynamicTipPitchRad >= 0.0f) ? maxSideRestRad : -maxSideRestRad;
                    tipPitchAngularVel = -tipPitchAngularVel * 0.22f;
                    if (std::abs(tipPitchAngularVel) < 0.15f) tipPitchAngularVel = 0.0f;
                    isRoverFlipped = true;
                }
            }
        } else if (!isRecoveringUpright) {
            isRoverTipping     = false;
            tipRollAngularVel  *= std::exp(-8.0f * deltaTime);
            tipPitchAngularVel *= std::exp(-8.0f * deltaTime);
            dynamicTipRollRad  = glm::mix(dynamicTipRollRad,  0.0f, std::min(1.0f, 6.0f * deltaTime));
            dynamicTipPitchRad = glm::mix(dynamicTipPitchRad, 0.0f, std::min(1.0f, 6.0f * deltaTime));
        }

        effectiveRollRad  = smoothedRollRad  + dynamicTipRollRad;
        effectivePitchRad = smoothedPitchRad + dynamicTipPitchRad;

        // ====================================================================
        // ASSEMBLE ROVER ORIENTATION & EXACT 3D CLOSED-FORM WHEEL CONTACT SOLVER
        // ====================================================================
        glm::mat4 rotOnly = glm::mat4(1.0f);
        rotOnly = glm::rotate(rotOnly, roverYaw,          glm::vec3(0.0f, 1.0f, 0.0f));
        rotOnly = glm::rotate(rotOnly, effectivePitchRad, glm::vec3(1.0f, 0.0f, 0.0f));
        rotOnly = glm::rotate(rotOnly, effectiveRollRad,  glm::vec3(0.0f, 0.0f, 1.0f));

        float renderChassisY = smoothedChassisY + roverModel.groundClearanceOffset;

        // Only apply the 14-point hull terrain floor constraint when actively tipping over!
        if (std::abs(dynamicTipRollRad) > 0.008f || std::abs(dynamicTipPitchRad) > 0.008f) {
            float minRequiredY = renderChassisY;
            for (const auto& localPt : roverHullPoints) {
                glm::vec3 rotatedOffset = glm::vec3(rotOnly * glm::vec4(localPt, 1.0f));
                float groundAtPt = getRenderedMeshHeightCPU(glm::vec2(roverX + rotatedOffset.x, roverZ + rotatedOffset.z));
                minRequiredY = std::max(minRequiredY, groundAtPt - rotatedOffset.y);
            }
            renderChassisY = minRequiredY;
        }

        glm::mat4 roverModelMatrix = glm::translate(glm::mat4(1.0f), glm::vec3(roverX, renderChassisY, roverZ)) * rotOnly;

        // World-space direction of the rover's local +Y suspension travel axis:
        glm::vec3 upRoverWorld = glm::vec3(rotOnly * glm::vec4(0.0f, 1.0f, 0.0f, 0.0f));
        float upY = std::max(0.35f, upRoverWorld.y);

        std::vector<float> wheelOffsetsRelative(6, 0.0f);
        std::array<glm::vec3, 6> wheelWorldPos;
        const float baseWheelLoadN      = (1025.0f * MARS_GRAVITY) / 6.0f;
        const float maxSuspensionDroopM = 0.35f;

        float tipSuppression = 1.0f - glm::smoothstep(glm::radians(8.0f), glm::radians(45.0f),
                                                      std::max(std::abs(dynamicTipRollRad), std::abs(dynamicTipPitchRad)));

        for (int i = 0; i < 6; ++i) {
            float wx = roverModel.wheelCentersModelSpace[i].x;
            float wz = roverModel.wheelCentersModelSpace[i].z;
            float wBottomLocalY = roverModel.wheelSpecs[i].valid
                ? roverModel.wheelSpecs[i].bottomY
                : (roverModel.wheelCentersModelSpace[i].y - roverModel.detectedWheelRadius);

            // Exact world position of wheel i's lowest tire point at dy = 0:
            glm::vec3 bindBottomLocal(wx, wBottomLocalY, wz);
            glm::vec3 bindBottomWorld = glm::vec3(roverModelMatrix * glm::vec4(bindBottomLocal, 1.0f));

            // 2-step exact fixed-point solver: finds dy along upRoverWorld so the tire's bottom vertex
            // sits flush on the exact rendered OpenGL triangle at (wPos.x, wPos.z)!
            float dy = 0.0f;
            float exactTriGroundY = wheelTerrainHeights[i];
            for (int iter = 0; iter < 2; ++iter) {
                glm::vec3 wPos = bindBottomWorld + dy * upRoverWorld;
                exactTriGroundY = getRenderedMeshHeightCPU(glm::vec2(wPos.x, wPos.z));
                // 3mm tire tread contact impression so cleats never hover above the triangle
                dy = ((exactTriGroundY - 0.003f) - bindBottomWorld.y) / upY;
            }
            wheelTerrainHeights[i] = exactTriGroundY;

            // Weight transfer calculation
            float latShift   = (wx / (0.5f * trackWidthX)) * std::sin(effectiveRollRad) * 1.35f;
            float longShift  = (-wz / (0.5f * wheelbaseZ)) * std::sin(effectivePitchRad) * 1.15f;
            float loadFactor = std::clamp(1.0f - latShift - longShift, 0.0f, 2.4f) * tipSuppression;
            wheelLoadNewtons[i] = baseWheelLoadN * loadFactor;

            float desiredTravel = dy * tipSuppression;

            if (desiredTravel < -maxSuspensionDroopM || wheelLoadNewtons[i] < 20.0f) {
                wheelOffsetsRelative[i] = std::max(desiredTravel, -maxSuspensionDroopM) * tipSuppression;
                wheelLiftedOff[i]       = true;
            } else {
                wheelOffsetsRelative[i] = std::clamp(desiredTravel, -maxSuspensionDroopM, 0.40f);
                wheelLiftedOff[i]       = false;
            }

            glm::vec3 localWheelCenter = roverModel.wheelCentersModelSpace[i] + glm::vec3(0.0f, wheelOffsetsRelative[i], 0.0f);
            wheelWorldPos[i] = glm::vec3(roverModelMatrix * glm::vec4(localWheelCenter, 1.0f));
        }

        // ====================================================================
        // CAMERA MODES (Orbit Follow, Free Fly, SuperCam Mast POV)
        // ====================================================================
        glm::vec3 roverWorldCenter = glm::vec3(roverX, renderChassisY + 1.0f, roverZ);
        if (currentCameraMode == CAM_ORBIT_FOLLOW) {
            cameraPos = roverWorldCenter - cameraFront * orbitDistance + glm::vec3(0.0f, 0.6f, 0.0f);
        } else if (currentCameraMode == CAM_MAST_POV) {
            glm::vec4 mastLocal(0.30f, 1.85f, -0.75f, 1.0f);
            cameraPos = glm::vec3(roverModelMatrix * mastLocal);
        }

        float groundUnderCam = getRenderedMeshHeightCPU(glm::vec2(cameraPos.x, cameraPos.z));
        if (cameraPos.y < groundUnderCam + 0.65f) {
            cameraPos.y = groundUnderCam + 0.65f;
        }

        int fbWidth = 1280, fbHeight = 720;
        glfwGetFramebufferSize(window, &fbWidth, &fbHeight);
        float aspect = (fbHeight > 0) ? (float)fbWidth / (float)fbHeight : 16.0f / 9.0f;

        glm::mat4 view        = glm::lookAt(cameraPos, cameraPos + cameraFront, cameraUp);
        glm::mat4 projection  = glm::perspective(glm::radians(45.0f), aspect, 0.1f, 1500.0f);
        glm::mat4 invViewProj = glm::inverse(projection * view);

        float elRad = glm::radians(sunElevationDeg);
        float azRad = glm::radians(sunAzimuthDeg);
        glm::vec3 sunDir = glm::normalize(glm::vec3(
            std::cos(elRad) * std::sin(azRad),
            std::sin(elRad),
            std::cos(elRad) * std::cos(azRad)
        ));

        // ====================================================================
        // RENDER PASS 1: NATURAL MARTIAN SKY DOME
        // ====================================================================
        glClearColor(0.76f, 0.63f, 0.51f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        glDepthMask(GL_FALSE);
        glUseProgram(skyShaderProgram);
        glUniformMatrix4fv(glGetUniformLocation(skyShaderProgram, "invViewProj"), 1, GL_FALSE, glm::value_ptr(invViewProj));
        glUniform3fv(glGetUniformLocation(skyShaderProgram, "cameraPos"), 1, glm::value_ptr(cameraPos));
        glUniform3fv(glGetUniformLocation(skyShaderProgram, "sunDir"), 1, glm::value_ptr(sunDir));
        glUniform1f(glGetUniformLocation(skyShaderProgram, "dustDensity"), dustDensity);
        glBindVertexArray(skyVAO);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        glDepthMask(GL_TRUE);

        // ====================================================================
        // RENDER PASS 2: JEZERO CRATER TERRAIN (Multi-Scale Detail Texture)
        // ====================================================================
        glUseProgram(terrainShaderProgram);
        glm::mat4 terrainModel = glm::mat4(1.0f);
        glUniformMatrix4fv(glGetUniformLocation(terrainShaderProgram, "model"), 1, GL_FALSE, glm::value_ptr(terrainModel));
        glUniformMatrix4fv(glGetUniformLocation(terrainShaderProgram, "view"), 1, GL_FALSE, glm::value_ptr(view));
        glUniformMatrix4fv(glGetUniformLocation(terrainShaderProgram, "projection"), 1, GL_FALSE, glm::value_ptr(projection));
        glUniform3fv(glGetUniformLocation(terrainShaderProgram, "cameraPos"), 1, glm::value_ptr(cameraPos));
        glUniform3f(glGetUniformLocation(terrainShaderProgram, "roverPos"), roverX, renderChassisY, roverZ);
        glUniform3fv(glGetUniformLocation(terrainShaderProgram, "wheelWorldPos"), 6, glm::value_ptr(wheelWorldPos[0]));
        glUniform3fv(glGetUniformLocation(terrainShaderProgram, "sunDir"), 1, glm::value_ptr(sunDir));
        glUniform1f(glGetUniformLocation(terrainShaderProgram, "dustDensity"), dustDensity);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, detailTexture);
        glUniform1i(glGetUniformLocation(terrainShaderProgram, "detailTex"), 0);

        glUniform1i(glGetUniformLocation(terrainShaderProgram, "hasExternalMarsTex"), hasExternalMarsTex ? 1 : 0);
        if (hasExternalMarsTex) {
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, terrainTexture);
            glUniform1i(glGetUniformLocation(terrainShaderProgram, "terrainTex"), 1);
        }

        glBindVertexArray(terrainVAO);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(indices.size()), GL_UNSIGNED_INT, 0);

        // ====================================================================
        // RENDER PASS 3: PERSEVERANCE ROVER (Cook-Torrance PBR + Kinematics)
        // ====================================================================
        glUseProgram(roverShaderProgram);
        glUniformMatrix4fv(glGetUniformLocation(roverShaderProgram, "view"), 1, GL_FALSE, glm::value_ptr(view));
        glUniformMatrix4fv(glGetUniformLocation(roverShaderProgram, "projection"), 1, GL_FALSE, glm::value_ptr(projection));
        glUniform3fv(glGetUniformLocation(roverShaderProgram, "cameraPos"), 1, glm::value_ptr(cameraPos));
        glUniform3f(glGetUniformLocation(roverShaderProgram, "roverPos"), roverX, renderChassisY, roverZ);
        glUniform3fv(glGetUniformLocation(roverShaderProgram, "sunDir"), 1, glm::value_ptr(sunDir));
        glUniform1f(glGetUniformLocation(roverShaderProgram, "dustDensity"), dustDensity);

        roverModel.Draw(roverShaderProgram, roverModelMatrix, wheelRotationRad, roverSteerAngle, wheelOffsetsRelative);

        // ====================================================================
        // RENDER PASS 4: DEAR IMGUI TELEMETRY, TERRAMECHANICS & ROLLOVER HUD
        //                (Toggle visibility anytime with the [I] key!)
        // ====================================================================
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        if (showTelemetryWindow) {
            ImGui::SetNextWindowPos(ImVec2(16, 16), ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSize(ImVec2(485, 675), ImGuiCond_FirstUseEver);
            ImGui::Begin("Perseverance Rover Telemetry & Terramechanics", &showTelemetryWindow);

            ImGui::TextColored(ImVec4(0.90f, 0.65f, 0.42f, 1.0f), "JPL / MARS 2020 ROCKER-BOGIE & SLOPE PHYSICS");
            ImGui::Text("[I] Hide/Show UI | [TAB/M] Cursor: %s | [SPACE] Brake | [R] Right",
                        cursorUnlockedForUI ? "UNLOCKED" : "LOCKED");
            ImGui::Text("Performance: %.2f ms/frame (%.1f FPS)", 1000.0f / ImGui::GetIO().Framerate, ImGui::GetIO().Framerate);
            ImGui::Separator();

            if (isRoverFlipped || isRoverTipping) {
                ImGui::TextColored(ImVec4(1.0f, 0.22f, 0.22f, 1.0f), "CRITICAL ALERT: ROVER ROLLOVER / TIPPED ON SIDE!");
                if (ImGui::Button("Fire Recovery Thrusters / Right Rover [Press R]", ImVec2(-1.0f, 28.0f))) {
                    recoverRoverUpright();
                }
            } else if (totalSlopeDeg > criticalTiltDeg * 0.78f) {
                ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.18f, 1.0f),
                                   "CAUTION: EXTREME CRATER SLOPE (%.1f deg) - UPHILL WHEELS UNLOADING!", totalSlopeDeg);
            }

            const char* camModes[] = { "Orbit Follow Camera (Scroll Zoom)", "Free-Fly Camera (WASD + QE)", "SuperCam Mast POV" };
            int camIdx = static_cast<int>(currentCameraMode);
            if (ImGui::Combo("Camera View", &camIdx, camModes, IM_ARRAYSIZE(camModes))) {
                currentCameraMode = static_cast<CameraMode>(camIdx);
            }
            ImGui::Checkbox("Parking Brake [SPACE]", &parkingBrakeOn);
            ImGui::SameLine();
            ImGui::Checkbox("Spin Test", &benchSpinWheelsInPlace);
            ImGui::SameLine();
            ImGui::Checkbox("ImGui Demo", &showImGuiDemoWindow);

            ImGui::Separator();
            ImGui::TextColored(ImVec4(0.85f, 0.75f, 0.55f, 1.0f), "SLOPE PHYSICS, TRACTION & ROLLOVER STABILITY");
            ImGui::Text("World Pos: X = %.2f m, Y = %.2f m, Z = %.2f m | Odometry: %.1f m",
                        roverX, renderChassisY, roverZ, totalOdometryM);
            ImGui::Text("Chassis Pitch: %+.2f deg | Roll: %+.2f deg | Total Tilt: %.1f deg",
                        glm::degrees(effectivePitchRad), glm::degrees(effectiveRollRad), totalSlopeDeg);
            ImGui::Text("Ground Speed: %+.2f m/s | Side-Slip: %+.2f m/s | Wheel Slip: %.0f%%",
                        roverVelocity, lateralSlideVel, wheelSlipRatio * 100.0f);

            ImVec4 stabColor = (stabilityMarginPct > 45.0f) ? ImVec4(0.25f, 0.78f, 0.35f, 1.0f)
                             : (stabilityMarginPct > 15.0f) ? ImVec4(0.92f, 0.68f, 0.15f, 1.0f)
                                                            : ImVec4(0.95f, 0.22f, 0.20f, 1.0f);
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, stabColor);
            char stabBuf[64];
            std::snprintf(stabBuf, sizeof(stabBuf), "CoG Rollover Stability Margin: %.0f%% (Tip @ %.0f deg)",
                          stabilityMarginPct, criticalTiltDeg);
            ImGui::ProgressBar(stabilityMarginPct / 100.0f, ImVec2(-1.0f, 18.0f), stabBuf);
            ImGui::PopStyleColor();

            ImGui::Separator();
            ImGui::TextColored(ImVec4(0.85f, 0.75f, 0.55f, 1.0f), "6-WHEEL LOAD & GROUND CONTACT TABLE (imgui_tables.cpp)");

            if (ImGui::BeginTable("WheelTelemetryTable", 5,
                                  ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("Wheel");
                ImGui::TableSetupColumn("Ground Y");
                ImGui::TableSetupColumn("Susp (m)");
                ImGui::TableSetupColumn("Load (N)");
                ImGui::TableSetupColumn("Contact");
                ImGui::TableHeadersRow();

                for (int i = 0; i < 6; ++i) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::Text("%s", wheelNames[i]);
                    ImGui::TableSetColumnIndex(1);
                    ImGui::Text("%.2f m", wheelTerrainHeights[i]);
                    ImGui::TableSetColumnIndex(2);
                    ImGui::Text("%+.3f", wheelOffsetsRelative[i]);
                    ImGui::TableSetColumnIndex(3);
                    ImGui::Text("%.0f N", wheelLoadNewtons[i]);
                    ImGui::TableSetColumnIndex(4);
                    if (wheelLiftedOff[i]) {
                        ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.25f, 1.0f), "LIFTED!");
                    } else {
                        ImGui::TextColored(ImVec4(0.35f, 0.88f, 0.45f, 1.0f), "GROUNDED");
                    }
                }
                ImGui::EndTable();
            }

            ImGui::Separator();
            ImGui::TextColored(ImVec4(0.85f, 0.75f, 0.55f, 1.0f), "PHYSICS, GEOLOGY & ATMOSPHERE TUNING");
            bool geologyChanged = false;
            geologyChanged |= ImGui::SliderFloat("Crater Rim & Bowl Depth", &craterDepthScale, 0.0f, 2.2f);
            geologyChanged |= ImGui::SliderFloat("Mesa & Hill Relief", &hillHeightScale, 0.2f, 2.2f);
            if (geologyChanged) {
                buildPrebakedTerrainVBO(terrainVBO, terrainEBO, vertices, indices, gridSize, gridSpacing, false);
            }
            ImGui::SliderFloat("Critical Tip-Over Angle (deg)", &criticalTiltDeg, 24.0f, 50.0f);
            ImGui::SliderFloat("Slope Gravity Pull", &slopeGravityScale, 0.5f, 4.0f);
            ImGui::SliderFloat("Max Drive Speed (m/s)", &maxDriveSpeed, 1.0f, 10.0f);
            ImGui::SliderFloat("Sun Elevation (deg)", &sunElevationDeg, 5.0f, 85.0f);
            ImGui::SliderFloat("Martian Dust Haze", &dustDensity, 0.2f, 2.5f);

            ImGui::End();
        }

        if (showImGuiDemoWindow) {
            ImGui::ShowDemoWindow(&showImGuiDemoWindow);
        }

        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}