#version 450
layout(location = 0) in vec3 vUv;
layout(location = 1) in float vShade;
layout(location = 2) in float vFog;
layout(location = 3) in float vLight;
layout(location = 4) in vec3 vWorld;
layout(location = 5) in vec3 vNormal;
layout(location = 6) in float vReflect;
layout(location = 7) in float vSky;

// Images des blocs, par pages de kPageLayers couches (limite des cartes graphiques).
layout(set = 2, binding = 0) uniform sampler2DArray blockTextures;
// Grille 3D autour de la caméra : r = opacité (ombres portées, 0 vide → 1 opaque),
// g = lumière émise par les blocs et propagée (0 → 1).
layout(set = 2, binding = 1) uniform sampler3D shadowVolume;
layout(set = 2, binding = 2) uniform sampler2DArray blockTextures1;
layout(set = 2, binding = 3) uniform sampler2DArray blockTextures2;
layout(set = 2, binding = 4) uniform sampler2DArray blockTextures3;
const float kPageLayers = 2048.0;
vec4 BlockTexture(vec2 uv, float layer, float lod) {
    if (layer < kPageLayers)
        return textureLod(blockTextures, vec3(uv, layer), lod);
    if (layer < 2.0 * kPageLayers)
        return textureLod(blockTextures1, vec3(uv, layer - kPageLayers), lod);
    if (layer < 3.0 * kPageLayers)
        return textureLod(blockTextures2, vec3(uv, layer - 2.0 * kPageLayers), lod);
    return textureLod(blockTextures3, vec3(uv, layer - 3.0 * kPageLayers), lod);
}
// Aspect par couche de texture : brillance (exposant spéculaire), grain, force du relief, couche de la carte
// de normales (0xFFFFFFFF : aucune).
struct Surface {
    float shininess;
    float grain;
    float relief;
    uint normalLayer;
    uint look; // réaction aux saisons (BlockDef::SeasonLook) ; 7 : eau
};
layout(std430, set = 2, binding = 5) readonly buffer Surfaces {
    Surface surfaces[];
};
layout(set = 3, binding = 0) uniform Params {
    vec4 fogColor;
    vec4 params; // x = seuil alpha (découpe), y = lumière du jour, z = opacité min, w = interval LOD (blocs)
    vec4 cameraPos; // xyz = position de la caméra, w = direction du soleil (x)
    vec4 extra;     // x = rebonds de réflexion (intensité spéculaire), y = lumière minimale, zw = direction du soleil (y, z)
    vec4 season;    // x = saison (0 printemps … 4), y = neige sur les plantes, z = feuillage restant, w = pas d'ombre du soleil
    vec4 sunColor;  // rgb, w = intensité (0 : couvert ou nuit)
    vec4 zenith;    // rgb : haut du ciel (reflets, lumière ambiante), w = temps (s)
    vec4 fogRange;  // x = début, y = fin (blocs) : brume calculée par fragment ; z = altitude de la surface, w = caméra immergée (0/1)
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
    vec3 n = BlockTexture(vUv.xy, float(s.normalLayer), lod).xyz * 2.0 - 1.0;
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

// Bruit lent (une valeur par bosquet), de 0 à 1.
float GroveNoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    vec4 h = fract(sin(vec4(dot(i, vec2(127.1, 311.7)), dot(i + vec2(1, 0), vec2(127.1, 311.7)), dot(i + vec2(0, 1), vec2(127.1, 311.7)),
                            dot(i + vec2(1, 1), vec2(127.1, 311.7)))) * 43758.5453);
    return mix(mix(h.x, h.y, f.x), mix(h.z, h.w, f.x), f.y);
}
// Part de chaque saison (printemps, été, automne, hiver) à la date `phase` ; la somme vaut 1.
vec4 SeasonWeights(float phase) {
    vec4 d = abs(mod(vec4(phase) - vec4(0.5, 1.5, 2.5, 3.5) + 2.0, 4.0) - 2.0);
    return max(1.0 - d, 0.0);
}
// Couleur d'une plante selon la saison ; chaque bosquet a sa teinte et tourne à son heure.
vec3 SeasonColor(vec3 c, uint look, vec3 world) {
    float grove = GroveNoise(world.xz / 9.0 + 17.0);
    vec4 w = SeasonWeights(season.x + (look == 1u ? 0.0 : (grove - 0.5) * 0.5));
    float lum = dot(c, vec3(0.30, 0.59, 0.11));
    if (look == 1u) { // herbe : seulement ce qui est vert (pas la terre des côtés)
        float green = smoothstep(1.02, 1.22, c.g / max(max(c.r, c.b), 0.02));
        vec3 t = c * w.y + mix(c, lum * vec3(0.80, 1.55, 0.42), 0.45) * w.x + lum * vec3(1.38, 1.10, 0.42) * w.z + lum * vec3(1.18, 1.10, 0.72) * w.w;
        return mix(c, t, green * 0.85);
    }
    if (look == 3u) // conifères et arbres des pays chauds
        return c * (w.x * vec3(1.06, 1.10, 0.95) + vec3(w.y) + w.z * vec3(1.02, 0.96, 0.86) + w.w * vec3(0.84, 0.90, 0.94));
    float pick = fract(grove * 7.3);
    vec3 fall = pick < 0.5 ? mix(vec3(1.75, 1.28, 0.24), vec3(1.80, 0.82, 0.18), pick * 2.0) : mix(vec3(1.80, 0.82, 0.18), vec3(1.45, 0.34, 0.20), pick * 2.0 - 1.0);
    vec3 twig = lum * vec3(0.98, 0.80, 0.64);
    if (look == 5u) // feuilles mortes : toujours aux couleurs d'automne, brunies l'hiver
        return lum * mix(fall, vec3(0.90, 0.62, 0.40), 0.25 + 0.5 * w.w);
    vec3 spring = look == 4u ? c : mix(c, lum * vec3(0.86, 1.60, 0.40), 0.5);
    vec3 summer = look == 4u ? lum * vec3(0.55, 1.10, 0.36) : c;
    return spring * w.x + summer * w.y + lum * fall * w.z + twig * w.w;
}
// Couleur du ciel dans une direction (même dégradé que sky.frag, sans les nuages).
vec3 SkyToward(vec3 dir, vec3 sun) {
    vec3 sky = mix(fogColor.rgb, zenith.rgb, pow(max(dir.y, 0.0), 0.55));
    float sd = max(dot(dir, sun), 0.0);
    return sky + sunColor.rgb * (pow(sd, 48.0) * 0.32 + pow(sd, 6.0) * 0.10) * sunColor.a;
}

