#include "Renderer.h"
#include "ShaderProgram.h"
#include "../Geometry/PrimitiveBuilder.h"

#include <android/log.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <unordered_set>

#define NOVA_LOG_TAG "NovaRenderer"
#define NOVA_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, NOVA_LOG_TAG, __VA_ARGS__)
#define NOVA_LOGI(...) __android_log_print(ANDROID_LOG_INFO, NOVA_LOG_TAG, __VA_ARGS__)

namespace {

constexpr float PI = 3.14159265358979323846f;

struct LineVertex {
    float x, y, z;
    float r, g, b, a;
};

Mat4 multiplyMatrix(const Mat4& a, const Mat4& b) {
    Mat4 result;
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            result.m[column * 4 + row] =
                a.m[0 * 4 + row] * b.m[column * 4 + 0] +
                a.m[1 * 4 + row] * b.m[column * 4 + 1] +
                a.m[2 * 4 + row] * b.m[column * 4 + 2] +
                a.m[3 * 4 + row] * b.m[column * 4 + 3];
        }
    }
    return result;
}

Mat4 makeModelMatrix(const Transform& transform) {
    const float rx = transform.rotation.x * PI / 180.0f;
    const float ry = transform.rotation.y * PI / 180.0f;
    const float rz = transform.rotation.z * PI / 180.0f;

    const float cx = std::cos(rx);
    const float sx = std::sin(rx);
    const float cy = std::cos(ry);
    const float sy = std::sin(ry);
    const float cz = std::cos(rz);
    const float sz = std::sin(rz);

    Mat4 rotationX;
    rotationX.m[5] = cx;
    rotationX.m[6] = sx;
    rotationX.m[9] = -sx;
    rotationX.m[10] = cx;

    Mat4 rotationY;
    rotationY.m[0] = cy;
    rotationY.m[2] = -sy;
    rotationY.m[8] = sy;
    rotationY.m[10] = cy;

    Mat4 rotationZ;
    rotationZ.m[0] = cz;
    rotationZ.m[1] = sz;
    rotationZ.m[4] = -sz;
    rotationZ.m[5] = cz;

    Mat4 scale;
    scale.m[0] = transform.scale.x;
    scale.m[5] = transform.scale.y;
    scale.m[10] = transform.scale.z;

    Mat4 translation;
    translation.m[12] = transform.position.x;
    translation.m[13] = transform.position.y;
    translation.m[14] = transform.position.z;

    Mat4 rotation = multiplyMatrix(
        rotationZ,
        multiplyMatrix(rotationY, rotationX)
    );

    return multiplyMatrix(
        translation,
        multiplyMatrix(rotation, scale)
    );
}

void setMatrixUniform(
    const ShaderProgram& program,
    const char* name,
    const Mat4& matrix
) {
    GLint location = glGetUniformLocation(program.id(), name);
    if (location >= 0) {
        glUniformMatrix4fv(location, 1, GL_FALSE, matrix.m);
    }
}

void setFloatUniform(
    const ShaderProgram& program,
    const char* name,
    float value
) {
    GLint location = glGetUniformLocation(program.id(), name);
    if (location >= 0) glUniform1f(location, value);
}

void setIntUniform(
    const ShaderProgram& program,
    const char* name,
    int value
) {
    GLint location = glGetUniformLocation(program.id(), name);
    if (location >= 0) glUniform1i(location, value);
}

void setVec3Uniform(
    const ShaderProgram& program,
    const char* name,
    float x,
    float y,
    float z
) {
    GLint location = glGetUniformLocation(program.id(), name);
    if (location >= 0) glUniform3f(location, x, y, z);
}

const char* sceneVertexShader = R"(
#version 300 es
precision highp float;

layout(location=0) in vec3 aPosition;
layout(location=1) in vec3 aNormal;
layout(location=2) in vec2 aUV;
layout(location=3) in vec2 aUV1;

uniform mat4 uViewProjection;
uniform mat4 uModel;
uniform mat4 uLightViewProjection;

out vec3 vWorldPosition;
out vec3 vNormal;
out vec2 vUV;
out vec2 vUV1;
out vec4 vShadowPosition;

void main() {
    vec4 world = uModel * vec4(aPosition, 1.0);
    vWorldPosition = world.xyz;
    vNormal = normalize(mat3(uModel) * aNormal);
    vUV = aUV;
    vUV1 = aUV1;
    vShadowPosition = uLightViewProjection * world;
    gl_Position = uViewProjection * world;
}
)";

const char* sceneFragmentShader = R"(
#version 300 es
precision highp float;

in vec3 vWorldPosition;
in vec3 vNormal;
in vec2 vUV;
in vec2 vUV1;
in vec4 vShadowPosition;

uniform vec4 uColor;
uniform vec3 uBaseColor;
uniform float uRoughness;
uniform float uMetallic;
uniform vec3 uCameraPosition;
uniform vec3 uLightDirection;
uniform vec3 uLightColor;
uniform vec3 uAmbientColor;
uniform sampler2D uShadowMap;
uniform int uUseShadows;
uniform int uViewMode;
uniform float uShadowStrength;
uniform float uExposure;

uniform sampler2D uBaseColorMap;
uniform sampler2D uNormalMap;
uniform sampler2D uMetallicRoughnessMap;
uniform sampler2D uEmissiveMap;
uniform int uHasBaseColorMap;
uniform int uHasNormalMap;
uniform int uHasMetallicRoughnessMap;
uniform int uHasEmissiveMap;
uniform int uBaseColorSampledLinear;
uniform int uEmissiveSampledLinear;
uniform vec3 uEmissiveFactor;
uniform float uNormalScale;
uniform int uBaseColorTexCoord;
uniform int uNormalTexCoord;
uniform int uMetallicRoughnessTexCoord;
uniform int uEmissiveTexCoord;
uniform vec4 uBaseColorUvTransform;
uniform vec4 uNormalUvTransform;
uniform vec4 uMetallicRoughnessUvTransform;
uniform vec4 uEmissiveUvTransform;
uniform float uBaseColorUvRotation;
uniform float uNormalUvRotation;
uniform float uMetallicRoughnessUvRotation;
uniform float uEmissiveUvRotation;
uniform int uAlphaMode;
uniform float uAlphaCutoff;
uniform int uDoubleSided;

out vec4 fragColor;

const float PI = 3.14159265358979323846;

vec2 materialUv(vec2 uv0, vec2 uv1, int setIndex, vec4 transform, float angle) {
    vec2 uv = setIndex == 1 ? uv1 : uv0;
    vec2 scaled = uv * transform.zw;
    float c = cos(angle), s = sin(angle);
    vec2 rotated = mat2(c, -s, s, c) * scaled;
    return rotated + transform.xy;
}


float shadowAmount(vec4 position) {
    if (position.w <= 0.0) return 0.0;

    vec3 projected = position.xyz / position.w;
    projected = projected * 0.5 + 0.5;

    if (projected.z < 0.0 || projected.z > 1.0 ||
        projected.x < 0.0 || projected.x > 1.0 ||
        projected.y < 0.0 || projected.y > 1.0) {
        return 0.0;
    }

    float NdotL = max(dot(
        normalize(vNormal),
        normalize(-uLightDirection)
    ), 0.0);
    float bias = max(0.0018 * (1.0 - NdotL), 0.00045);

    vec2 texel = 1.0 / vec2(textureSize(uShadowMap, 0));
    float blocked = 0.0;

    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            float depth = texture(
                uShadowMap,
                projected.xy + vec2(float(x), float(y)) * texel
            ).r;

            blocked += projected.z - bias > depth ? 1.0 : 0.0;
        }
    }

    return blocked / 9.0;
}

float distributionGGX(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float NdotH2 = NdotH * NdotH;

    float denominator =
        NdotH2 * (a2 - 1.0) + 1.0;

    return a2 / max(
        PI * denominator * denominator,
        0.000001
    );
}

float geometrySchlickGGX(float value, float k) {
    return value / max(value * (1.0 - k) + k, 0.001);
}

float geometrySmith(vec3 N, vec3 V, vec3 L, float roughness) {
    float k = (roughness + 1.0);
    k = (k * k) / 8.0;

    float NdotV = max(dot(N, V), 0.001);
    float NdotL = max(dot(N, L), 0.001);

    return geometrySchlickGGX(NdotV, k) *
           geometrySchlickGGX(NdotL, k);
}

vec3 fresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) *
           pow(1.0 - clamp(cosTheta, 0.0, 1.0), 5.0);
}

