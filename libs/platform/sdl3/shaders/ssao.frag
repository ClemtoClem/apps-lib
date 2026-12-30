#version 450
// Occlusion ambiante en espace écran : pour chaque pixel, position et normale reconstruites
// depuis la profondeur, puis échantillons en spirale (Vogel) tournés d'un pixel à l'autre. Sortie :
// part de lumière ambiante reçue (1 : dégagé). Rendue à demi-résolution, lissée par le composite.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
layout(set = 2, binding = 0) uniform sampler2D depthTex;
// proj : m[0][0], m[1][1], m[2][2], m[3][2] de la projection ; params : rayon (m), force, 1/largeur, 1/hauteur
layout(set = 3, binding = 0) uniform Params { vec4 proj; vec4 params; };

const int kSamples = 14;

// Position dans le repère de la caméra (−z vers l'avant).
vec3 ViewPosition(vec2 uv) {
    float d = textureLod(depthTex, uv, 0.0).r;
    float z = -proj.w / (d + proj.z);
    vec2 ndc = vec2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    return vec3(-ndc.x * z / proj.x, -ndc.y * z / proj.y, z);
}

void main() {
    vec3 p = ViewPosition(vUv);
    if (-p.z > 60.0) { // au loin : rien à gagner
        outColor = vec4(1.0);
        return;
    }
    // Normale : de chaque côté, le voisin le plus proche en profondeur (pas de halo aux bords).
    vec2 px = params.zw;
    vec3 l = ViewPosition(vUv - vec2(px.x, 0.0)), r = ViewPosition(vUv + vec2(px.x, 0.0));
    vec3 t = ViewPosition(vUv - vec2(0.0, px.y)), b = ViewPosition(vUv + vec2(0.0, px.y));
    vec3 dx = abs(l.z - p.z) < abs(r.z - p.z) ? p - l : r - p;
    vec3 dy = abs(t.z - p.z) < abs(b.z - p.z) ? t - p : p - b;
    vec3 n = normalize(cross(dx, dy));
    float radius = params.x;
    vec2 reach = radius * 0.5 * vec2(proj.x, proj.y) / max(-p.z, 0.2); // rayon projeté (uv)
    reach = min(reach, vec2(0.18));
    // Seize rotations sur un pavé 4×4 (ordre de Bayer) : la moyenne 4×4 du composite les réunit
    // toutes, il ne reste aucun motif.
    ivec2 cell = ivec2(gl_FragCoord.xy) & 3;
    int bayer = ((cell.x ^ cell.y) & 1) * 8 + (cell.y & 1) * 4 + (((cell.x ^ cell.y) >> 1) & 1) * 2 + ((cell.y >> 1) & 1);
    float turn = (float(bayer) + 0.5) / 16.0 * 6.2831853;
    float occlusion = 0.0;
    for (int i = 0; i < kSamples; ++i) {
        float k = (float(i) + 0.5) / float(kSamples), a = float(i) * 2.3999632 + turn;
        vec3 v = ViewPosition(vUv + vec2(cos(a), sin(a)) * sqrt(k) * reach) - p;
        float d2 = dot(v, v);
        float fall = max(1.0 - d2 / (radius * radius), 0.0);
        occlusion += max(dot(n, v) / sqrt(d2 + 1e-5) - 0.12, 0.0) * fall;
    }
    float ao = clamp(1.0 - 2.2 * params.y * occlusion / float(kSamples), 0.0, 1.0);
    outColor = vec4(ao, ao, ao, 1.0);
}