// ── Eau (adapté du shader d'Abyssale) : vagues directionnelles, fenêtre de Snell ──
vec3 WaterWaveNormal(vec2 xz, float t) {
    vec2 g = vec2(0.0);
    const vec2 d0 = vec2(0.82, 0.57), d1 = vec2(-0.45, 0.89), d2 = vec2(0.97, -0.24), d3 = vec2(-0.71, -0.70);
    g += 0.075 * d0 * cos(dot(xz, d0) * 0.55 + t * 1.10);
    g += 0.060 * d1 * cos(dot(xz, d1) * 0.90 + t * 1.50);
    g += 0.050 * d2 * cos(dot(xz, d2) * 1.40 - t * 1.90);
    g += 0.040 * d3 * cos(dot(xz, d3) * 2.10 + t * 2.40);
    // petites rides pour les éclats du soleil
    g += 0.018 * vec2(0.91, 0.41) * cos(dot(xz, vec2(0.91, 0.41)) * 4.7 + t * 3.4);
    g += 0.014 * vec2(-0.34, 0.94) * cos(dot(xz, vec2(-0.34, 0.94)) * 7.3 - t * 4.1);
    return normalize(vec3(-g.x, 1.0, -g.y));
}

vec3 WaterBodyColor(vec3 d) {
    vec3 low = fogColor.rgb * 0.36;
    vec3 c = mix(low, fogColor.rgb, smoothstep(-0.85, 0.15, d.y));
    c = mix(c, zenith.rgb, smoothstep(0.05, 1.0, d.y));
    return c * 0.72;
}