void main() {
    vec2 baseUv = materialUv(vUV, vUV1, uBaseColorTexCoord,
                             uBaseColorUvTransform, uBaseColorUvRotation);
    vec2 normalUv = materialUv(vUV, vUV1, uNormalTexCoord,
                               uNormalUvTransform, uNormalUvRotation);
    vec2 mrUv = materialUv(vUV, vUV1, uMetallicRoughnessTexCoord,
                           uMetallicRoughnessUvTransform, uMetallicRoughnessUvRotation);
    vec2 emissiveUv = materialUv(vUV, vUV1, uEmissiveTexCoord,
                                 uEmissiveUvTransform, uEmissiveUvRotation);
    vec4 baseSample = uHasBaseColorMap == 1
            ? texture(uBaseColorMap, baseUv) : vec4(1.0);
    float materialAlpha = uColor.a * baseSample.a;
    if (uAlphaMode == 1 && materialAlpha < uAlphaCutoff) discard;
    vec4 mrSample = uHasMetallicRoughnessMap == 1
            ? texture(uMetallicRoughnessMap, mrUv) : vec4(1.0);
    vec3 N = normalize(vNormal);
    if (uDoubleSided == 1 && !gl_FrontFacing) N = -N;
    if (uHasNormalMap == 1) {
        vec3 sampledNormal = texture(uNormalMap, normalUv).xyz * 2.0 - 1.0;
        sampledNormal.xy *= uNormalScale;
        vec3 dp1 = dFdx(vWorldPosition);
        vec3 dp2 = dFdy(vWorldPosition);
        vec2 duv1 = dFdx(normalUv);
        vec2 duv2 = dFdy(normalUv);
        vec3 tangent = normalize(dp1 * duv2.y - dp2 * duv1.y);
        vec3 bitangent = normalize(-dp1 * duv2.x + dp2 * duv1.x);
        N = normalize(mat3(tangent, bitangent, N) * sampledNormal);
    }
    vec3 L = normalize(-uLightDirection);
    vec3 V = normalize(uCameraPosition - vWorldPosition);
    vec3 H = normalize(V + L);

    float roughness = clamp(uRoughness *
            (uHasMetallicRoughnessMap == 1 ? mrSample.g : 1.0), 0.04, 1.0);
    float metallic = clamp(uMetallic *
            (uHasMetallicRoughnessMap == 1 ? mrSample.b : 1.0), 0.0, 1.0);

    // glTF base-colour pixels are sRGB encoded; convert the sampled result
    // to linear before evaluating the material BRDF.
    vec3 albedo = uBaseColorSampledLinear == 1
            ? pow(clamp(uBaseColor, vec3(0.0), vec3(1.0)), vec3(2.2)) * baseSample.rgb
            : pow(clamp(uBaseColor * baseSample.rgb, vec3(0.0), vec3(1.0)), vec3(2.2));

    // Material inspection modes bypass lighting and display the raw value.
    if (uViewMode == 5) {
        fragColor = vec4(N * 0.5 + 0.5, 1.0);
        return;
    }
    if (uViewMode == 6) {
        fragColor = vec4(vec3(roughness), 1.0);
        return;
    }
    if (uViewMode == 7) {
        fragColor = vec4(vec3(metallic), 1.0);
        return;
    }

    // Preserve the Task 1 hemisphere ambient, with reduced diffuse response
    // on metals and a small ambient specular term so metals remain visible.
    vec3 skyColor = pow(vec3(110.0, 155.0, 214.0) / 255.0, vec3(2.2));
    vec3 groundColor = pow(vec3(122.0, 116.0, 104.0) / 255.0, vec3(2.2));
    vec3 hemiColor = mix(groundColor, skyColor, N.y * 0.5 + 0.5);

    vec3 F0 = mix(vec3(0.04), albedo, metallic);
    vec3 ambientDiffuse = hemiColor * albedo * (1.0 - metallic);
    vec3 ambientSpecular = hemiColor * F0 * 0.06;
    vec3 ambient = ambientDiffuse + ambientSpecular;

    // Cook-Torrance microfacet BRDF: GGX distribution, Schlick-GGX geometry,
    // and Schlick Fresnel. Safe dot products are used for every divisor.
    float NdotV = max(dot(N, V), 0.001);
    float NdotLRaw = max(dot(N, L), 0.0);
    float NdotL = max(dot(N, L), 0.001);
    float NdotH = max(dot(N, H), 0.0);
    float HdotV = max(dot(H, V), 0.0);

    float a = roughness * roughness;
    float a2 = a * a;
    float denominator = NdotH * NdotH * (a2 - 1.0) + 1.0;
    float D = a2 / max(PI * denominator * denominator, 0.000001);

    float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
    float Gv = NdotV / max(NdotV * (1.0 - k) + k, 0.001);
    float Gl = NdotL / max(NdotL * (1.0 - k) + k, 0.001);
    float G = Gv * Gl;

    vec3 F = F0 + (1.0 - F0) * pow(1.0 - HdotV, 5.0);
    vec3 specular = (D * G * F) /
                    max(4.0 * NdotV * NdotL, 0.001);

    vec3 kd = (1.0 - F) * (1.0 - metallic);
    vec3 sunColor = pow(vec3(255.0, 244.0, 224.0) / 255.0, vec3(2.2));
    const float sunIntensity = 3.0;
    float shadow = 0.0;
    if (uUseShadows == 1 && NdotLRaw > 0.0) {
        shadow = shadowAmount(vShadowPosition);
    }
    float shadowVisibility = 1.0 -
        clamp(shadow * uShadowStrength, 0.0, 0.95);

    vec3 direct = (kd * albedo / PI + specular) *
                  sunColor * sunIntensity * NdotLRaw *
                  shadowVisibility;

    // World-space concrete tiling: grout, subtle slab variation and fine
    // mineral grain. Applied to upward-facing neutral rough surfaces only.
    if (roughness > 0.78 && metallic < 0.05 &&
        max(albedo.r, max(albedo.g, albedo.b)) < 0.62) {
        vec2 concretePlane = abs(N.y) > 0.72
            ? vWorldPosition.xz
            : (abs(N.x) > 0.72 ? vWorldPosition.zy : vWorldPosition.xy);
        vec2 tileUV = concretePlane * 0.5;
        vec2 cell = fract(tileUV);
        vec2 tileId = floor(tileUV);
        float grout = 1.0 - smoothstep(0.025, 0.055,
            min(min(cell.x, 1.0 - cell.x),
                min(cell.y, 1.0 - cell.y)));
        float slabNoise = fract(sin(dot(tileId, vec2(127.1, 311.7))) *
                                43758.5453);
        float grain = fract(sin(dot(vWorldPosition.xz * 43.0,
                                    vec2(269.5, 183.3))) * 24634.6345);
        float concreteVariation = 0.965 + slabNoise * 0.045 +
                                  (grain - 0.5) * 0.025;
        albedo *= concreteVariation * mix(1.0, 0.72, grout);
        ambient *= concreteVariation * mix(1.0, 0.78, grout);
        direct *= mix(1.0, 0.82, grout);
    }

    // A restrained contact term darkens the immediate surface response
    // wherever the filtered shadow map detects nearby occlusion.
    float contact = clamp(shadow * 0.32, 0.0, 0.28);
    ambient *= 1.0 - contact;

    vec3 result = ambient + direct;
    vec3 emissiveSample = uHasEmissiveMap == 1
            ? texture(uEmissiveMap, emissiveUv).rgb : vec3(1.0);
    if (uHasEmissiveMap == 1 && uEmissiveSampledLinear == 0)
        emissiveSample = pow(clamp(emissiveSample, vec3(0.0), vec3(1.0)), vec3(2.2));
    vec3 emissive = uEmissiveFactor *
            clamp(emissiveSample, vec3(0.0), vec3(1.0));
    result += emissive;

    // Preserve the existing editor unlit and lighting-only view modes.
    if (uViewMode == 1) {
        result = albedo;
    } else if (uViewMode == 3) {
        result = vec3(NdotLRaw);
    }

    // Task 1 exposure, ACES fit, clamp, and sRGB output remain unchanged.
    result *= uExposure;
    result = (result * (2.51 * result + 0.03)) /
             (result * (2.43 * result + 0.59) + 0.14);
    result = clamp(result, 0.0, 1.0);
    result = pow(result, vec3(1.0 / 2.2));

    float outputAlpha = uAlphaMode == 2 ? materialAlpha : 1.0;
    fragColor = vec4(result, outputAlpha);
}
)";

const char* shadowVertexShader = R"(
#version 300 es
precision highp float;
layout(location=0) in vec3 aPosition;
layout(location=2) in vec2 aUV;
layout(location=3) in vec2 aUV1;
uniform mat4 uLightViewProjection;
uniform mat4 uModel;
out vec2 vUV0;
out vec2 vUV1;
void main() {
    vUV0 = aUV;
    vUV1 = aUV1;
    gl_Position = uLightViewProjection * uModel * vec4(aPosition, 1.0);
}
)";

const char* shadowFragmentShader = R"(
#version 300 es
precision highp float;
in vec2 vUV0;
in vec2 vUV1;
uniform sampler2D uBaseColorMap;
uniform int uHasBaseColorMap;
uniform int uAlphaMode;
uniform int uBaseColorTexCoord;
uniform float uAlphaCutoff;
uniform float uBaseColorUvRotation;
uniform vec4 uBaseColorUvTransform;
uniform vec4 uColor;
void main() {
    if (uAlphaMode == 1) {
        vec2 uv = uBaseColorTexCoord == 1 ? vUV1 : vUV0;
        uv *= uBaseColorUvTransform.zw;
        float c = cos(uBaseColorUvRotation), s = sin(uBaseColorUvRotation);
        uv = mat2(c, -s, s, c) * uv + uBaseColorUvTransform.xy;
        float alpha = uColor.a;
        if (uHasBaseColorMap == 1)
            alpha *= texture(uBaseColorMap, uv).a;
        if (alpha < uAlphaCutoff) discard;
    }
}
)";

const char* selectionVertexShader = R"(
#version 300 es
precision highp float;
layout(location=0) in vec3 aPosition;
layout(location=2) in vec2 aUV;
layout(location=3) in vec2 aUV1;
uniform mat4 uViewProjection;
uniform mat4 uModel;
out vec2 vUV0;
out vec2 vUV1;
void main() {
    vUV0 = aUV;
    vUV1 = aUV1;
    gl_Position = uViewProjection * uModel * vec4(aPosition, 1.0);
}
)";

const char* selectionFragmentShader = R"(
#version 300 es
precision highp float;
in vec2 vUV0;
in vec2 vUV1;
uniform sampler2D uBaseColorMap;
uniform int uHasBaseColorMap;
uniform int uAlphaMode;
uniform int uBaseColorTexCoord;
uniform float uAlphaCutoff;
uniform float uBaseColorUvRotation;
uniform vec4 uBaseColorUvTransform;
uniform vec4 uColor;
out vec4 fragColor;
void main() {
    if (uAlphaMode == 1) {
        vec2 uv = uBaseColorTexCoord == 1 ? vUV1 : vUV0;
        uv *= uBaseColorUvTransform.zw;
        float c = cos(uBaseColorUvRotation), s = sin(uBaseColorUvRotation);
        uv = mat2(c, -s, s, c) * uv + uBaseColorUvTransform.xy;
        float alpha = uColor.a;
        if (uHasBaseColorMap == 1)
            alpha *= texture(uBaseColorMap, uv).a;
        if (alpha < uAlphaCutoff) discard;
    }
    fragColor = vec4(1.0);
}
)";

const char* fullscreenVertexShader = R"(
#version 300 es
precision highp float;
layout(location=0) in vec2 aPosition;
out vec2 vUV;
void main() {
    vUV = aPosition * 0.5 + 0.5;
    gl_Position = vec4(aPosition, 0.0, 1.0);
}
)";

const char* outlineFragmentShader = R"(
#version 300 es
precision highp float;
in vec2 vUV;

uniform sampler2D uScene;
uniform sampler2D uMask;
uniform vec2 uTexelSize;
uniform float uThickness;
uniform int uHasSelection;

out vec4 fragColor;

void main() {
    vec4 sceneColor = texture(uScene, vUV);

    if (uHasSelection == 0) {
        fragColor = sceneColor;
        return;
    }

    float center = texture(uMask, vUV).r;
    float edge = 0.0;

    for (int x = -3; x <= 3; ++x) {
        for (int y = -3; y <= 3; ++y) {
            vec2 offset = vec2(float(x), float(y)) *
                          uTexelSize * uThickness;

            float sampleValue = texture(uMask, vUV + offset).r;
            edge = max(edge, sampleValue);
        }
    }

    float outline = max(edge - center, 0.0);
    vec3 orange = vec3(1.0, 0.36, 0.0);

    fragColor = vec4(
        mix(sceneColor.rgb, orange, clamp(outline, 0.0, 1.0)),
        sceneColor.a
    );
}
)";

