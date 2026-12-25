#version 450
// Ciel procédural + nuages de la texture-tableau (couche `cloudParams.x`).
layout(location = 0) in vec2 vNdc;
layout(set = 2, binding = 0) uniform sampler2DArray blockTextures;
layout(set = 3, binding = 0) uniform Sky {
    vec4 horizonColor;
    vec4 zenithColor;
    vec4 groundColor;
    vec4 sunDirTime;   // xyz = direction du soleil, w = temps (s)
    vec4 sunColor;     // rgb, a = intensité
    vec4 moonColor;    // rgb, a = intensité
    vec4 cloudParams;  // x = couche (-1 : aucun nuage), y = couverture, z = échelle, w = vitesse
    vec4 camInfo;      // x = tan(fovY/2), y = aspect, z = étoiles, w = lumière du jour
    vec4 camForward;
    vec4 camRight;
    vec4 camUp;
};
layout(location = 0) out vec4 outColor;

float hash31(vec3 p) { return fract(sin(dot(p, vec3(127.1, 311.7, 74.7))) * 43758.5453123); }

void main() {
    // Clip Vulkan : Y vers le bas → on inverse pour retrouver un repère écran classique.
    vec2 ndc = vec2(vNdc.x, -vNdc.y);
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

    // Nuages : texture de nuages projetée sur un plan, défilant avec le temps.
    float layer = cloudParams.x;
    float cover = clamp(cloudParams.y, 0.0, 1.0);
    if (layer >= 0.5 && cover > 0.001 && dir.y > 0.012) {
        vec2 uv = dir.xz / max(dir.y, 0.10) * cloudParams.z;
        uv = uv * 0.25 + vec2(sunDirTime.w * cloudParams.w, sunDirTime.w * cloudParams.w * 0.35);
        vec4 c = texture(blockTextures, vec3(uv, layer));
        float a = clamp(c.a * mix(1.25, 2.2, cover), 0.0, 1.0) * smoothstep(0.012, 0.2, dir.y) * cover;
        float day = clamp(camInfo.w, 0.0, 1.0);
        vec3 lit = mix(vec3(0.13, 0.16, 0.24), vec3(0.96, 0.97, 1.0), day);
        lit *= 0.70 + 0.30 * c.rgb; // texture de nuages (gris/blanc)
        lit = mix(lit, horizonColor.rgb, 0.35);
        lit = mix(lit, horizonColor.rgb * 0.8, cover * 0.45);
        col = mix(col, lit, a);
    }
    outColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