// Surface vue de dessous : fenêtre de Snell (angle critique ≈ 48,6°), ciel réfracté,
// réflexion totale de l'eau sombre autour.
vec3 WaterFromBelow(vec3 ray, vec3 n, vec3 sun) {
    float cosI = clamp(dot(ray, n), 0.0, 1.0);
    float window = smoothstep(0.58, 0.76, cosI);
    vec3 refr = refract(ray, -n, 1.0 / 1.33);
    if (dot(refr, refr) < 1e-4)
        refr = vec3(0.0, 1.0, 0.0);
    vec3 skyDir = normalize(refr);
    vec3 sky = WaterBodyColor(skyDir) * 1.35;
    float toSun = max(dot(skyDir, sun), 0.0);
    sky += sunColor.rgb * sunColor.a * (pow(toSun, 900.0) * 0.9 + pow(toSun, 40.0) * 0.06);
    vec3 below = WaterBodyColor(reflect(ray, n)) * 0.62;
    return mix(below, sky, window);
}

// Surface vue de dessus : Fresnel, reflet du ciel et éclat solaire sur les vagues.
vec3 WaterFromAbove(vec3 viewDir, vec3 wave, vec3 base, vec3 sun) {
    float facing = clamp(dot(viewDir, wave), 0.0, 1.0);
    float fresnel = (0.025 + 0.975 * pow(1.0 - facing, 5.0)) * mix(0.32, 1.0, vSky);
    vec3 mirror = reflect(-viewDir, wave);
    mirror.y = abs(mirror.y);
    vec3 sky = SkyToward(mirror, sun);
    float glint = max(dot(mirror, sun), 0.0);
    sky += sunColor.rgb * sunColor.a * (pow(glint, 640.0) * 1.8 + pow(glint, 48.0) * 0.15);
    vec3 deep = WaterBodyColor(vec3(0.0, -1.0, 0.0));
    vec3 body = mix(base, deep, 0.42) * (0.62 + 0.38 * clamp(vSky, 0.0, 1.0));
    return mix(body, sky, fresnel);
}

// Le rouge est absorbé le premier, puis le vert : la lumière bleuit avec la profondeur.
vec3 WaterTransmittance(float y) { return exp(-vec3(2.6, 1.0, 0.62) * 0.035 * max(fogRange.z - y, 0.0)); }

// Caustiques : lignes lumineuses là où deux cellules animées se touchent, élargies au loin (pas de scintillement).
float CausticLayer(vec2 p, float t, float width) {
    vec2 cell = floor(p), f = fract(p);
    float f1 = 8.0, f2 = 8.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            vec2 o = vec2(x, y), q = cell + o;
            vec2 h = fract(sin(vec2(dot(q, vec2(127.1, 311.7)), dot(q, vec2(269.5, 183.3)))) * 43758.5453);
            float d = length(o + 0.5 + 0.42 * sin(t * (0.6 + 0.5 * h) + 6.2831 * h) - f);
            if (d < f1) { f2 = f1; f1 = d; } else if (d < f2) f2 = d;
        }
    return 1.0 - smoothstep(0.0, width, f2 - f1);
}
float Caustics(vec2 xz, float t) {
    vec2 p = xz * 0.42;
    float px = length(fwidth(p)); // avant la déformation : dérivées régulières
    p += 0.32 * vec2(sin(p.y * 1.7 + t * 0.55), sin(p.x * 1.5 - t * 0.47));
    float width = 0.10 + 1.8 * px;
    float a = CausticLayer(p, t * 0.8, width), b = CausticLayer(p * 1.37 + vec2(5.2, 1.3), t * 1.1, width * 1.2);
    return mix(0.3, 0.45 * a + 0.3 * b + 0.8 * a * b, clamp(1.0 - px * 4.0, 0.0, 1.0));
}