const char* skyFragmentShader = R"(
#version 300 es
precision highp float;

in vec2 vUV;
uniform mat4 uViewProjection;
uniform vec3 uCameraPosition;
uniform vec3 uSunDirection;
out vec4 fragColor;

float hash31(vec3 p) {
    p = fract(p * 0.1031);
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}

float noise3(vec3 p) {
    vec3 i = floor(p);
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float n000 = hash31(i);
    float n100 = hash31(i + vec3(1.0, 0.0, 0.0));
    float n010 = hash31(i + vec3(0.0, 1.0, 0.0));
    float n110 = hash31(i + vec3(1.0, 1.0, 0.0));
    float n001 = hash31(i + vec3(0.0, 0.0, 1.0));
    float n101 = hash31(i + vec3(1.0, 0.0, 1.0));
    float n011 = hash31(i + vec3(0.0, 1.0, 1.0));
    float n111 = hash31(i + vec3(1.0, 1.0, 1.0));
    float x00 = mix(n000, n100, f.x);
    float x10 = mix(n010, n110, f.x);
    float x01 = mix(n001, n101, f.x);
    float x11 = mix(n011, n111, f.x);
    return mix(mix(x00, x10, f.y), mix(x01, x11, f.y), f.z);
}

float cloudFbm(vec3 p) {
    float value = 0.0;
    float amplitude = 0.55;
    for (int octave = 0; octave < 3; ++octave) {
        value += noise3(p) * amplitude;
        p = p * 2.03 + vec3(7.1, 3.7, 5.3);
        amplitude *= 0.5;
    }
    return value;
}

void main() {
    vec2 ndc = vUV * 2.0 - 1.0;
    mat4 inverseViewProjection = inverse(uViewProjection);
    vec4 farPoint = inverseViewProjection * vec4(ndc, 1.0, 1.0);
    vec3 ray = normalize(
        farPoint.xyz / max(abs(farPoint.w), 0.00001) - uCameraPosition
    );

    float height = clamp(ray.y * 0.5 + 0.5, 0.0, 1.0);
    // A richer Unreal-inspired daytime atmosphere: pale blue at the
    // horizon and a deeper clean blue overhead.
    vec3 horizon = vec3(0.57, 0.75, 0.91);
    vec3 zenith = vec3(0.075, 0.29, 0.68);
    float skyGradient = smoothstep(-0.04, 0.88, ray.y);
    vec3 sky = mix(horizon, zenith, skyGradient);

    // Rayleigh-like horizon haze and a warmer band around the sun.
    float horizonHaze = exp(-max(ray.y, 0.0) * 7.0);
    sky = mix(sky, vec3(0.79, 0.85, 0.91), horizonHaze * 0.24);

    // Two broad world-direction cloud layers with soft multi-octave edges.
    float cloudHeight = max(ray.y + 0.16, 0.085);
    vec2 cloudPlane = ray.xz / cloudHeight;
    float broadClouds = cloudFbm(vec3(cloudPlane * 0.82, 2.8));
    float cloudField = broadClouds;
    // A second, finer octave layer breaks up the cloud edges without
    // turning the sky into noisy fog.
    float cloudDetail = noise3(vec3(cloudPlane * 1.72 + 13.4, 5.1));
    cloudField = cloudField * 0.82 + cloudDetail * 0.18;
    float cloudMask = smoothstep(0.435, 0.595, cloudField);
    cloudMask *= smoothstep(-0.045, 0.16, ray.y);
    float underside = clamp(0.72 + ray.y * 0.58, 0.58, 1.0);
    vec3 cloudShadow = vec3(0.58, 0.66, 0.77);
    vec3 cloudSunlit = vec3(1.0, 0.995, 0.97);
    vec3 cloudColor = mix(cloudShadow, cloudSunlit, underside);
    sky = mix(sky, cloudColor, cloudMask * 0.94);

    vec3 sunDirection = normalize(uSunDirection);
    float sunDot = dot(ray, sunDirection);
    float sunDisc = smoothstep(cos(0.010), cos(0.0038), sunDot);
    float softCorona = pow(max(sunDot, 0.0), 18.0) * 0.34;
    float brightHalo = pow(max(sunDot, 0.0), 42.0) * 0.42;
    float wideGlare = pow(max(sunDot, 0.0), 7.0) * 0.085;
    float warmHorizon = pow(max(sunDot, 0.0), 3.0) *
                        horizonHaze * 0.11;
    sky += vec3(1.0, 0.76, 0.52) *
           (softCorona + brightHalo + wideGlare + warmHorizon);
    // A clean, bright solar disc with a warm white center.
    sky = mix(sky, vec3(1.0, 0.985, 0.91), sunDisc);

    fragColor = vec4(sky, 1.0);
}
)";

const char* gridVertexShader = R"(
#version 300 es
precision highp float;
layout(location=0) in vec3 aPosition;
uniform mat4 uViewProjection;
void main() {
    gl_Position = uViewProjection * vec4(aPosition, 1.0);
}
)";

const char* gridFragmentShader = R"(
#version 300 es
precision highp float;
uniform vec4 uGridColor;
out vec4 fragColor;
void main() {
    fragColor = uGridColor;
}
)";

const char* lineVertexShader = R"(
#version 300 es
precision highp float;
layout(location=0) in vec3 aPosition;
layout(location=1) in vec4 aColor;
uniform mat4 uViewProjection;
out vec4 vColor;
void main() {
    vColor = aColor;
    gl_Position = uViewProjection * vec4(aPosition, 1.0);
}
)";

const char* lineFragmentShader = R"(
#version 300 es
precision highp float;
in vec4 vColor;
out vec4 fragColor;
void main() {
    fragColor = vColor;
}
)";

Mesh buildMeshForObject(const SceneObject& object) {
    switch (object.primitive) {
        case PrimitiveType::Cube:
            return nova::PrimitiveBuilder::createCube();
        case PrimitiveType::Cylinder:
            return nova::PrimitiveBuilder::createCylinder(32, true);
        case PrimitiveType::Ramp:
            return nova::PrimitiveBuilder::createRamp();
        case PrimitiveType::Wedge:
            return nova::PrimitiveBuilder::createWedge();
        case PrimitiveType::Sphere:
            return nova::PrimitiveBuilder::createSphere(16, 24);
        case PrimitiveType::Plane:
            return nova::PrimitiveBuilder::createPlane();
        case PrimitiveType::HalfCylinder:
            return nova::PrimitiveBuilder::createHalfCylinder(32);
        case PrimitiveType::Capsule:
            return nova::PrimitiveBuilder::createCapsule(20);
        default:
            return nova::PrimitiveBuilder::createCube();
    }
}

} // anonymous namespace

Renderer::Renderer() = default;

Renderer::~Renderer() {
    shutdown();
}

bool Renderer::initialize() {
    if (initialized_) return true;

    const char* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    if (!version) {
        NOVA_LOGE("No active OpenGL ES context");
        return false;
    }

    NOVA_LOGI("Initializing renderer: %s", version);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glDisable(GL_BLEND);
    glClearDepthf(1.0f);

    if (!createPrograms()) {
        NOVA_LOGE("Shader program creation failed");
        shutdown();
        return false;
    }

    createFullscreenQuad();
    createGridGeometry();
    createLineGeometry();

    glGenTextures(1, &whiteTexture_);
    glBindTexture(GL_TEXTURE_2D, whiteTexture_);
    const unsigned char white[4] = {255, 255, 255, 255};
    glTexImage2D(
        GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0,
        GL_RGBA, GL_UNSIGNED_BYTE, white
    );
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    initialized_ = true;

    if (!createRenderTargets()) {
        NOVA_LOGE("Render target creation failed");
        shutdown();
        return false;
    }

    resize(width_, height_);
    NOVA_LOGI("Renderer initialized");
    return true;
}

void Renderer::shutdown() {
    if (!initialized_ &&
        !sceneProgram_.valid() &&
        fullscreenVAO_ == 0) {
        return;
    }

    releaseAllMeshes();
    destroyRenderTargets();
    destroySelectionTarget();
    destroyShadowTarget();
    destroyPrograms();
    destroyFullscreenQuad();
    destroyGridGeometry();
    destroyLineGeometry();

    if (whiteTexture_) {
        glDeleteTextures(1, &whiteTexture_);
        whiteTexture_ = 0;
    }

    initialized_ = false;
}

bool Renderer::createPrograms() {
    bool success = true;

    success &= sceneProgram_.create(sceneVertexShader, sceneFragmentShader);
    success &= shadowProgram_.create(shadowVertexShader, shadowFragmentShader);
    success &= selectionMaskProgram_.create(selectionVertexShader, selectionFragmentShader);
    success &= outlineProgram_.create(fullscreenVertexShader, outlineFragmentShader);
    success &= compositeProgram_.create(fullscreenVertexShader, outlineFragmentShader);
    success &= skyProgram_.create(fullscreenVertexShader, skyFragmentShader);
    success &= gridProgram_.create(gridVertexShader, gridFragmentShader);
    success &= lineProgram_.create(lineVertexShader, lineFragmentShader);

    return success;
}

void Renderer::destroyPrograms() {
    sceneProgram_.destroy();
    shadowProgram_.destroy();
    selectionMaskProgram_.destroy();
    outlineProgram_.destroy();
    compositeProgram_.destroy();
    skyProgram_.destroy();
    gridProgram_.destroy();
    lineProgram_.destroy();
}

bool Renderer::createRenderTargets() {
    if (!resizeRenderTargets(width_, height_)) return false;
    if (!createSelectionTarget()) return false;
    if (!createShadowTarget()) return false;
    return true;
}

bool Renderer::resizeRenderTargets(int width, int height) {
    width = std::max(1, width);
    height = std::max(1, height);

    destroyRenderTargets();

    sceneTarget_.width = width;
    sceneTarget_.height = height;

    glGenFramebuffers(1, &sceneTarget_.framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, sceneTarget_.framebuffer);

    glGenTextures(1, &sceneTarget_.colorTexture);
    glBindTexture(GL_TEXTURE_2D, sceneTarget_.colorTexture);
    glTexImage2D(
        GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0,
        GL_RGBA, GL_UNSIGNED_BYTE, nullptr
    );
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glFramebufferTexture2D(
        GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
        GL_TEXTURE_2D, sceneTarget_.colorTexture, 0
    );

    glGenTextures(1, &sceneTarget_.depthTexture);
    glBindTexture(GL_TEXTURE_2D, sceneTarget_.depthTexture);
    glTexImage2D(
        GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, width, height, 0,
        GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr
    );
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glFramebufferTexture2D(
        GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
        GL_TEXTURE_2D, sceneTarget_.depthTexture, 0
    );

    GLenum drawBuffers[] = {GL_COLOR_ATTACHMENT0};
    glDrawBuffers(1, drawBuffers);

    sceneTarget_.valid =
        glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;

    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    if (!sceneTarget_.valid) {
        NOVA_LOGE("Scene framebuffer incomplete");
        return false;
    }

    return true;
}

