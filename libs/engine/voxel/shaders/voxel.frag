#version 450
layout(location = 0) in vec3 vUv;
layout(location = 1) in float vShade;
layout(location = 2) in float vFog;
layout(location = 3) in float vLight;
layout(location = 4) in vec3 vWorld;
layout(location = 5) in vec3 vNormal;
layout(location = 6) in float vReflect;
layout(location = 7) in float vSky;

layout(set = 2, binding = 0) uniform sampler2DArray blockTextures;
// Grille 3D autour de la caméra : r = opacité (ombres portées, 0 vide → 1 opaque),
// g = lumière émise par les blocs et propagée (0 → 1).
layout(set = 2, binding = 1) uniform sampler3D shadowVolume;
// Aspect par couche de texture : brillance (exposant spéculaire), grain, force du relief, couche de la carte
// de normales (0xFFFFFFFF : aucune).
struct Surface {
    float shininess;
    float grain;
    float relief;
    uint normalLayer;
};
layout(std430, set = 2, binding = 2) readonly buffer Surfaces {
    Surface surfaces[];
};
layout(set = 3, binding = 0) uniform Params {
    vec4 fogColor;
    vec4 params; // x = seuil alpha (découpe), y = lumière du jour, z = opacité min, w = interval LOD (blocs)
    vec4 cameraPos; // xyz = position de la caméra, w = direction du soleil (x)
    vec4 extra;     // x = rebonds de réflexion (intensité spéculaire), y = lumière minimale, zw = direction du soleil (y, z)
};
// Lumières dynamiques typées : ponctuelle, spot (cône) ou directionnelle (faisceau).
layout(set = 3, binding = 1) uniform Lights {
    vec4 lightCount;      // x = nombre (0..16)
    vec4 lightPosRange[16]; // xyz = position, w = portée
    vec4 lightColorInt[16]; // rgb = couleur, w = intensité
    vec4 lightDirType[16];  // xyz = direction, w = type (0 ponctuelle, 1 spot, 2 directionnelle)
    vec4 lightCone[16];     // x = cos intérieur, y = cos extérieur, z = rayon du faisceau
    vec4 shadowInfo;        // xyz = centre du volume d'ombres, w = taille (0 : désactivé)
};

layout(location = 0) out vec4 outColor;

const int kShadowSteps = 48;

// Transmittance du trajet `from` → `to` à travers la grille d'opacité : 1 = libre,
// 0 = entièrement occulté ; les blocs partiellement transparents (feuillage) ne
// bloquent qu'une partie de la lumière.
float ShadowAlong(vec3 from, vec3 to, vec4 info, int steps) {
    if (info.w <= 0.0)
        return 1.0;
    vec3 center = info.xyz;
    float size = info.w;
    vec3 step = (to - from) / float(steps);
    float transmittance = 1.0;
    for (int s = 0; s < steps; ++s) {
        vec3 p = from + step * (float(s) + 0.5);
        vec3 uv = (p - center) / size + 0.5;
        if (any(lessThan(uv, vec3(0.0))) || any(greaterThan(uv, vec3(1.0))))
            continue; // hors du volume : rien de connu, pas d'occlusion
        float op = texture(shadowVolume, uv.xzy).r; // grille rangée x, z, puis y (profondeur)
        transmittance *= 1.0 - op;
        if (transmittance < 0.02)
            break;
    }
    return transmittance;
}
float ShadowAt(vec3 from, vec3 to, vec4 info) { return ShadowAlong(from, to, info, kShadowSteps); }

// Lumière des blocs (feu, lave, lampes) à la position `p` : filtrée entre les cellules.
float BlockLightAt(vec3 p, vec4 info) {
    if (info.w <= 0.0)
        return 0.0;
    vec3 uv = (p - info.xyz) / info.w + 0.5;
    if (any(lessThan(uv, vec3(0.0))) || any(greaterThan(uv, vec3(1.0))))
        return 0.0;
    return texture(shadowVolume, uv.xzy).g; // grille rangée x, z, puis y (profondeur)
}

// Normale du relief : carte (vert vers le haut de l'image) dans le repère de la face, tiré des dérivées.
vec3 ReliefNormal(Surface s, float lod) {
    vec3 dpx = dFdx(vWorld), dpy = dFdy(vWorld);
    vec2 dux = dFdx(vUv.xy), duy = dFdy(vUv.xy);
    float det = dux.x * duy.y - duy.x * dux.y;
    if (abs(det) < 1e-12)
        return vNormal;
    vec3 t = (dpx * duy.y - dpy * dux.y) / det;
    vec3 b = (dpy * dux.x - dpx * duy.x) / det;
    vec3 n = textureLod(blockTextures, vec3(vUv.xy, float(s.normalLayer)), lod).xyz * 2.0 - 1.0;
    n.xy *= s.relief;
    return normalize(normalize(t) * n.x - normalize(b) * n.y + vNormal * max(n.z, 0.05));
}

// Hasard fixe par texel du monde (blocs voisins différents).
float TexelNoise(vec3 p) {
    uvec3 q = uvec3(ivec3(floor(p * 16.0)) & 0xFFFF);
    uint h = q.x * 73856093u ^ q.y * 19349663u ^ q.z * 83492791u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float((h ^ (h >> 16)) & 255u) / 255.0;
}

