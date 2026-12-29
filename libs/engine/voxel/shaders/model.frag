#version 450
layout(location = 0) in vec2 vUv;
layout(location = 1) in float vShade;
layout(location = 2) in float vFog;
layout(location = 3) in float vDist;
layout(location = 4) in vec4 vTint; // a ≥ 2 : personnage, a − 2 = cel-shading (1) + trame (2)
layout(location = 5) in vec3 vNormal;
layout(location = 6) in vec3 vWorld;
layout(location = 7) in vec4 vShader; // x = liseré, y = émissif, z = opacité, w = pulsation
layout(location = 8) flat in float vCode; // matière : 0 mat, 1 plastique, 2 métal, 3 tissu, 4 pierre, 5–7 lueur, 8 verre, 9 contour, 10 peau, 11 cheveux, 12 cuir
layout(location = 9) in float vOpen;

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

// Trame ordonnée 4×4 : couleurs réduites comme sur une vieille console.
float Bayer(ivec2 p) {
    int x = p.x & 3, y = p.y & 3, v = x ^ y;
    return float(((v & 1) << 3) | ((y & 1) << 2) | (v & 2) | ((y & 2) >> 1)) / 16.0 - 0.46875;
}

// Personnage : volumes doux, ombre ambiante et une réponse à la lumière par matière. `preview.cpp` fait les mêmes calculs.
vec3 ShadeAvatar(vec3 c, vec3 n, vec3 sun, vec3 view, bool cel, float rimGain) {
    float day = sunColor.a, open = mix(0.42, 1.0, vOpen), ndl = dot(n, sun), ndv = max(dot(n, view), 0.0);
    float lit = pow(clamp((ndl + 0.22) / 1.22, 0.0, 1.0), 1.25), sky = 0.64 + 0.36 * smoothstep(-1.0, 0.9, n.y);
    if (cel) {
        lit = lit > 0.55 ? 0.95 : lit > 0.20 ? 0.5 : 0.0;
        sky = sky > 0.88 ? 1.0 : sky > 0.74 ? 0.86 : 0.68;
    }
    float rim = pow(1.0 - ndv, 3.0), edge = pow(1.0 - ndv, 2.0) * open;
    vec3 light = mix(vec3(1.0), vec3(0.72) + sunColor.rgb * lit * 0.62, day);
    vec3 rgb = c * vTint.rgb * (light * sky * open + rim * rimGain * day * open);
    if (vCode < 0.5 || vCode > 3.5 && vCode < 4.5) // mat, pierre
        return rgb;
    vec3 key = mix(vec3(0.0, 1.0, 0.0), sun, day), h = normalize(view + key), tint = vTint.rgb * open;
    float gloss = max(dot(n, h), 0.0);
    if (vCode < 1.5) // plastique : reflet blanc
        return rgb + tint * 0.30 * pow(gloss, 32.0);
    if (vCode < 2.5) { // métal : ciel et sol s'y reflètent, le reflet du soleil prend sa couleur
        vec3 r = reflect(-view, n);
        float up = smoothstep(-0.35, 0.65, r.y);
        return rgb * 0.62 + tint * (c * (0.16 + 0.42 * up) + c * 0.80 * pow(gloss, 18.0) + 0.34 * pow(gloss, 70.0) + zenith.rgb * rim * 0.30);
    }
    if (vCode < 3.5) // tissu : duvet clair sur les bords
        return rgb + c * tint * edge * 0.22;
    if (vCode < 7.5) // lueur : ne dépend pas de la lumière reçue
        return mix(rgb, c * (0.62 + 0.24 * (vCode - 4.0)), 0.55 + 0.15 * (vCode - 4.0));
    if (vCode < 8.5) // verre
        return rgb + tint * (0.55 * pow(gloss, 40.0) + 0.25 * rim);
    if (vCode < 10.5) { // peau : la limite de l'ombre rougit, léger satiné
        float limit = exp(-pow((ndl - 0.05) * 3.2, 2.0)) * day;
        return rgb + c * tint * (vec3(0.13, 0.025, 0.0) * limit + vec3(0.12, 0.06, 0.04) * edge) + tint * 0.055 * pow(gloss, 14.0);
    }
    if (vCode < 11.5) { // cheveux : reflet étiré en travers des mèches
        vec3 along = vec3(0.0, 1.0, 0.0) - n * n.y;
        float size = length(along), across = size > 0.05 ? dot(along / size, h) : 1.0, band = sqrt(max(1.0 - across * across, 0.0));
        return rgb + tint * (c * 0.55 + 0.05) * pow(band, 26.0) * (0.35 + 0.65 * lit) * smoothstep(0.05, 0.5, size) + c * tint * edge * 0.15;
    }
    return rgb + tint * 0.13 * pow(gloss, 12.0) + tint * 0.05 * pow(gloss, 48.0); // cuir
}

void main() {
    float lod = floor(vDist / max(params.w, 1.0));
    vec4 c = textureLod(skinTexture, vUv, lod);
    if (c.a < 0.5)
        discard;
    // Même soleil que le décor : une face éclairée, une face dans l'ombre du corps.
    vec3 sun = normalize(vec3(cameraPos.w, extra.z, extra.w)), n = normalize(vNormal);
    float lit = max(dot(n, sun), 0.0), shade = vShade;
    int style = vTint.a > 1.5 ? int(vTint.a - 1.5) : 0;
    if (vCode > 8.5 && vCode < 9.5) { // contour : encre unie, sous la même brume
        outColor = vec4(mix(vec3(0.05, 0.06, 0.09), fogColor.rgb, vFog * vFog * (3.0 - 2.0 * vFog)), 1.0);
        return;
    }
    vec3 view = normalize(cameraPos.xyz - vWorld), rgb;
    if (vTint.a > 1.5) {
        rgb = ShadeAvatar(c.rgb, n, sun, view, (style & 1) != 0, max(vShader.x, 0.0));
    } else {
        vec3 light = mix(vec3(1.0), vec3(0.76) + sunColor.rgb * lit * 0.58, sunColor.a);
        // Contour légèrement éclairé par le ciel : le pelage se détache du fond.
        float rim = pow(1.0 - max(dot(n, view), 0.0), 3.0);
        rgb = c.rgb * shade * vTint.rgb * (light + rim * max(vShader.x, 0.0) * sunColor.a);
    }
    // Shaders d'entité (JSON) : émissif, pulsation douce.
    float pulse = 1.0 + vShader.w * sin(extra.x * 0.0 + vWorld.y * 3.0 + vDist * 0.5);
    rgb += c.rgb * vShader.y * pulse;
    if (fogRange.w > 0.5) {
        vec3 ray = vWorld - cameraPos.xyz;
        rgb = mix(rgb * WaterTransmittance(vWorld.y), WaterBodyColor(normalize(ray)) * WaterTransmittance(cameraPos.y), 1.0 - exp(-0.035 * length(ray)));
    } else {
        rgb = mix(rgb, fogColor.rgb, vFog * vFog * (3.0 - 2.0 * vFog));
    }
    if ((style & 2) != 0)
        rgb = floor(clamp(rgb, 0.0, 1.0) * 7.0 + 0.5 + Bayer(ivec2(gl_FragCoord.xy) / 2)) / 7.0;
    float alpha = c.a * clamp(vShader.z, 0.05, 1.0);
    outColor = vec4(rgb, alpha);
}
