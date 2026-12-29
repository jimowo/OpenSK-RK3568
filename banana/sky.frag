#version 450
#extension GL_GOOGLE_include_directive : require
#include "frame.glsl"
layout(location=0) in vec2 xy;
layout(location=0) out vec4 result;
void main() {
    vec3 ray=normalize(f.forward.xyz+f.right.xyz*xy.x*f.right.w-f.up.xyz*xy.y*f.up.w);
    float s=max(dot(ray,f.sunDir.xyz),0.);
    vec3 c=mix(f.horizon.rgb,f.sky.rgb,smoothstep(0.,.65,ray.z));
    c+=f.sunlight.rgb*(.25*pow(s,32.)+.65*pow(s,1600.));
    result=vec4(c,1);
}