void main() {
    // Niveau de détail : un mip de plus tous les `params.w` blocs de distance.
    float lod = floor(length(vWorld - cameraPos.xyz) / max(params.w, 1.0));
    if (params.x > 0.0)
        lod = min(lod, 4.0); // images à trous : plus réduites, elles deviendraient des carrés pleins
    vec4 c = BlockTexture(vUv.xy, floor(vUv.z + 0.5), lod);
    // De loin, l'alpha des détails fins s'étale : le seuil baisse pour ne pas les effacer.
    if (c.a < params.x * pow(0.8, lod))
        discard;
    // Grain et relief de la matière ; ils s'effacent avec la distance, comme les détails de l'image.
    Surface surface = Surface(48.0, 0.0, 1.0, 0xFFFFFFFFu, 0u);
    uint layer = uint(vUv.z + 0.5);
    if (layer < uint(surfaces.length()))
        surface = surfaces[layer];
    float near = clamp(1.0 - lod * 0.34, 0.0, 1.0);
    vec3 sunDir = normalize(vec3(cameraPos.w, extra.z, extra.w));
    bool plant = surface.look >= 1u && surface.look <= 5u;
    if (plant) {
        // Arbres à feuilles caduques : le feuillage s'éclaircit, puis repousse.
        if ((surface.look == 2u || surface.look == 4u) && season.z < 0.99) {
            float turn = (GroveNoise(vWorld.xz / 9.0 + 17.0) - 0.5) * 0.3;
            if (TexelNoise((vWorld - vNormal * 0.02) * 0.5) > clamp(season.z + turn, 0.16, 1.0))
                discard;
        }
        c.rgb = SeasonColor(c.rgb, surface.look, vWorld);
        // Neige accrochée aux plantes à ciel ouvert.
        float cover = season.y * smoothstep(0.75, 1.0, vSky) * step(0.5, vNormal.y);
        if (surface.look != 5u && TexelNoise(vWorld - vNormal * 0.02) < cover * 1.15)
            c.rgb = mix(c.rgb, vec3(0.90, 0.94, 1.0), 0.88);
    }
    if (surface.grain > 0.0)
        c.rgb *= 1.0 + (TexelNoise(vWorld - vNormal * 0.02) - 0.5) * surface.grain * near;
    vec3 normal = vNormal;
    float shade = vShade;
    bool relief = surface.normalLayer != 0xFFFFFFFFu && near > 0.0;
    if (relief) {
        normal = normalize(mix(vNormal, ReliefNormal(surface, lod), near));
        vec3 sun = sunDir.y < 0.0 ? -sunDir : sunDir; // la nuit : la lune, à l'opposé
        shade *= clamp(1.0 + dot(normal - vNormal, normalize(sun + vNormal * 0.6)) * 0.9, 0.35, 1.6);
    }
    // Jour filtré par le relief ; une lueur reste au fond des grottes pour se repérer.
    // Sous l'eau, `vSky` compte déjà la traversée de l'eau : on la rend, `WaterTransmittance` la dose par couleur.
    bool underwater = fogRange.w > 0.5;
    float skyLight = underwater ? sqrt(vSky) : vSky;
    float light = max(max(params.y * pow(skyLight, 1.4), vLight), extra.y);
    vec3 viewDir = normalize(cameraPos.xyz - vWorld);
    vec3 dynamicLight = vec3(0.0);
    vec3 specular = vec3(0.0);
    // Un reflet étalé (matière rugueuse) est d'autant plus faible ; 1 pour l'exposant par défaut.
    float gloss = vReflect * extra.x * min((surface.shininess + 8.0) / 56.0, 4.0);
    // Reflet du soleil (de la lune la nuit), à ciel ouvert seulement.
    if (gloss > 0.001 && vSky > 0.5) {
        vec3 sun = sunDir.y < 0.0 ? -sunDir : sunDir;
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
    // Jour : lumière diffuse du ciel, plus le soleil direct avec ses ombres portées près de la caméra.
    vec3 day = vec3(light);
    if (sunColor.a > 0.01 && vSky > 0.05) {
        float facing = plant ? 0.55 + 0.45 * max(dot(normal, sunDir), 0.0) : max(dot(normal, sunDir), 0.0);
        float lit = facing * smoothstep(0.35, 0.95, vSky);
        float reach = shadowInfo.w * 0.5;
        float edge = 1.0 - smoothstep(reach * 0.6, reach * 0.95, length(vWorld - shadowInfo.xyz));
        if (lit > 0.01 && season.w >= 1.0 && edge > 0.0) {
            vec3 from = vWorld + vNormal * 0.55 + sunDir * 0.35;
            lit *= mix(1.0, ShadowAlong(from, from + sunDir * 26.0, shadowInfo, int(season.w)), edge);
        }
        vec3 ambient = mix(vec3(1.0), mix(vec3(0.92, 0.88, 0.82), vec3(0.86, 0.95, 1.12), normal.y * 0.5 + 0.5) * 0.74, sunColor.a);
        day = light * (ambient + sunColor.rgb * (lit * 0.62 * sunColor.a));
    }
    if (underwater) {
        day *= WaterTransmittance(vWorld.y);
        if (vNormal.y > 0.5 && surface.look != 7u && vWorld.y < fogRange.z)
            day *= mix(1.0, 0.35 + 2.4 * Caustics(vWorld.xz, zenith.w), 0.7 * smoothstep(0.1, 0.7, skyLight) * clamp(params.y, 0.0, 1.0));
    }
    vec3 rgb = c.rgb * (shade * (day + dynamicLight + blockLight) + specular);
    float alpha = c.a;
    if (surface.look == 7u) { // eau : shader inspiré d'Abyssale (vagues, Fresnel, fenêtre de Snell)
        const vec3 base = c.rgb * vec3(0.34, 0.50, 0.64); // l'image d'origine est très claire
        if (vNormal.y > 0.5) {
            const vec3 wave = WaterWaveNormal(vWorld.xz, zenith.w);
            if (viewDir.y < 0.0) { // caméra immergée : regard vers la surface
                rgb = WaterFromBelow(-viewDir, wave, sunDir);
                alpha = 1.0;
            } else {
                rgb = WaterFromAbove(viewDir, wave, base, sunDir);
                const float fresnel = clamp((0.025 + 0.975 * pow(1.0 - clamp(dot(viewDir, wave), 0.0, 1.0), 5.0)) * mix(0.32, 1.0, vSky), 0.0, 1.0);
                alpha = clamp(mix(max(alpha, 0.72), 1.0, fresnel), 0.0, 1.0);
            }
        } else {
            // Faces latérales du volume d'eau : teinte profonde et légère réfraction.
            const vec3 wave = normalize(vNormal + vec3(0.0, 0.35, 0.0));
            const float fresnel = 0.05 + 0.95 * pow(1.0 - clamp(dot(viewDir, wave), 0.0, 1.0), 4.0);
            rgb = mix(base * 0.62, WaterBodyColor(viewDir), 0.45 * fresnel);
            alpha = clamp(c.a * 0.86, 0.0, 1.0);
        }
    }
    // Hautes lumières adoucies, puis brume de la couleur du ciel dans cette direction.
    rgb = mix(rgb, 1.0 - 0.2 * exp(-(rgb - 0.8) / 0.2), step(vec3(0.8), rgb));
    if (underwater) { // eau trouble : le lointain prend la couleur de l'eau, plus sombre au fond
        float murk = 1.0 - exp(-0.035 * length(vWorld - cameraPos.xyz));
        outColor = vec4(mix(rgb, WaterBodyColor(-viewDir) * WaterTransmittance(cameraPos.y), murk), max(max(alpha, murk), params.z));
        return;
    }
    vec3 haze = -viewDir;
    haze.y = 0.0;
    float fog = clamp((length(vWorld - cameraPos.xyz) - fogRange.x) / max(fogRange.y - fogRange.x, 1.0), 0.0, 1.0);
    rgb = mix(rgb, SkyToward(normalize(haze + vec3(1e-4)), sunDir), fog * fog * (3.0 - 2.0 * fog));
    outColor = vec4(rgb, max(alpha, params.z));
}
