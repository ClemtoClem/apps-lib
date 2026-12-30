#version 450
// Segments d'épaisseur constante à l'écran : un rectangle par instance, face à la caméra.
layout(location = 0) in vec3 inStart;
layout(location = 1) in vec4 inColor; // linéaire
layout(location = 2) in vec3 inEnd;
layout(location = 3) in float inWidth; // pixels ; négative : dessiné par-dessus tout

layout(set = 1, binding = 0) uniform Frame {
    mat4 viewProj;
    mat4 lightViewProj;
};
layout(set = 1, binding = 1) uniform Lines {
    vec4 target; // xy : taille en pixels, z : décalage vers la caméra, w : 1 en projection parallèle
};

layout(location = 0) out vec4 vColor;
layout(location = 1) noperspective out vec2 vAcross; // distance à l'axe, demi-épaisseur (pixels)

void main() {
    vec4 a = viewProj * vec4(inStart, 1.0), b = viewProj * vec4(inEnd, 1.0);
    // Partie derrière la caméra retirée avant la division par w.
    const float near = 1e-3;
    if (a.w < near && b.w >= near)
        a = mix(a, b, (near - a.w) / (b.w - a.w));
    else if (b.w < near && a.w >= near)
        b = mix(b, a, (near - b.w) / (a.w - b.w));
    const vec2 corners[6] = vec2[](vec2(0, -1), vec2(1, -1), vec2(1, 1), vec2(0, -1), vec2(1, 1), vec2(0, 1));
    vec2 corner = corners[gl_VertexIndex];
    vec2 along = (b.xy / b.w - a.xy / a.w) * target.xy;
    along = dot(along, along) > 1e-8 ? normalize(along) : vec2(1, 0);
    float width = abs(inWidth), half_ = max(width, 1.0) * 0.5, reach = half_ + 0.75; // marge du lissage
    vec4 p = corner.x < 0.5 ? a : b;
    vec2 offset = vec2(-along.y, along.x) * corner.y * reach + along * (corner.x * 2.0 - 1.0) * half_;
    p.xy += offset * 2.0 / target.xy * p.w;
    if (inWidth < 0.0)
        p.z = 0.0;
    else // posé sur sa face, le trait passe juste devant elle
        p.z -= target.z * (target.w > 0.5 ? 1.0 : p.w - p.z);
    if (a.w < near && b.w < near)
        p = vec4(0, 0, -1, 1); // hors champ
    vColor = vec4(inColor.rgb, inColor.a * min(width, 1.0));
    vAcross = vec2(corner.y * reach, half_);
    gl_Position = p;
}