bool Renderer::createSelectionTarget() {
    destroySelectionTarget();

    selectionTarget_.width = width_;
    selectionTarget_.height = height_;

    glGenFramebuffers(1, &selectionTarget_.framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, selectionTarget_.framebuffer);

    glGenTextures(1, &selectionTarget_.colorTexture);
    glBindTexture(GL_TEXTURE_2D, selectionTarget_.colorTexture);
    glTexImage2D(
        GL_TEXTURE_2D, 0, GL_RGBA8, width_, height_, 0,
        GL_RGBA, GL_UNSIGNED_BYTE, nullptr
    );
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glFramebufferTexture2D(
        GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
        GL_TEXTURE_2D, selectionTarget_.colorTexture, 0
    );

    glGenTextures(1, &selectionTarget_.depthTexture);
    glBindTexture(GL_TEXTURE_2D, selectionTarget_.depthTexture);
    glTexImage2D(
        GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, width_, height_, 0,
        GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr
    );
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    glFramebufferTexture2D(
        GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
        GL_TEXTURE_2D, selectionTarget_.depthTexture, 0
    );

    GLenum drawBuffers[] = {GL_COLOR_ATTACHMENT0};
    glDrawBuffers(1, drawBuffers);

    selectionTarget_.valid =
        glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;

    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    if (!selectionTarget_.valid) {
        NOVA_LOGE("Selection framebuffer incomplete");
        return false;
    }

    return true;
}

bool Renderer::createShadowTarget() {
    destroyShadowTarget();

    shadowTarget_.resolution = std::clamp(
        settings_.shadowResolution, 256, 2048
    );

    glGenFramebuffers(1, &shadowTarget_.framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowTarget_.framebuffer);

    glGenTextures(1, &shadowTarget_.depthTexture);
    glBindTexture(GL_TEXTURE_2D, shadowTarget_.depthTexture);

    glTexImage2D(
        GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24,
        shadowTarget_.resolution, shadowTarget_.resolution,
        0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr
    );

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);

    glFramebufferTexture2D(
        GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
        GL_TEXTURE_2D, shadowTarget_.depthTexture, 0
    );

    glDrawBuffers(0, nullptr);
    glReadBuffer(GL_NONE);

    shadowTarget_.valid =
        glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;

    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    if (!shadowTarget_.valid) {
        NOVA_LOGE("Shadow framebuffer incomplete");
        return false;
    }

    return true;
}

void Renderer::destroyRenderTargets() {
    if (sceneTarget_.colorTexture) glDeleteTextures(1, &sceneTarget_.colorTexture);
    if (sceneTarget_.depthTexture) glDeleteTextures(1, &sceneTarget_.depthTexture);
    if (sceneTarget_.framebuffer) glDeleteFramebuffers(1, &sceneTarget_.framebuffer);

    sceneTarget_ = RenderTarget{};
}

void Renderer::destroySelectionTarget() {
    if (selectionTarget_.colorTexture) glDeleteTextures(1, &selectionTarget_.colorTexture);
    if (selectionTarget_.depthTexture) glDeleteTextures(1, &selectionTarget_.depthTexture);
    if (selectionTarget_.framebuffer) glDeleteFramebuffers(1, &selectionTarget_.framebuffer);

    selectionTarget_ = RenderTarget{};
}

void Renderer::destroyShadowTarget() {
    if (shadowTarget_.depthTexture) glDeleteTextures(1, &shadowTarget_.depthTexture);
    if (shadowTarget_.framebuffer) glDeleteFramebuffers(1, &shadowTarget_.framebuffer);

    shadowTarget_ = ShadowTarget{};
}

void Renderer::createFullscreenQuad() {
    const float vertices[] = {
        -1.0f, -1.0f,
         1.0f, -1.0f,
        -1.0f,  1.0f,
         1.0f,  1.0f
    };

    glGenVertexArrays(1, &fullscreenVAO_);
    glGenBuffers(1, &fullscreenVBO_);

    glBindVertexArray(fullscreenVAO_);
    glBindBuffer(GL_ARRAY_BUFFER, fullscreenVBO_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);

    glBindVertexArray(0);
}

void Renderer::destroyFullscreenQuad() {
    if (fullscreenVBO_) glDeleteBuffers(1, &fullscreenVBO_);
    if (fullscreenVAO_) glDeleteVertexArrays(1, &fullscreenVAO_);

    fullscreenVBO_ = 0;
    fullscreenVAO_ = 0;
}

void Renderer::createGridGeometry() {
    std::vector<float> vertices;

    const int divisions = 40;
    const float extent = 20.0f;

    for (int i = 0; i <= divisions; ++i) {
        float position = -extent + (2.0f * extent * i / divisions);

        vertices.insert(vertices.end(), {
            position, 0.012f, -extent,
            position, 0.012f, extent,
            -extent, 0.012f, position,
            extent, 0.012f, position
        });
    }

    gridVertexCount_ = static_cast<GLsizei>(vertices.size() / 3);

    glGenVertexArrays(1, &gridVAO_);
    glGenBuffers(1, &gridVBO_);

    glBindVertexArray(gridVAO_);
    glBindBuffer(GL_ARRAY_BUFFER, gridVBO_);
    glBufferData(
        GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(vertices.size() * sizeof(float)),
        vertices.data(),
        GL_STATIC_DRAW
    );

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);

    glBindVertexArray(0);
}

void Renderer::destroyGridGeometry() {
    if (gridVBO_) glDeleteBuffers(1, &gridVBO_);
    if (gridVAO_) glDeleteVertexArrays(1, &gridVAO_);

    gridVBO_ = 0;
    gridVAO_ = 0;
    gridVertexCount_ = 0;
}

void Renderer::createLineGeometry() {
    glGenVertexArrays(1, &lineVAO_);
    glGenBuffers(1, &lineVBO_);

    glBindVertexArray(lineVAO_);
    glBindBuffer(GL_ARRAY_BUFFER, lineVBO_);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(
        0, 3, GL_FLOAT, GL_FALSE,
        sizeof(LineVertex),
        reinterpret_cast<void*>(offsetof(LineVertex, x))
    );

    glEnableVertexAttribArray(1);
    glVertexAttribPointer(
        1, 4, GL_FLOAT, GL_FALSE,
        sizeof(LineVertex),
        reinterpret_cast<void*>(offsetof(LineVertex, r))
    );

    glBindVertexArray(0);
}

void Renderer::destroyLineGeometry() {
    if (lineVBO_) glDeleteBuffers(1, &lineVBO_);
    if (lineVAO_) glDeleteVertexArrays(1, &lineVAO_);

    lineVBO_ = 0;
    lineVAO_ = 0;
}

void Renderer::resize(int width, int height) {
    width_ = std::max(1, width);
    height_ = std::max(1, height);

    glViewport(0, 0, width_, height_);

    if (initialized_) {
        resizeRenderTargets(width_, height_);
        createSelectionTarget();
    }
}

void Renderer::beginFrame() {
    if (!initialized_) return;

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, width_, height_);

    glClearColor(clearR_, clearG_, clearB_, clearA_);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    statistics_.drawCalls = 0;
    statistics_.triangles = 0;
    statistics_.vertices = 0;
    statistics_.visibleObjects = 0;
    statistics_.shadowDrawCalls = 0;
}