void main() {
    // Niveau de détail : un mip de plus tous les `params.w` blocs de distance.
    float lod = floor(length(vWorld - cameraPos.xyz) / max(params.w, 1.0));
    if (params.x > 0.0)
        lod = min(lod, 4.0); // images à trous : plus réduites, elles deviendraient des carrés pleins
    vec4 c = textureLod(blockTextures, vUv, lod);
    // De loin, l'alpha des détails fins s'étale : le seuil baisse pour ne pas les effacer.
    if (c.a < params.x * pow(0.8, lod))
        discard;
    // Grain et relief de la matière ; ils s'effacent avec la distance, comme les détails de l'image.
    Surface surface = Surface(48.0, 0.0, 1.0, 0xFFFFFFFFu);
    uint layer = uint(vUv.z + 0.5);
    if (layer < uint(surfaces.length()))
        surface = surfaces[layer];
    float near = clamp(1.0 - lod * 0.34, 0.0, 1.0);
    if (surface.grain > 0.0)
        c.rgb *= 1.0 + (TexelNoise(vWorld - vNormal * 0.02) - 0.5) * surface.grain * near;
    vec3 normal = vNormal;
    float shade = vShade;
    bool relief = surface.normalLayer != 0xFFFFFFFFu && near > 0.0;
    if (relief) {
        normal = normalize(mix(vNormal, ReliefNormal(surface, lod), near));
        vec3 sun = vec3(cameraPos.w, extra.z, extra.w);
        sun = sun.y < 0.0 ? -sun : sun; // la nuit : la lune, à l'opposé
        shade *= clamp(1.0 + dot(normal - vNormal, normalize(sun + vNormal * 0.6)) * 0.9, 0.35, 1.6);
    }
    // Jour filtré par le relief ; une lueur reste au fond des grottes pour se repérer.
    float light = max(max(params.y * pow(vSky, 1.4), vLight), extra.y);
    vec3 viewDir = normalize(cameraPos.xyz - vWorld);
    vec3 dynamicLight = vec3(0.0);
    vec3 specular = vec3(0.0);
    // Un reflet étalé (matière rugueuse) est d'autant plus faible ; 1 pour l'exposant par défaut.
    float gloss = vReflect * extra.x * min((surface.shininess + 8.0) / 56.0, 4.0);
    // Reflet du soleil (de la lune la nuit), à ciel ouvert seulement.
    if (gloss > 0.001 && vSky > 0.5) {
        vec3 sun = normalize(vec3(cameraPos.w, extra.z, extra.w));
        sun = sun.y < 0.0 ? -sun : sun;
        float spec = pow(max(dot(normal, normalize(sun + viewDir)), 0.0), surface.shininess) * smoothstep(0.0, 0.15, dot(vNormal, sun));
        float glint = spec * gloss * params.y;
        if (glint > 0.02) { // trajet court : le reste de l'ombre est déjà dans `vSky`
            vec3 from = vWorld + vNormal * 0.6;
            specular += vec3(1.0, 0.93, 0.78) * ((glint - 0.02) * ShadowAlong(from, from + sun * 8.0, shadowInfo, 8));
        }
    }
    int n = int(lightCount.x);
    for (int i = 0; i < n; ++i) {
        vec3 lp = lightPosRange[i].xyz;
        float range = max(lightPosRange[i].w, 0.01);
        vec3 lc = lightColorInt[i].rgb * lightColorInt[i].w;
        vec3 toLight = lp - vWorld;
        float d = length(toLight);
        float t = lightDirType[i].w;
        float att;
        if (t < 0.5) {
            // Ponctuelle : atténuation linéaire adoucie jusqu'à la portée.
            att = clamp(1.0 - d / range, 0.0, 1.0);
            att = att * att;
        } else if (t < 1.5) {
            // Spot : cône intérieur/extérieur lissé + atténuation.
            vec3 dir = normalize(lightDirType[i].xyz);
            float cosAng = dot(dir, toLight / max(d, 0.001));
            float cone = smoothstep(lightCone[i].y, lightCone[i].x, cosAng);
            att = cone * clamp(1.0 - d / range, 0.0, 1.0);
            att = att * att;
        } else {
            // Directionnelle : faisceau parallèle, sans atténuation de distance.
            vec3 dir = normalize(lightDirType[i].xyz);
            float side = length(toLight - dir * dot(toLight, dir));
            att = 1.0 - smoothstep(0.0, max(lightCone[i].z, 0.001), side);
        }
        att = max(att, 0.0);
        // Ombres portées : les blocs opaques arrêtent la lumière, le feuillage la filtre.
        float sh = (t < 1.5) ? ShadowAt(vWorld, lp, shadowInfo)
                             : ShadowAt(vWorld, vWorld - normalize(lightDirType[i].xyz) * shadowInfo.w, shadowInfo);
        vec3 ldir = toLight / max(d, 0.001);
        float facing = relief ? clamp(max(dot(normal, ldir), 0.0) / max(dot(vNormal, ldir), 0.25), 0.0, 2.0) : 1.0;
        dynamicLight += lc * (att * sh * facing);
        // Réflectance spéculaire (Blinn-Phong) : les matériaux réfléchissants
        // renvoient un reflet des sources, d'autant plus fort que `extra.x`.
        if (gloss > 0.001) {
            vec3 halfVec = normalize(ldir + viewDir);
            float spec = pow(max(dot(normal, halfVec), 0.0), surface.shininess) * gloss;
            specular += lc * (spec * att * sh);
        }
    }
    // Lumière des blocs, chaude, échantillonnée devant la face ; atténuée en plein jour.
    float bl = BlockLightAt(vWorld + vNormal * 0.45, shadowInfo);
    vec3 blockLight = vec3(1.0, 0.72, 0.42) * (pow(bl, 1.7) * 1.4 * (1.0 - 0.75 * params.y * vSky));
    vec3 rgb = c.rgb * (shade * (vec3(light) + dynamicLight + blockLight) + specular);
    rgb = mix(rgb, fogColor.rgb, vFog);
    outColor = vec4(rgb, max(c.a, params.z));
}
