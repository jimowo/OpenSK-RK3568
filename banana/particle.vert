#version 450
#extension GL_GOOGLE_include_directive : require
precision highp float;
precision highp int;
#include "frame.glsl"
// An OskParticleDraw supplies one 32-byte instance per camera-facing quad.
layout(location=0) in ivec4 corner;
layout(location=1) in vec4 centreSize;
layout(location=2) in vec4 color;
layout(location=3) in vec2 rotation;
layout(location=4) in vec4 rect;
layout(location=0) out vec2 uv;
layout(location=1) out mediump vec4 light;

layout(location=3) out mediump float fogMix;
layout(location=4) out vec3 world;
void main() {
    vec2 p=vec2(corner.xy);
    vec2 r=mat2(rotation,vec2(-rotation.y,rotation.x))*p*centreSize.w;
    vec3 wp=centreSize.xyz+vec3(pc.model[0].w,pc.model[1].w,pc.model[2].w)
         +f.right.xyz*r.x+f.up.xyz*r.y;
    vec4 v=vec4(wp,1);
    gl_Position=vec4(dot(f.vp[0],v),-dot(f.vp[1],v),dot(f.vp[2],v),dot(f.vp[3],v));
    world=wp;
    uv=mix(rect.xy,rect.zw,vec2(.5)+p*vec2(.5,-.5))*pc.uv.xy+pc.uv.zw;
    light=vec4(color.rgb,color.a*pc.bias.w);
    fogMix=clamp(f.horizon.a,0.,1.)*smoothstep(f.fog.a,f.sky.a,length(wp));
}