void Renderer::endFrame() {
    if (!initialized_) return;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

Mat4 Renderer::calculateLightViewProjection() const {
    nova::Vec3 direction(
        lightDirection_[0],
        lightDirection_[1],
        lightDirection_[2]
    );

    direction = nova::normalize(direction);

    nova::Vec3 center(0.0f, 0.0f, 0.0f);
    nova::Vec3 eye = center - direction * 55.0f;

    Mat4 view = Mat4::lookAt(
        eye,
        center,
        nova::Vec3(0.0f, 1.0f, 0.0f)
    );

    // Orthographic projection covering the editor arena.
    Mat4 projection;
    for (int i = 0; i < 16; ++i) projection.m[i] = 0.0f;

    const float left = -28.0f;
    const float right = 28.0f;
    const float bottom = -28.0f;
    const float top = 28.0f;
    const float nearPlane = 0.1f;
    const float farPlane = 120.0f;

    projection.m[0] = 2.0f / (right - left);
    projection.m[5] = 2.0f / (top - bottom);
    projection.m[10] = -2.0f / (farPlane - nearPlane);
    projection.m[12] = -(right + left) / (right - left);
    projection.m[13] = -(top + bottom) / (top - bottom);
    projection.m[14] = -(farPlane + nearPlane) / (farPlane - nearPlane);
    projection.m[15] = 1.0f;

    return multiplyMatrix(projection, view);
}

void Renderer::bindCameraUniforms(
    ShaderProgram& program,
    const Camera& camera
) {
    Mat4 viewProjection = multiplyMatrix(
        camera.projectionMatrix(
            static_cast<float>(width_) / static_cast<float>(height_)
        ),
        camera.viewMatrix()
    );

    setMatrixUniform(program, "uViewProjection", viewProjection);
}

void Renderer::bindObjectUniforms(
    ShaderProgram& program,
    const SceneObject& object
) {
    Mat4 model = makeModelMatrix(object.transform);
    setMatrixUniform(program, "uModel", model);

    GLint colorLocation = glGetUniformLocation(program.id(), "uColor");
    if (colorLocation >= 0) {
        glUniform4f(
            colorLocation,
            object.color.r,
            object.color.g,
            object.color.b,
            object.color.a
        );
    }

    setVec3Uniform(
        program, "uBaseColor",
        object.material.baseColor.x,
        object.material.baseColor.y,
        object.material.baseColor.z
    );
    setFloatUniform(program, "uRoughness", object.material.roughness);
    setFloatUniform(program, "uMetallic", object.material.metallic);
    setIntUniform(program, "uAlphaMode", static_cast<int>(object.material.alphaMode));
    setFloatUniform(program, "uAlphaCutoff", object.material.alphaCutoff);
    setIntUniform(program, "uDoubleSided", object.material.doubleSided ? 1 : 0);

    const auto textureSet = materialTextures_.find(object.id);
    const GPUMaterialTextures* maps = textureSet == materialTextures_.end()
            ? nullptr : &textureSet->second;
    setIntUniform(program, "uBaseColorSampledLinear",
            maps && maps->baseColorSampledLinear ? 1 : 0);
    setIntUniform(program, "uEmissiveSampledLinear",
            maps && maps->emissiveSampledLinear ? 1 : 0);
    const GLuint textureIds[] = {
        maps ? maps->baseColor : 0,
        maps ? maps->normal : 0,
        maps ? maps->metallicRoughness : 0,
        maps ? maps->emissive : 0
    };
    const char* samplerNames[] = {
        "uBaseColorMap", "uNormalMap", "uMetallicRoughnessMap", "uEmissiveMap"
    };
    const char* enabledNames[] = {
        "uHasBaseColorMap", "uHasNormalMap",
        "uHasMetallicRoughnessMap", "uHasEmissiveMap"
    };
    for (int i = 0; i < 4; ++i) {
        glActiveTexture(static_cast<GLenum>(GL_TEXTURE2 + i));
        glBindTexture(GL_TEXTURE_2D, textureIds[i]);
        setIntUniform(program, samplerNames[i], 2 + i);
        setIntUniform(program, enabledNames[i], textureIds[i] != 0 ? 1 : 0);
    }
    const TextureCoordinateSettings defaults;
    const TextureCoordinateSettings* coords = maps
            ? maps->coordinates
            : nullptr;
    const TextureCoordinateSettings* mapCoords[4] = {
        coords ? &coords[0] : &defaults, coords ? &coords[1] : &defaults,
        coords ? &coords[2] : &defaults, coords ? &coords[3] : &defaults
    };
    const char* uvSetNames[4] = {
        "uBaseColorTexCoord", "uNormalTexCoord",
        "uMetallicRoughnessTexCoord", "uEmissiveTexCoord"
    };
    const char* uvTransformNames[4] = {
        "uBaseColorUvTransform", "uNormalUvTransform",
        "uMetallicRoughnessUvTransform", "uEmissiveUvTransform"
    };
    const char* uvRotationNames[4] = {
        "uBaseColorUvRotation", "uNormalUvRotation",
        "uMetallicRoughnessUvRotation", "uEmissiveUvRotation"
    };
    for (int i = 0; i < 4; ++i) {
        const TextureCoordinateSettings& uv = *mapCoords[i];
        setIntUniform(program, uvSetNames[i], std::clamp(uv.texCoord, 0, 1));
        const GLint transformLocation = glGetUniformLocation(program.id(), uvTransformNames[i]);
        if (transformLocation >= 0)
            glUniform4f(transformLocation, uv.offsetX, uv.offsetY, uv.scaleX, uv.scaleY);
        setFloatUniform(program, uvRotationNames[i], uv.rotation);
    }
    if (maps) {
        setVec3Uniform(program, "uEmissiveFactor",
                maps->emissiveFactor.x, maps->emissiveFactor.y, maps->emissiveFactor.z);
        setFloatUniform(program, "uNormalScale", maps->normalScale);
    } else {
        setVec3Uniform(program, "uEmissiveFactor", 0.0f, 0.0f, 0.0f);
        setFloatUniform(program, "uNormalScale", 1.0f);
    }
    glActiveTexture(GL_TEXTURE0);
}

bool Renderer::setMeshLODs(uint32_t objectId,
                         const std::vector<MeshLodLevel>& levels) {
    if (objectId == 0 || levels.empty() || !levels.front().mesh.isValid()) return false;
    std::vector<MeshLodLevel> copy = levels;
    std::sort(copy.begin(), copy.end(),
            [](const MeshLodLevel& a, const MeshLodLevel& b) {
                return a.switchDistance < b.switchDistance;
            });
    copy.front().switchDistance = 0.0f;
    const size_t baseVertexCount = copy.front().mesh.vertexCount();
    for (const MeshLodLevel& level : copy) {
        if (!std::isfinite(level.switchDistance) || level.switchDistance < 0.0f)
            return false;
        if (level.triangleIndices.empty()) {
            if (!level.mesh.isValid()) return false;
        } else {
            if (level.triangleIndices.size() < 3 || level.triangleIndices.size() % 3 != 0)
                return false;
            for (uint32_t index : level.triangleIndices)
                if (index >= baseVertexCount) return false;
        }
    }
    meshLods_[objectId] = std::move(copy);
    activeMeshLOD_[objectId] = 0;
    if (!uploadMesh(objectId, meshLods_[objectId].front().mesh)) {
        meshLods_.erase(objectId);
        activeMeshLOD_.erase(objectId);
        return false;
    }
    return true;
}

bool Renderer::updateMeshLODs(uint32_t objectId,
                              const std::vector<MeshLodLevel>& levels) {
    if (objectId == 0 || levels.empty() || !levels.front().mesh.isValid())
        return false;
    std::vector<MeshLodLevel> copy = levels;
    std::sort(copy.begin(), copy.end(),
            [](const MeshLodLevel& a, const MeshLodLevel& b) {
                return a.switchDistance < b.switchDistance;
            });
    copy.front().switchDistance = 0.0f;
    const size_t baseVertexCount = copy.front().mesh.vertexCount();
    for (const MeshLodLevel& level : copy) {
        if (!std::isfinite(level.switchDistance) || level.switchDistance < 0.0f)
            return false;
        if (level.triangleIndices.empty()) {
            if (!level.mesh.isValid() || level.mesh.vertexCount() != baseVertexCount)
                return false;
        } else {
            if (level.triangleIndices.size() < 3 || level.triangleIndices.size() % 3 != 0)
                return false;
            for (uint32_t index : level.triangleIndices)
                if (index >= baseVertexCount) return false;
        }
    }
    size_t active = 0;
    const auto previous = activeMeshLOD_.find(objectId);
    if (previous != activeMeshLOD_.end())
        active = std::min(previous->second, copy.size() - 1);
    meshLods_[objectId] = std::move(copy);
    activeMeshLOD_[objectId] = active;
    const MeshLodLevel& level = meshLods_[objectId][active];
    Mesh indexOnlyMesh;
    const Mesh* selected = &level.mesh;
    if (!level.triangleIndices.empty()) {
        const auto& baseMesh = meshLods_[objectId].front().mesh;
        indexOnlyMesh.setData(baseMesh.getVertices(), level.triangleIndices);
        selected = &indexOnlyMesh;
    }
    if (!selected->isValid()) return false;
    const auto gpu = gpuBuffers_.find(objectId);
    if (gpu != gpuBuffers_.end() && gpu->second.valid &&
        gpu->second.vertexCount == static_cast<GLsizei>(selected->vertexCount()) &&
        gpu->second.indexCount == static_cast<GLsizei>(selected->indexCount())) {
        return updateMeshVertices(objectId, *selected);
    }
    return uploadMesh(objectId, *selected);
}

void Renderer::selectMeshLOD(const SceneObject& object, const Camera& camera) {
    if (!settings_.enableLod) return;
    const auto found = meshLods_.find(object.id);
    if (found == meshLods_.end() || found->second.empty()) return;
    const float distance = length(camera.position - object.transform.position);
    size_t desired = 0;
    for (size_t i = 1; i < found->second.size(); ++i) {
        if (distance >= found->second[i].switchDistance) desired = i;
        else break;
    }
    const auto active = activeMeshLOD_.find(object.id);
    if (active != activeMeshLOD_.end() && active->second == desired) return;
    const MeshLodLevel& level = found->second[desired];
    Mesh indexOnlyMesh;
    const Mesh* selected = &level.mesh;
    if (!level.triangleIndices.empty()) {
        indexOnlyMesh.setData(found->second.front().mesh.getVertices(),
                              level.triangleIndices);
        selected = &indexOnlyMesh;
    }
    if (selected->isValid() && uploadMesh(object.id, *selected)) {
        activeMeshLOD_[object.id] = desired;
        ++statistics_.lodTransitions;
    }
}

bool Renderer::ensureObjectGPU(const SceneObject& object) {
    auto found = gpuBuffers_.find(object.id);
    if (found != gpuBuffers_.end() && found->second.valid) {
        return true;
    }

    Mesh mesh = buildMeshForObject(object);
    if (!mesh.isValid()) {
        NOVA_LOGE("Invalid mesh for object %u (%s)", object.id, object.name.c_str());
        return false;
    }

    return uploadMesh(object.id, mesh);
}

bool Renderer::uploadMesh(uint32_t objectId, const Mesh& mesh) {
    if (!mesh.isValid()) return false;

    auto previousBuffer = gpuBuffers_.find(objectId);
    if (previousBuffer != gpuBuffers_.end()) {
        if (statistics_.gpuMemoryBytes >= previousBuffer->second.memoryBytes)
            statistics_.gpuMemoryBytes -= previousBuffer->second.memoryBytes;
        else
            statistics_.gpuMemoryBytes = 0;
        releaseGPUBuffer(previousBuffer->second);
        gpuBuffers_.erase(previousBuffer);
    }

    GPUBuffer buffer;

    const auto& vertices = mesh.getVertices();
    const auto& indices = mesh.getIndices();

    std::vector<uint32_t> edges;
    std::unordered_set<uint64_t> uniqueEdges;

    auto addEdge = [&](uint32_t a, uint32_t b) {
        uint32_t low = std::min(a, b);
        uint32_t high = std::max(a, b);
        uint64_t key = (static_cast<uint64_t>(low) << 32) | high;

        if (uniqueEdges.insert(key).second) {
            edges.push_back(a);
            edges.push_back(b);
        }
    };

    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        uint32_t a = indices[i];
        uint32_t b = indices[i + 1];
        uint32_t c = indices[i + 2];

        addEdge(a, b);
        addEdge(b, c);
        addEdge(c, a);
    }

    glGenVertexArrays(1, &buffer.vao);
    glGenBuffers(1, &buffer.vertexBuffer);
    glGenBuffers(1, &buffer.indexBuffer);
    glGenBuffers(1, &buffer.edgeIndexBuffer);

    glBindVertexArray(buffer.vao);

    glBindBuffer(GL_ARRAY_BUFFER, buffer.vertexBuffer);
    glBufferData(
        GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(vertices.size() * sizeof(nova::Vertex)),
        vertices.data(),
        GL_STATIC_DRAW
    );

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(
        0, 3, GL_FLOAT, GL_FALSE, sizeof(nova::Vertex),
        reinterpret_cast<void*>(offsetof(nova::Vertex, position))
    );

    glEnableVertexAttribArray(1);
    glVertexAttribPointer(
        1, 3, GL_FLOAT, GL_FALSE, sizeof(nova::Vertex),
        reinterpret_cast<void*>(offsetof(nova::Vertex, normal))
    );

    glEnableVertexAttribArray(2);
    glVertexAttribPointer(
        2, 2, GL_FLOAT, GL_FALSE, sizeof(nova::Vertex),
        reinterpret_cast<void*>(offsetof(nova::Vertex, u))
    );
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(
        3, 2, GL_FLOAT, GL_FALSE, sizeof(nova::Vertex),
        reinterpret_cast<void*>(offsetof(nova::Vertex, u1))
    );

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buffer.indexBuffer);
    glBufferData(
        GL_ELEMENT_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(indices.size() * sizeof(uint32_t)),
        indices.data(),
        GL_STATIC_DRAW
    );

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buffer.edgeIndexBuffer);
    glBufferData(
        GL_ELEMENT_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(edges.size() * sizeof(uint32_t)),
        edges.data(),
        GL_STATIC_DRAW
    );

    glBindVertexArray(0);

    buffer.indexCount = static_cast<GLsizei>(indices.size());
    buffer.edgeIndexCount = static_cast<GLsizei>(edges.size());
    buffer.vertexCount = static_cast<GLsizei>(vertices.size());
    if (mesh.getBounds().valid) {
        buffer.localBoundsMinimum = mesh.getBounds().minimum;
        buffer.localBoundsMaximum = mesh.getBounds().maximum;
        buffer.hasBounds = true;
    }
    buffer.valid = true;

    buffer.memoryBytes = vertices.size() * sizeof(nova::Vertex) +
            indices.size() * sizeof(uint32_t) +
            edges.size() * sizeof(uint32_t);
    gpuBuffers_[objectId] = buffer;
    statistics_.gpuMemoryBytes += buffer.memoryBytes;

    return true;
}

