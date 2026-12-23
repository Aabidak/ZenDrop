#version 440

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float stepX;
    float stepY;
};

layout(binding = 1) uniform sampler2D srcTex;

// 7-fetch hardware-bilinear separable 13-tap Gaussian convolution (sigma = 3.2 texels).
// Normalized weights sum to 1.00000000 (zero luminance drift, genuine spatial low-pass filter).
void main() {
    vec2 uv = qt_TexCoord0;
    vec2 d = vec2(stepX, stepY);

    vec2 o1 = d * 1.4634442;
    vec2 o2 = d * 3.4153731;
    vec2 o3 = d * 5.3688603;

    vec4 acc = texture(srcTex, uv) * 0.1300529;
    acc += (texture(srcTex, clamp(uv + o1, vec2(0.001), vec2(0.999))) +
            texture(srcTex, clamp(uv - o1, vec2(0.001), vec2(0.999)))) * 0.2308338;
    acc += (texture(srcTex, clamp(uv + o2, vec2(0.001), vec2(0.999))) +
            texture(srcTex, clamp(uv - o2, vec2(0.001), vec2(0.999)))) * 0.1433472;
    acc += (texture(srcTex, clamp(uv + o3, vec2(0.001), vec2(0.999))) +
            texture(srcTex, clamp(uv - o3, vec2(0.001), vec2(0.999)))) * 0.0607925;

    fragColor = acc * qt_Opacity;
}
