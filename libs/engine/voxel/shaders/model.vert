#version 450
// Modèle texturé (joueur, skin 64×64) : sommets en coordonnées locales (origine aux
// pieds), transformés par une matrice de modèle (translation + rotation autour de Y).
layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUv; // 0..1 dans la texture de skin

layout(set = 1, binding = 0) uniform Frame {
    mat4 viewProj;
    vec4 cameraPos;
    vec4 fog;
};
layout(set = 1, binding = 1) uniform ModelData {
    mat4 model;
    vec4 tint;   // lumière reçue (rgb) ; a ≥ 2 : personnage, a − 2 = cel-shading (1) + trame (2)
    vec4 shader; // x = liseré, y = émissif, z = opacité, w = pulsation
};

layout(location = 0) out vec2 vUv;
layout(location = 1) out float vShade;
layout(location = 2) out float vFog;
layout(location = 3) out float vDist;
layout(location = 4) out vec4 vTint; // a = style et matière (personnages) : voir model.frag
layout(location = 5) out vec3 vNormal;
layout(location = 6) out vec3 vWorld;
layout(location = 7) out vec4 vShader;
layout(location = 8) flat out float vCode;
layout(location = 9) out float vOpen; // lumière ambiante reçue : 0 au creux, 1 à découvert

void main() {
    vec4 world = model * vec4(inPos, 1.0);
    gl_Position = viewProj * world;
    vUv = inUv;
    vec3 n = normalize(mat3(model) * inNormal);
    // Même ombrage que les faces des blocs : dessus clair, dessous sombre.
    vShade = 0.78 * n.x * n.x + 0.9 * n.z * n.z + (n.y >= 0.0 ? 1.0 : 0.55) * n.y * n.y;
    vTint = tint;
    // Personnages : la longueur de la normale porte le code de matière et l'ombre ambiante.
    float coded = length(inNormal) - 0.5;
    vCode = tint.a > 1.5 ? floor(coded) : 0.0;
    vOpen = tint.a > 1.5 ? clamp((coded - vCode - 0.05) / 0.9, 0.0, 1.0) : 1.0;
    vShader = shader;
    vNormal = n;
    vWorld = world.xyz;
    float d = length(world.xyz - cameraPos.xyz);
    vFog = clamp((d - fog.x) / max(fog.y - fog.x, 1.0), 0.0, 1.0);
    vDist = d;
}