bool Renderer::updateMeshVertices(uint32_t objectId,const Mesh& mesh) {
    if(!mesh.isValid())return false;
    auto found=gpuBuffers_.find(objectId);
    if(found==gpuBuffers_.end()||!found->second.valid)return false;
    GPUBuffer& buffer=found->second;
    const auto& vertices=mesh.getVertices();
    const auto& indices=mesh.getIndices();
    if(vertices.size()!=static_cast<size_t>(buffer.vertexCount) ||
       indices.size()!=static_cast<size_t>(buffer.indexCount))return false;
    glBindBuffer(GL_ARRAY_BUFFER,buffer.vertexBuffer);
    glBufferSubData(GL_ARRAY_BUFFER,0,
            static_cast<GLsizeiptr>(vertices.size()*sizeof(nova::Vertex)),
            vertices.data());
    glBindBuffer(GL_ARRAY_BUFFER,0);
    if (mesh.getBounds().valid) {
        buffer.localBoundsMinimum = mesh.getBounds().minimum;
        buffer.localBoundsMaximum = mesh.getBounds().maximum;
        buffer.hasBounds = true;
    }
    return glGetError()==GL_NO_ERROR;
}

bool Renderer::uploadMaterialTextures(uint32_t objectId,
                                            const MaterialTextureSet& textures) {
    if (objectId == 0) return false;
    GPUMaterialTextures gpu;
    gpu.emissiveFactor = textures.emissiveFactor;
    gpu.normalScale = std::clamp(textures.normalScale, 0.0f, 2.0f);
    gpu.baseColorSampledLinear = textures.baseColor.sampledLinear;
    gpu.emissiveSampledLinear = textures.emissive.sampledLinear;
    gpu.samplers[0] = textures.baseColorSampler;
    gpu.samplers[1] = textures.normalSampler;
    gpu.samplers[2] = textures.metallicRoughnessSampler;
    gpu.samplers[3] = textures.emissiveSampler;
    gpu.coordinates[0] = textures.baseColorCoordinates;
    gpu.coordinates[1] = textures.normalCoordinates;
    gpu.coordinates[2] = textures.metallicRoughnessCoordinates;
    gpu.coordinates[3] = textures.emissiveCoordinates;

    auto hasExtension = [](const char* extension) {
        const char* all = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
        if (!all || !extension) return false;
        const size_t n = std::strlen(extension);
        const char* found = all;
        while ((found = std::strstr(found, extension)) != nullptr) {
            const bool left = found == all || found[-1] == ' ';
            const bool right = found[n] == '\0' || found[n] == ' ';
            if (left && right) return true;
            found += n;
        }
        return false;
    };

    auto upload = [&](const TexturePixels& image,
                      const TextureSamplerSettings& sampler,
                      GLuint& texture) -> bool {
        if (!image.valid()) return true;
        const bool astcLdr = image.compressedInternalFormat >= 0x93B0u &&
                image.compressedInternalFormat <= 0x93BDu;
        const bool astcSrgb = image.compressedInternalFormat >= 0x93D0u &&
                image.compressedInternalFormat <= 0x93DDu;
        if (astcLdr || astcSrgb) {
            if (!hasExtension("GL_KHR_texture_compression_astc_ldr") &&
                !hasExtension("GL_OES_texture_compression_astc")) return false;
        }
        glGenTextures(1, &texture);
        if (texture == 0) return false;
        glBindTexture(GL_TEXTURE_2D, texture);
        GLint minFilter = sampler.minFilter;
        const bool hasMipChain = image.compressedInternalFormat != 0
                ? image.compressedLevels.size() > 1 : true;
        if (!hasMipChain && (minFilter == 9984 || minFilter == 9985 ||
                            minFilter == 9986 || minFilter == 9987))
            minFilter = (minFilter == 9984 || minFilter == 9986) ? GL_NEAREST : GL_LINEAR;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, minFilter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER,
                sampler.magFilter == 9728 ? GL_NEAREST : GL_LINEAR);
        auto validWrap = [](int value) {
            return value == 33071 || value == 33648 || value == 10497;
        };
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S,
                validWrap(sampler.wrapS) ? sampler.wrapS : GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T,
                validWrap(sampler.wrapT) ? sampler.wrapT : GL_REPEAT);
        if (image.compressedInternalFormat != 0) {
            for (size_t level = 0; level < image.compressedLevels.size(); ++level) {
                const TextureMipLevel& mip = image.compressedLevels[level];
                glCompressedTexImage2D(GL_TEXTURE_2D, static_cast<GLint>(level),
                        image.compressedInternalFormat, mip.width, mip.height, 0,
                        static_cast<GLsizei>(mip.bytes.size()), mip.bytes.data());
            }
        } else {
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, image.width, image.height,
                         0, GL_RGBA, GL_UNSIGNED_BYTE, image.rgba.data());
            if (minFilter == GL_NEAREST_MIPMAP_NEAREST ||
                minFilter == GL_LINEAR_MIPMAP_NEAREST ||
                minFilter == GL_NEAREST_MIPMAP_LINEAR ||
                minFilter == GL_LINEAR_MIPMAP_LINEAR) glGenerateMipmap(GL_TEXTURE_2D);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        }
        const GLenum error = glGetError();
        glBindTexture(GL_TEXTURE_2D, 0);
        if (error != GL_NO_ERROR) {
            glDeleteTextures(1, &texture);
            texture = 0;
            return false;
        }
        return true;
    };

    if (!upload(textures.baseColor, gpu.samplers[0], gpu.baseColor) ||
        !upload(textures.normal, gpu.samplers[1], gpu.normal) ||
        !upload(textures.metallicRoughness, gpu.samplers[2], gpu.metallicRoughness) ||
        !upload(textures.emissive, gpu.samplers[3], gpu.emissive)) {
        GLuint cleanup[] = {gpu.baseColor, gpu.normal, gpu.metallicRoughness, gpu.emissive};
        for (GLuint id : cleanup) if (id) glDeleteTextures(1, &id);
        return false;
    }
    releaseMaterialTextures(objectId);
    gpu.memoryBytes = textures.baseColor.byteSize() + textures.normal.byteSize() +
            textures.metallicRoughness.byteSize() + textures.emissive.byteSize();
    statistics_.gpuMemoryBytes += gpu.memoryBytes;
    materialTextures_[objectId] = gpu;
    return true;
}

void Renderer::releaseMaterialTextures(uint32_t objectId) {
    auto found = materialTextures_.find(objectId);
    if (found == materialTextures_.end()) return;
    if (statistics_.gpuMemoryBytes >= found->second.memoryBytes)
        statistics_.gpuMemoryBytes -= found->second.memoryBytes;
    else
        statistics_.gpuMemoryBytes = 0;
    GLuint textures[] = {found->second.baseColor, found->second.normal,
                         found->second.metallicRoughness, found->second.emissive};
    for (GLuint texture : textures) {
        if (texture) glDeleteTextures(1, &texture);
    }
    materialTextures_.erase(found);
}

void Renderer::releaseGPUBuffer(GPUBuffer& buffer) {
    if (buffer.edgeIndexBuffer) glDeleteBuffers(1, &buffer.edgeIndexBuffer);
    if (buffer.indexBuffer) glDeleteBuffers(1, &buffer.indexBuffer);
    if (buffer.vertexBuffer) glDeleteBuffers(1, &buffer.vertexBuffer);
    if (buffer.vao) glDeleteVertexArrays(1, &buffer.vao);

    buffer = GPUBuffer{};
}

void Renderer::releaseMesh(uint32_t objectId) {
    meshLods_.erase(objectId);
    activeMeshLOD_.erase(objectId);
    releaseMaterialTextures(objectId);
    auto found = gpuBuffers_.find(objectId);
    if (found == gpuBuffers_.end()) return;

    if (statistics_.gpuMemoryBytes >= found->second.memoryBytes)
        statistics_.gpuMemoryBytes -= found->second.memoryBytes;
    else
        statistics_.gpuMemoryBytes = 0;
    releaseGPUBuffer(found->second);
    gpuBuffers_.erase(found);
}

void Renderer::releaseAllMeshes() {
    std::vector<uint32_t> textureIds;
    textureIds.reserve(materialTextures_.size());
    for (const auto& entry : materialTextures_) textureIds.push_back(entry.first);
    for (uint32_t id : textureIds) releaseMaterialTextures(id);
    for (auto& entry : gpuBuffers_) {
        releaseGPUBuffer(entry.second);
    }

    gpuBuffers_.clear();
    meshLods_.clear();
    activeMeshLOD_.clear();
    statistics_.gpuMemoryBytes = 0;
}

