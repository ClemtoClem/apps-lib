#version 450
layout(location = 0) in vec4 vColor;
layout(location = 1) noperspective in vec2 vAcross;
layout(location = 0) out vec4 outColor;

void main() { outColor = vec4(vColor.rgb, vColor.a * clamp(vAcross.y + 0.5 - abs(vAcross.x), 0.0, 1.0)); }
