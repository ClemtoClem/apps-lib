#version 450
// Ciel procédural : dégradé, astres et nuages.
layout(location = 0) in vec2 vNdc;
layout(set = 2, binding = 0) uniform sampler2DArray blockTextures;
layout(set = 3, binding = 0) uniform Sky {
    vec4 horizonColor;
    vec4 zenithColor;
    vec4 groundColor;
    vec4 sunDirTime;   // xyz = direction du soleil, w = temps (s)
    vec4 sunColor;     // rgb, a = intensité
    vec4 moonColor;    // rgb, a = intensité
    vec4 cloudParams;  // x = -1 : aucun nuage, y = couverture, z = échelle, w = vitesse
    vec4 camInfo;      // x = tan(fovY/2), y = aspect, z = étoiles, w = lumière du jour
    vec4 camForward;
    vec4 camRight;
    vec4 camUp;
};
layout(location = 0) out vec4 outColor;

float hash31(vec3 p) { return fract(sin(dot(p, vec3(127.1, 311.7, 74.7))) * 43758.5453123); }

float noise2(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash31(vec3(i, 3.0)), b = hash31(vec3(i + vec2(1, 0), 3.0)), c = hash31(vec3(i + vec2(0, 1), 3.0)), d = hash31(vec3(i + vec2(1, 1), 3.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}
// Relief des nuages, de 0 à 1 (quatre octaves).
float cloudField(vec2 p) {
    float v = 0.0, a = 0.5;
    for (int k = 0; k < 4; ++k) {
        v += a * noise2(p);
        p = mat2(1.62, 1.18, -1.18, 1.62) * p + 7.3;
        a *= 0.5;
    }
    return v / 0.9375;
}

void main() {
    // SDL_GPU : Y vers le haut sur tous les pilotes (il compense lui-même sous Vulkan).
    vec2 ndc = vNdc;
    float tanHalf = max(camInfo.x, 0.05);
    float aspect = max(camInfo.y, 0.1);
    vec3 dir = normalize(camForward.xyz + camRight.xyz * (ndc.x * aspect * tanHalf) + camUp.xyz * (ndc.y * tanHalf));
    float up = max(dir.y, 0.0);
    vec3 col = mix(horizonColor.rgb, zenithColor.rgb, pow(up, 0.55));
    if (dir.y < 0.0)
        col = mix(horizonColor.rgb, groundColor.rgb, smoothstep(0.0, -0.35, dir.y));

    // Étoiles la nuit (grille de hachage sur la direction).
    float stars = camInfo.z;
    if (stars > 0.001 && dir.y > 0.02) {
        vec3 q = floor(dir * 240.0);
        float rnd = hash31(q);
        float twinkle = 0.72 + 0.28 * sin(sunDirTime.w * 2.2 + rnd * 61.0);
        col += vec3(0.86, 0.92, 1.0) * smoothstep(0.9968, 1.0, rnd) * stars * twinkle * smoothstep(0.02, 0.18, dir.y);
    }

    // Soleil : disque net + halo chaud.
    vec3 sunDir = normalize(sunDirTime.xyz);
    float sd = max(dot(dir, sunDir), 0.0);
    float sunDisc = smoothstep(0.9994, 0.99975, sd);
    float sunHalo = pow(sd, 48.0) * 0.32 + pow(max(sd, 0.0), 6.0) * 0.10;
    col += sunColor.rgb * (sunDisc * 1.7 + sunHalo) * sunColor.a * smoothstep(-0.04, 0.06, dir.y);

    // Lune : disque pâle opposé au soleil (visible la nuit ou à l'aube).
    vec3 moonDir = normalize(-sunDir + vec3(0.0, 0.10, 0.0));
    float md = max(dot(dir, moonDir), 0.0);
    float moonDisc = smoothstep(0.99945, 0.99978, md);
    float moonHalo = pow(md, 220.0) * 0.12;
    col += moonColor.rgb * (moonDisc * 1.15 + moonHalo) * moonColor.a;

    // Nuages : relief calculé sur un plan au-dessus du monde (aucune image, donc ni couture ni traînée).
    float cover = clamp(cloudParams.y, 0.0, 1.0);
    if (cloudParams.x >= 0.5 && cover > 0.001 && dir.y > 0.01) {
        vec2 uv = dir.xz / (dir.y + 0.09) * cloudParams.z * 0.55 + sunDirTime.w * cloudParams.w * vec2(0.6, 0.2);
        float limit = mix(0.74, 0.34, cover);
        float d = cloudField(uv);
        float a = smoothstep(limit, limit + 0.15, d);
        float day = clamp(camInfo.w, 0.0, 1.0);
        // Ombre propre : la face tournée vers le soleil est plus claire.
        float toward = cloudField(uv + normalize(sunDir.xz + 1e-4) * 0.16);
        float shade = clamp(0.72 + (d - toward) * 1.6, 0.45, 1.0) - 0.22 * smoothstep(limit + 0.15, limit + 0.5, d);
        vec3 lit = mix(vec3(0.10, 0.12, 0.19), vec3(1.0, 0.99, 0.97), day) * shade;
        lit += sunColor.rgb * sunColor.a * pow(sd, 8.0) * 0.35 * (1.0 - a * 0.6); // liseré près du soleil
        lit = mix(lit, horizonColor.rgb, 0.18 + 0.35 * smoothstep(0.75, 1.0, cover));
        col = mix(col, lit, a * smoothstep(0.01, 0.22, dir.y) * 0.94);
    }
    col += (fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5) / 255.0; // tramage : pas de bandes
    outColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