void Renderer::renderShadowMap(
    Scene& scene,
    const Camera& camera
) {
    if (!settings_.showShadows ||
        !settings_.useShadowMapping ||
        !shadowTarget_.valid) {
        return;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, shadowTarget_.framebuffer);
    glViewport(
        0, 0,
        shadowTarget_.resolution,
        shadowTarget_.resolution
    );

    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_FRONT);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(2.0f, 4.0f);

    shadowProgram_.use();

    Mat4 lightVP = calculateLightViewProjection();
    setMatrixUniform(shadowProgram_, "uLightViewProjection", lightVP);

    const rendering::Frustum lightFrustum =
            rendering::Frustum::fromViewProjection(lightVP);
    for (const SceneObject& object : scene.getObjects()) {
        if (!object.visible || !object.castsShadow ||
            object.material.alphaMode == MaterialAlphaMode::Blend) continue;
        selectMeshLOD(object, camera);
        if (!ensureObjectGPU(object)) continue;

        GPUBuffer& buffer = gpuBuffers_[object.id];
        if (settings_.enableFrustumCulling && buffer.hasBounds) {
            const rendering::Bounds3 local{buffer.localBoundsMinimum,
                                           buffer.localBoundsMaximum};
            if (!lightFrustum.intersects(rendering::transformBounds(local, object.transform)))
                continue;
        }

        bindObjectUniforms(shadowProgram_, object);
        if (object.material.doubleSided) {
            glDisable(GL_CULL_FACE);
        } else {
            glEnable(GL_CULL_FACE);
            glCullFace(GL_FRONT);
        }

        glBindVertexArray(buffer.vao);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buffer.indexBuffer);
        glDrawElements(
            GL_TRIANGLES,
            buffer.indexCount,
            GL_UNSIGNED_INT,
            nullptr
        );

        ++statistics_.shadowDrawCalls;
        glEnable(GL_CULL_FACE);
        glCullFace(GL_FRONT);
    }

    glBindVertexArray(0);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glCullFace(GL_BACK);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Renderer::renderSky(const Camera& camera) {
    if (!settings_.showSky) {
        // Neutral Blender-like solid viewport background.
        glClearColor(0.055f, 0.060f, 0.068f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        return;
    }

    Mat4 viewProjection = multiplyMatrix(
        camera.projectionMatrix(
            static_cast<float>(width_) / static_cast<float>(height_)
        ),
        camera.viewMatrix()
    );

    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);

    skyProgram_.use();
    setMatrixUniform(skyProgram_, "uViewProjection", viewProjection);
    setVec3Uniform(
        skyProgram_, "uCameraPosition",
        camera.position.x, camera.position.y, camera.position.z
    );
    setVec3Uniform(
        skyProgram_, "uSunDirection",
        -lightDirection_[0], -lightDirection_[1], -lightDirection_[2]
    );

    glBindVertexArray(fullscreenVAO_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    glBindVertexArray(0);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);

    ++statistics_.drawCalls;
}

void Renderer::renderGrid(const Camera& camera) {
    if (!settings_.showGrid || !gridVAO_) return;

    Mat4 viewProjection = multiplyMatrix(
        camera.projectionMatrix(
            static_cast<float>(width_) / static_cast<float>(height_)
        ),
        camera.viewMatrix()
    );

    gridProgram_.use();
    setMatrixUniform(gridProgram_, "uViewProjection", viewProjection);

    GLint colorLocation = glGetUniformLocation(gridProgram_.id(), "uGridColor");
    if (colorLocation >= 0) {
        glUniform4f(colorLocation, 0.30f, 0.32f, 0.34f, 0.62f);
    }

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);

    glBindVertexArray(gridVAO_);
    glDrawArrays(GL_LINES, 0, gridVertexCount_);

    glBindVertexArray(0);

    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);

    // Blender-style world axes: X red and Z green, both aligned to the grid.
    std::vector<RenderLine> axes;
    axes.reserve(2);
    axes.push_back({-1000.0f, 0.018f, 0.0f, 1000.0f, 0.018f, 0.0f,
                    0.72f, 0.20f, 0.19f, 0.95f});
    axes.push_back({0.0f, 0.018f, -1000.0f, 0.0f, 0.018f, 1000.0f,
                    0.35f, 0.62f, 0.24f, 0.95f});
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    drawLines(axes, camera);
    glDepthMask(GL_TRUE);

    ++statistics_.drawCalls;
}

void Renderer::renderObject(
    Scene& scene,
    const SceneObject& object,
    const Camera& camera,
    bool selectionPass,
    bool shadowPass
) {
    (void)scene;
    (void)camera;

    if (!object.visible) return;
    if (!ensureObjectGPU(object)) return;

    const bool transparent = !selectionPass && !shadowPass &&
            object.material.alphaMode == MaterialAlphaMode::Blend;
    if (transparent) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
    } else {
        glDisable(GL_BLEND);
        glDepthMask(GL_TRUE);
    }
    if (object.material.doubleSided) glDisable(GL_CULL_FACE);
    else { glEnable(GL_CULL_FACE); glCullFace(GL_BACK); }

    GPUBuffer& buffer = gpuBuffers_[object.id];

    if (shadowPass) {
        shadowProgram_.use();
        bindObjectUniforms(shadowProgram_, object);
    } else if (selectionPass) {
        selectionMaskProgram_.use();
        bindCameraUniforms(selectionMaskProgram_, camera);
        bindObjectUniforms(selectionMaskProgram_, object);
    } else {
        sceneProgram_.use();

        bindCameraUniforms(sceneProgram_, camera);
        bindObjectUniforms(sceneProgram_, object);

        setVec3Uniform(
            sceneProgram_,
            "uCameraPosition",
            camera.position.x,
            camera.position.y,
            camera.position.z
        );

        Mat4 lightVP = calculateLightViewProjection();
        setMatrixUniform(sceneProgram_, "uLightViewProjection", lightVP);

        setVec3Uniform(
            sceneProgram_,
            "uLightDirection",
            lightDirection_[0],
            lightDirection_[1],
            lightDirection_[2]
        );

        setVec3Uniform(
            sceneProgram_,
            "uLightColor",
            lightColor_[0],
            lightColor_[1],
            lightColor_[2]
        );

        setVec3Uniform(
            sceneProgram_,
            "uAmbientColor",
            ambientColor_[0],
            ambientColor_[1],
            ambientColor_[2]
        );

        setIntUniform(
            sceneProgram_,
            "uUseShadows",
            settings_.showShadows && settings_.useShadowMapping &&
            shadowTarget_.valid ? 1 : 0
        );

        setIntUniform(sceneProgram_, "uViewMode", viewMode_);
        setFloatUniform(sceneProgram_, "uShadowStrength", settings_.shadowStrength);
        setFloatUniform(sceneProgram_, "uExposure", settings_.exposure);

        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, shadowTarget_.depthTexture);
        setIntUniform(sceneProgram_, "uShadowMap", 1);
        glActiveTexture(GL_TEXTURE0);
    }

    glBindVertexArray(buffer.vao);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buffer.indexBuffer);

    glDrawElements(
        GL_TRIANGLES,
        buffer.indexCount,
        GL_UNSIGNED_INT,
        nullptr
    );

    if (!selectionPass && !shadowPass) {
        ++statistics_.drawCalls;
        statistics_.triangles +=
            static_cast<uint32_t>(buffer.indexCount / 3);
        statistics_.vertices +=
            static_cast<uint32_t>(buffer.vertexCount);
        if (!selectionPass && !shadowPass) ++statistics_.visibleObjects;
    }

    glBindVertexArray(0);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
}

void Renderer::renderAllObjects(
    Scene& scene,
    const Camera& camera,
    bool selectionPass,
    bool shadowPass
) {
    const Mat4 viewProjection = multiplyMatrix(
            camera.projectionMatrix(static_cast<float>(width_) /
                                    static_cast<float>(std::max(height_, 1))),
            camera.viewMatrix());
    const rendering::Frustum frustum =
            rendering::Frustum::fromViewProjection(viewProjection);
    std::vector<const SceneObject*> renderOrder;
    renderOrder.reserve(scene.getObjects().size());
    for (const SceneObject& object : scene.getObjects()) renderOrder.push_back(&object);
    if (!selectionPass && !shadowPass) {
        std::stable_sort(renderOrder.begin(), renderOrder.end(),
                [&](const SceneObject* a, const SceneObject* b) {
            const bool aBlend = a->material.alphaMode == MaterialAlphaMode::Blend;
            const bool bBlend = b->material.alphaMode == MaterialAlphaMode::Blend;
            if (aBlend != bBlend) return !aBlend;
            if (!aBlend) return false;
            const float da = length(a->transform.position - camera.position);
            const float db = length(b->transform.position - camera.position);
            return da > db;
        });
    }
    for (const SceneObject* objectPointer : renderOrder) {
        const SceneObject& object = *objectPointer;
        if (!object.visible) continue;
        if (selectionPass && object.id != scene.selectedId()) continue;
        if (shadowPass && (!object.castsShadow || object.material.alphaMode == MaterialAlphaMode::Blend)) continue;
        if (selectionPass && object.material.alphaMode == MaterialAlphaMode::Blend) continue;
        selectMeshLOD(object, camera);
        if (!ensureObjectGPU(object)) continue;

        if (!selectionPass && !shadowPass && settings_.enableFrustumCulling) {
            const GPUBuffer& buffer = gpuBuffers_[object.id];
            if (buffer.hasBounds) {
                const rendering::Bounds3 local{buffer.localBoundsMinimum,
                                               buffer.localBoundsMaximum};
                const rendering::Bounds3 world = rendering::transformBounds(
                        local, object.transform);
                if (!frustum.intersects(world)) {
                    ++statistics_.culledObjects;
                    continue;
                }
            }
        }

        renderObject(
            scene,
            object,
            camera,
            selectionPass,
            shadowPass
        );
    }
}

void Renderer::renderScenePass(
    Scene& scene,
    const Camera& camera
) {
    // Opaque sky and scene rendering must never inherit overlay blending.
    glDisable(GL_BLEND);
    glBindFramebuffer(GL_FRAMEBUFFER, sceneTarget_.framebuffer);
    glViewport(0, 0, width_, height_);

    // Clear the off-screen level viewport before drawing the sky and scene.
    // Without this, a failed/partial sky pass can leave the scene texture black
    // or containing undefined pixels that are then composited to the screen.
    glClearColor(clearR_, clearG_, clearB_, clearA_);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);

    renderSky(camera);

    glClear(GL_DEPTH_BUFFER_BIT);

    renderAllObjects(scene, camera, false, false);
    renderGrid(camera);

    if (settings_.showBounds) {
        renderBounds(scene, camera);
    }

    if (settings_.showWireframe || viewMode_ == 2) {
        renderWireframe(scene, camera);
    }
}

