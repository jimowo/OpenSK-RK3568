#version 450
#extension GL_GOOGLE_include_directive : require
precision highp float;
precision highp int;
#include "frame.glsl"
layout(set=1,binding=0) uniform sampler2D img[5];
layout(location=0) in vec2 uv;
layout(location=1) in mediump vec4 light;
#ifdef LAND
layout(location=2) in mediump vec4 layers;
#endif
layout(location=3) in mediump float fogMix;
#if !defined(SUN_ONLY) && !defined(LAND) && !defined(PALETTE)
layout(location=4) in vec3 world;
#endif
layout(location=0) out vec4 result;
layout(constant_id=0) const uint experiment=0u;
vec4 fetchColor(sampler2D src,vec2 coord){
    return experiment==3u ? vec4(1) : texture(src,coord);
}
void main(){
    if(experiment==1u){result=vec4(0.5,0.5,0.5,1);return;}
    vec4 sample0=fetchColor(img[0],uv);
#if defined(PALETTE)
#ifdef ALPHA_ONLY
    vec3 c=sample0.rgb*light.rgb*pc.extra.rgb*pc.extra.a;
#else
    vec3 c=fetchColor(img[1],clamp(vec2(sample0.g,light.r*pc.extra.r),.003,.997)).rgb*pc.extra.a;
#endif
#ifdef LOOKUP_ALPHA
    float alpha=fetchColor(img[1],clamp(vec2(sample0.a,light.a),.003,.997)).a;
#else
    float alpha=sample0.a*light.a;
#endif
    result=vec4(mix(c,f.fog.rgb,fogMix),alpha);
#elif defined(FAST_EFFECT)
#ifdef SIMPLE_CUT
    if (experiment!=2u && sample0.a*light.a < pc.scale.w) discard;
#endif
    vec3 c=sample0.rgb*light.rgb*pc.extra.rgb*pc.extra.a;
    result=vec4(mix(c,f.fog.rgb,fogMix),sample0.a*light.a);
#elif defined(FAST_WATER)
    vec2 q=(world.xy+f.eye.xy)*.028;
    float ripple=sin(q.x+f.eye.w)*cos(q.y+q.x*.45-f.eye.w*.7);
    vec3 c=mix(vec3(.055,.18,.22),f.horizon.rgb,.27+.07*ripple);
    result=vec4(mix(c,f.fog.rgb,fogMix),.77);
#elif defined(LAND)
    vec3 tex=sample0.rgb*max(0.,1.-dot(layers,vec4(1)))+
        fetchColor(img[1],uv).rgb*layers.x + fetchColor(img[2],uv).rgb*layers.y+
        fetchColor(img[3],uv).rgb*layers.z + fetchColor(img[4],uv).rgb*layers.w;
    result=vec4(mix(tex*light.rgb,f.fog.rgb,fogMix),1);
#elif defined(SUN_ONLY)
#ifdef SIMPLE_CUT
    if (experiment!=2u && sample0.a*light.a < pc.scale.w) discard;
#endif
    if(experiment==5u){result=vec4(1);return;}
    result=vec4(mix(sample0.rgb*light.rgb,f.fog.rgb,fogMix),sample0.a*light.a);
#else
    float alpha=sample0.a*light.a;
    if(experiment!=2u && alpha<pc.scale.w) discard;
    if(pc.flags.z==64u) {
        uvec2 cell=uvec2(clamp(floor((world.xy+f.eye.xy-pc.extra.xy)*pc.extra.z),vec2(0),vec2(3)));
        if(((pc.flags.w>>(cell.x+4u*cell.y))&1u)!=0u) discard;
    }
    if(experiment==5u){result=vec4(1);return;}
    vec3 c=sample0.rgb*(light.rgb+(pc.flags.z==64u?vec3(0):pc.extra.rgb));
    if ((pc.flags.x&64u)!=0u && pc.flags.z!=64u)
        c=sample0.rgb*(light.rgb+pc.extra.rgb*fetchColor(img[2],uv).rgb);
    if ((pc.flags.x&512u)!=0u) {
        c=sample0.rgb*light.rgb*pc.extra.rgb*pc.extra.a;
        // Effect meshes store greyscale/opacity in the base texture, not display colours.
        if ((pc.flags.x&2097152u)!=0u)
            c=fetchColor(img[1],clamp(vec2(sample0.g,light.r*pc.extra.r),.003,.997)).rgb*pc.extra.a;
        if ((pc.flags.x&4194304u)!=0u)
            alpha=fetchColor(img[1],clamp(vec2(sample0.a,light.a),.003,.997)).a;
    }
    if ((pc.flags.x&16384u)!=0u) {
        vec2 q=(world.xy+f.eye.xy)*.028;
        float ripple=sin(q.x+f.eye.w)*cos(q.y+q.x*.45-f.eye.w*.7);
        c=mix(vec3(.055,.18,.22),f.horizon.rgb,.27+.07*ripple);
        alpha=.77;
    }
    result=vec4(mix(c,f.fog.rgb,fogMix),alpha);
#endif
}
