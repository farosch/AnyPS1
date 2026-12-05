#version 450

layout(location = 0) in vec4 vertexColor;
layout(location = 1) in vec2 vertexUv;
layout(location = 0) out vec4 outColor;

layout(std430, set = 0, binding = 0) readonly buffer Vram {
    uint pixels[];
};

layout(push_constant) uniform DrawState {
    int textureFlags;
    int texturePageX;
    int texturePageY;
    int clut;
    int blendMode;
    int maskAnd;
    int maskOr;
    int textured;
    int rawTexture;
    int dither;
    int windowMaskX;
    int windowMaskY;
    int windowOffsetX;
    int windowOffsetY;
    int drawFlags;
} state;

int vramPixel(int x, int y)
{
    int packed = int(pixels[((y & 511) * 1024 + (x & 1023)) >> 1]);
    return (packed >> (((y & 511) * 1024 + (x & 1023)) & 1) * 16) & 65535;
}

vec3 unpackColor(int color)
{
    return vec3(
        color & 31,
        (color >> 5) & 31,
        (color >> 10) & 31) / 31.0;
}

int packColor(vec3 color)
{
    ivec3 value = ivec3(clamp(floor(color * 31.0 + 0.5), vec3(0.0), vec3(31.0)));
    return value.r | (value.g << 5) | (value.b << 10);
}

int ditherAdjustment(ivec2 point)
{
    int matrix[16] = int[16](
        -4, 0, -3, 1,
         2,-2,  3,-1,
        -3, 1, -4, 0,
         3,-1,  2,-2);
    return matrix[(point.y & 3) * 4 + (point.x & 3)];
}

int textureColor(ivec2 uv, out int transparent)
{
    int u = uv.x & 255;
    int v = uv.y & 255;
    if (state.windowMaskX != 0 || state.windowMaskY != 0) {
        u = (u & ~state.windowMaskX) | (state.windowOffsetX & state.windowMaskX);
        v = (v & ~state.windowMaskY) | (state.windowOffsetY & state.windowMaskY);
    }
    int texel;
    if ((state.textureFlags & 3) == 0) {
        int word = vramPixel(state.texturePageX + (u >> 2), state.texturePageY + v);
        int index = (word >> ((u & 3) * 4)) & 15;
        texel = vramPixel((state.clut & 63) * 16 + index, (state.clut >> 6) & 511);
    } else if ((state.textureFlags & 3) == 1) {
        int word = vramPixel(state.texturePageX + (u >> 1), state.texturePageY + v);
        int index = (word >> ((u & 1) * 8)) & 255;
        texel = vramPixel((state.clut & 63) * 16 + index, (state.clut >> 6) & 511);
    } else {
        texel = vramPixel(state.texturePageX + u, state.texturePageY + v);
    }
    transparent = texel == 0 ? 1 : 0;
    return texel;
}

void main()
{
    ivec2 point = ivec2(gl_FragCoord.xy);
    int old = vramPixel(point.x, point.y);
    int transparentTexture = 0;
    ivec3 source24 = ivec3(vertexColor.rgb * 255.0);
    if (state.dither != 0) {
        int shift = ditherAdjustment(point);
        source24 = clamp(source24 + ivec3(shift), ivec3(0), ivec3(255));
    }
    int source = (source24.r * 31 / 255) |
        ((source24.g * 31 / 255) << 5) |
        ((source24.b * 31 / 255) << 10);
    if (state.textured != 0) {
        int texel = textureColor(ivec2(vertexUv), transparentTexture);
        if (transparentTexture != 0) discard;
        if (state.rawTexture != 0) {
            source = texel;
        } else {
            ivec3 modulation = ivec3(vertexColor.rgb * 255.0);
            ivec3 value = min(ivec3(
                texel & 31,
                (texel >> 5) & 31,
                (texel >> 10) & 31) * modulation / 128, ivec3(31));
            source = value.r | (value.g << 5) | (value.b << 10) | (texel & 0x8000);
        }
    }
    if (state.maskAnd != 0 && (old & 0x8000) != 0) discard;
    int output15 = source;
    if ((state.drawFlags & 1) != 0 && (state.textured == 0 || (source & 0x8000) != 0)) {
        ivec3 src = ivec3(source & 31, (source >> 5) & 31, (source >> 10) & 31);
        ivec3 dst = ivec3(old & 31, (old >> 5) & 31, (old >> 10) & 31);
        if (state.blendMode == 0) src = (src + dst) >> 1;
        else if (state.blendMode == 1) src = min(src + dst, ivec3(31));
        else if (state.blendMode == 2) src = max(dst - src, ivec3(0));
        else src = min(src + dst / 4, ivec3(31));
        output15 = src.r | (src.g << 5) | (src.b << 10);
    }
    if (state.maskOr != 0 || (source & 0x8000) != 0) output15 |= 0x8000;
    outColor = vec4(unpackColor(output15), ((output15 & 0x8000) != 0) ? 1.0 : 0.0);
}
