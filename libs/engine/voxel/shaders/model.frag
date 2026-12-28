#version 450
layout(location = 0) in vec2 vUv;
layout(location = 1) in float vShade;
layout(location = 2) in float vFog;
layout(location = 3) in float vDist;
layout(location = 4) in vec3 vTint;
layout(location = 5) in vec3 vNormal;
layout(location = 6) in vec3 vWorld;
layout(location = 7) in vec4 vShader; // x = liseré, y = émissif, z = opacité, w = pulsation

layout(set = 2, binding = 0) uniform sampler2D skinTexture;
layout(set = 3, binding = 0) uniform Params {
    vec4 fogColor;
    vec4 params;    // w = interval LOD (blocs)
    vec4 cameraPos; // w = direction du soleil (x)
    vec4 extra;     // zw = direction du soleil (y, z)
    vec4 season;
    vec4 sunColor;  // rgb, w = intensité
    vec4 zenith;
    vec4 fogRange; // z = altitude de la surface de l'eau, w = caméra immergée (0/1)
};

layout(location = 0) out vec4 outColor;

// Eau vue dans la direction `d` et lumière restante à l'altitude `y` : mêmes valeurs que voxel.frag.
vec3 WaterBodyColor(vec3 d) {
    vec3 c = mix(fogColor.rgb * 0.36, fogColor.rgb, smoothstep(-0.85, 0.15, d.y));
    return mix(c, zenith.rgb, smoothstep(0.05, 1.0, d.y)) * 0.72;
}
vec3 WaterTransmittance(float y) { return exp(-vec3(2.6, 1.0, 0.62) * 0.035 * max(fogRange.z - y, 0.0)); }

void main() {
    float lod = floor(vDist / max(params.w, 1.0));
    vec4 c = textureLod(skinTexture, vUv, lod);
    if (c.a < 0.5)
        discard;
    // Même soleil que le décor : une face éclairée, une face dans l'ombre du corps.
    vec3 sun = normalize(vec3(cameraPos.w, extra.z, extra.w)), n = normalize(vNormal);
    float lit = max(dot(n, sun), 0.0);
    vec3 light = mix(vec3(1.0), vec3(0.76) + sunColor.rgb * lit * 0.58, sunColor.a);
    // Contour légèrement éclairé par le ciel : le pelage se détache du fond.
    float rim = pow(1.0 - max(dot(n, normalize(cameraPos.xyz - vWorld)), 0.0), 3.0);
    vec3 rgb = c.rgb * vShade * vTint * (light + rim * max(vShader.x, 0.0) * sunColor.a);
    // Shaders d'entité (JSON) : émissif, pulsation douce.
    float pulse = 1.0 + vShader.w * sin(extra.x * 0.0 + vWorld.y * 3.0 + vDist * 0.5);
    rgb += c.rgb * vShader.y * pulse;
    if (fogRange.w > 0.5) {
        vec3 ray = vWorld - cameraPos.xyz;
        rgb = mix(rgb * WaterTransmittance(vWorld.y), WaterBodyColor(normalize(ray)) * WaterTransmittance(cameraPos.y), 1.0 - exp(-0.035 * length(ray)));
    } else {
        rgb = mix(rgb, fogColor.rgb, vFog * vFog * (3.0 - 2.0 * vFog));
    }
    float alpha = c.a * clamp(vShader.z, 0.05, 1.0);
    outColor = vec4(rgb, alpha);
}