void Renderer::renderSelectionMask(
    Scene& scene,
    const Camera& camera
) {
    if (!settings_.useSelectionMask ||
        !settings_.showSelectionOutline ||
        scene.selected() == nullptr ||
        !selectionTarget_.valid) {
        return;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, selectionTarget_.framebuffer);
    glViewport(0, 0, width_, height_);

    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);

    renderAllObjects(scene, camera, true, false);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Renderer::renderSelectionOutline() {
    if (!sceneTarget_.valid) return;

    glDisable(GL_BLEND);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, width_, height_);

    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);

    outlineProgram_.use();

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, sceneTarget_.colorTexture);
    setIntUniform(outlineProgram_, "uScene", 0);

    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, selectionTarget_.colorTexture);
    setIntUniform(outlineProgram_, "uMask", 1);

    GLint texelLocation = glGetUniformLocation(
        outlineProgram_.id(), "uTexelSize"
    );

    if (texelLocation >= 0) {
        glUniform2f(
            texelLocation,
            1.0f / static_cast<float>(width_),
            1.0f / static_cast<float>(height_)
        );
    }

    setFloatUniform(
        outlineProgram_,
        "uThickness",
        settings_.outlineThickness
    );

    setIntUniform(
        outlineProgram_,
        "uHasSelection",
        settings_.showSelectionOutline ? 1 : 0
    );

    glBindVertexArray(fullscreenVAO_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);

    glActiveTexture(GL_TEXTURE0);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);

    ++statistics_.drawCalls;
}

void Renderer::renderComposite() {
    renderSelectionOutline();
}

void Renderer::renderWireframe(
    Scene& scene,
    const Camera& camera
) {
    Mat4 viewProjection = multiplyMatrix(
        camera.projectionMatrix(
            static_cast<float>(width_) / static_cast<float>(height_)
        ),
        camera.viewMatrix()
    );

    glEnable(GL_DEPTH_TEST);
    glPolygonOffset(-1.0f, -1.0f);

    for (const SceneObject& object : scene.getObjects()) {
        if (!object.visible || !ensureObjectGPU(object)) continue;

        GPUBuffer& buffer = gpuBuffers_[object.id];

        lineProgram_.use();
        setMatrixUniform(lineProgram_, "uViewProjection", viewProjection);

        glBindVertexArray(buffer.vao);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buffer.edgeIndexBuffer);

        GLint colorLocation = glGetAttribLocation(lineProgram_.id(), "aColor");
        (void)colorLocation;

        glBindBuffer(GL_ARRAY_BUFFER, lineVBO_);

        glDrawElements(
            GL_LINES,
            buffer.edgeIndexCount,
            GL_UNSIGNED_INT,
            nullptr
        );

        // The edge pass uses a dedicated simple color program below.
        // A constant orange-gray wireframe is applied by the line shader.
    }

    glBindVertexArray(0);
}

void Renderer::addBoundingBoxLines(
    const SceneObject& object,
    std::vector<RenderLine>& output
) {
    const float hx = std::fabs(object.transform.scale.x) * 0.5f;
    const float hy = std::fabs(object.transform.scale.y) * 0.5f;
    const float hz = std::fabs(object.transform.scale.z) * 0.5f;

    nova::Vec3 corners[8] = {
        {-hx, -hy, -hz},
        { hx, -hy, -hz},
        { hx,  hy, -hz},
        {-hx,  hy, -hz},
        {-hx, -hy,  hz},
        { hx, -hy,  hz},
        { hx,  hy,  hz},
        {-hx,  hy,  hz}
    };

    Mat4 model = makeModelMatrix(object.transform);

    auto transformPoint = [&](const nova::Vec3& point) {
        nova::Vec3 result;

        result.x = model.m[0] * point.x +
                   model.m[4] * point.y +
                   model.m[8] * point.z +
                   model.m[12];

        result.y = model.m[1] * point.x +
                   model.m[5] * point.y +
                   model.m[9] * point.z +
                   model.m[13];

        result.z = model.m[2] * point.x +
                   model.m[6] * point.y +
                   model.m[10] * point.z +
                   model.m[14];

        return result;
    };

    const int edges[12][2] = {
        {0,1},{1,2},{2,3},{3,0},
        {4,5},{5,6},{6,7},{7,4},
        {0,4},{1,5},{2,6},{3,7}
    };

    for (const auto& edge : edges) {
        nova::Vec3 a = transformPoint(corners[edge[0]]);
        nova::Vec3 b = transformPoint(corners[edge[1]]);

        output.push_back({
            a.x, a.y, a.z,
            b.x, b.y, b.z,
            0.1f, 0.85f, 1.0f, 1.0f
        });
    }
}

void Renderer::drawLines(
    const std::vector<RenderLine>& lines,
    const Camera& camera
) {
    if (lines.empty() || !lineVAO_) return;

    std::vector<LineVertex> vertices;
    vertices.reserve(lines.size() * 2);

    for (const RenderLine& line : lines) {
        vertices.push_back({
            line.x1, line.y1, line.z1,
            line.r, line.g, line.b, line.a
        });

        vertices.push_back({
            line.x2, line.y2, line.z2,
            line.r, line.g, line.b, line.a
        });
    }

    Mat4 viewProjection = multiplyMatrix(
        camera.projectionMatrix(
            static_cast<float>(width_) / static_cast<float>(height_)
        ),
        camera.viewMatrix()
    );

    lineProgram_.use();
    setMatrixUniform(lineProgram_, "uViewProjection", viewProjection);

    glBindVertexArray(lineVAO_);
    glBindBuffer(GL_ARRAY_BUFFER, lineVBO_);
    glBufferData(
        GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(vertices.size() * sizeof(LineVertex)),
        vertices.data(),
        GL_DYNAMIC_DRAW
    );

    glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(vertices.size()));

    glBindVertexArray(0);
    ++statistics_.drawCalls;
}

void Renderer::renderBounds(
    Scene& scene,
    const Camera& camera
) {
    frameLines_.clear();

    for (const SceneObject& object : scene.getObjects()) {
        if (object.visible) {
            addBoundingBoxLines(object, frameLines_);
        }
    }

    drawLines(frameLines_, camera);
}

void Renderer::updateStatistics(const Scene& scene) {
    static auto previousTime = std::chrono::steady_clock::now();

    auto now = std::chrono::steady_clock::now();
    float delta = std::chrono::duration<float>(now - previousTime).count();
    previousTime = now;

    if (delta > 0.0f && delta < 1.0f) {
        statistics_.frameTimeMs = delta * 1000.0f;
        statistics_.fps = 1.0f / delta;
    }

    // Visible count is incremented only when an object survives culling
    // and is actually submitted to the scene pass.
    statistics_.visibleObjects = 0;
    (void)scene;
}

void Renderer::setSculptCursor(bool visible, const Vec3& point, const Vec3& normal, float radius) {
    sculptCursorVisible_ = visible;
    sculptCursorPoint_ = point;
    sculptCursorNormal_ = normalize(normal);
    if (length(sculptCursorNormal_) < 0.0001f) sculptCursorNormal_ = Vec3(0.0f, 1.0f, 0.0f);
    sculptCursorRadius_ = std::clamp(radius, 0.005f, 5.0f);
}

void Renderer::render(Scene& scene, Camera& camera) {
    if (!initialized_ || !viewportEnabled_) return;

    const auto frameStart = std::chrono::steady_clock::now();
    updateStatistics(scene);
    statistics_.culledObjects = 0;
    statistics_.lodTransitions = 0;
    statistics_.shadowPassTimeMs = 0.0f;
    statistics_.scenePassTimeMs = 0.0f;

    auto passStart = std::chrono::steady_clock::now();
    renderShadowMap(scene, camera);
    statistics_.shadowPassTimeMs = std::chrono::duration<float, std::milli>(
            std::chrono::steady_clock::now() - passStart).count();

    passStart = std::chrono::steady_clock::now();
    renderScenePass(scene, camera);
    statistics_.scenePassTimeMs = std::chrono::duration<float, std::milli>(
            std::chrono::steady_clock::now() - passStart).count();

    const bool hasVisibleSelection = settings_.useSelectionMask &&
        settings_.showSelectionOutline && scene.selected() != nullptr;
    if (hasVisibleSelection) {
        renderSelectionMask(scene, camera);
    } else if (selectionTarget_.valid) {
        // Never composite a mask from the previous selected actor. A stale mask
        // was leaving an orange outline behind after deselection or object deletion.
        glBindFramebuffer(GL_FRAMEBUFFER, selectionTarget_.framebuffer);
        glViewport(0, 0, width_, height_);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    renderComposite();

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, width_, height_);
    if (sculptCursorVisible_) {
        Vec3 n = normalize(sculptCursorNormal_);
        Vec3 ref = std::fabs(n.y) < 0.92f ? Vec3(0,1,0) : Vec3(1,0,0);
        Vec3 tangent = normalize(cross(n, ref));
        Vec3 bitangent = normalize(cross(n, tangent));
        std::vector<RenderLine> ring; ring.reserve(64);
        Vec3 center = sculptCursorPoint_ + n * 0.003f;
        for (int i=0;i<64;i++) {
            float a0=6.28318530718f*i/64.0f, a1=6.28318530718f*(i+1)/64.0f;
            Vec3 p0=center+(tangent*std::cos(a0)+bitangent*std::sin(a0))*sculptCursorRadius_;
            Vec3 p1=center+(tangent*std::cos(a1)+bitangent*std::sin(a1))*sculptCursorRadius_;
            ring.push_back({p0.x,p0.y,p0.z,p1.x,p1.y,p1.z,1.0f,0.62f,0.08f,1.0f});
        }
        glEnable(GL_DEPTH_TEST); glDepthMask(GL_FALSE); drawLines(ring,camera); glDepthMask(GL_TRUE);
    }
    statistics_.cpuRenderTimeMs = std::chrono::duration<float, std::milli>(
            std::chrono::steady_clock::now() - frameStart).count();
}

void Renderer::setViewMode(int mode) {
    viewMode_ = std::clamp(mode, 0, 7);

    settings_.showWireframe = viewMode_ == 2;

    if (viewMode_ == 1) {
        settings_.showShadows = false;
    } else if (viewMode_ == 0) {
        settings_.showShadows = true;
    }
}

int Renderer::getViewMode() const {
    return viewMode_;
}

void Renderer::setSettings(const RendererSettings& settings) {
    bool shadowResolutionChanged =
        settings_.shadowResolution != settings.shadowResolution;

    settings_ = settings;

    if (shadowResolutionChanged && initialized_) {
        createShadowTarget();
    }
}

const RendererSettings& Renderer::getSettings() const {
    return settings_;
}

const RendererStatistics& Renderer::statistics() const {
    return statistics_;
}

void Renderer::setClearColor(
    float r,
    float g,
    float b,
    float a
) {
    clearR_ = r;
    clearG_ = g;
    clearB_ = b;
    clearA_ = a;
}

void Renderer::setViewportEnabled(bool enabled) {
    viewportEnabled_ = enabled;
}

bool Renderer::isInitialized() const {
    return initialized_;
}

int Renderer::width() const {
    return width_;
}

int Renderer::height() const {
    return height_;
}
