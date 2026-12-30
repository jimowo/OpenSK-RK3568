#version 450
#extension GL_GOOGLE_include_directive : require
precision highp float;
precision highp int;
#include "frame.glsl"
layout(location=0) in ivec4 position;
layout(location=1) in vec4 normal;
layout(location=2) in vec4 color;
#ifdef LAND
layout(location=3) in vec4 weights;
#else
layout(location=3) in vec2 uv0;
#endif
#ifdef SKIN
layout(location=4) in uvec4 indices;
layout(location=5) in vec4 boneWeights;
#endif
#ifndef LAND
layout(set=0,binding=1,std430) readonly buffer Bones { vec4 rows[]; } skin;
#endif
layout(location=0) out vec2 uv;
layout(location=1) out mediump vec4 light;
#ifdef LAND
layout(location=2) out mediump vec4 layers;
#endif
layout(location=3) out mediump float fogMix;
#if !defined(BLOCK) && !defined(LAND) && !defined(PALETTE)
layout(location=4) out vec3 world;
#endif
vec3 affine(vec4 a, vec4 b, vec4 c, vec4 v) {
    return vec3(dot(a,v),dot(b,v),dot(c,v));
}
layout(constant_id=0) const uint experiment=0u;
void main() {
#ifdef BLOCK
    vec3 p=vec3(position.xyz);
#else
    vec3 p=vec3(position.xyz)*pc.scale.xyz+pc.bias.xyz;
#endif
    vec3 n=normal.xyz;
#ifdef SKIN
    if(pc.flags.y!=0u) {
        vec3 pos=vec3(0), norm=vec3(0);
#ifdef SHORT_TEST
        // Only omit trailing zero lanes. Non-contiguous influences keep
        // the original addition order, including every non-zero weight.
        int lanes=4;
        if(pc.flags.z==66u && boneWeights.z==0.0 && boneWeights.w==0.0)
            lanes=boneWeights.y==0.0 ? 1 : 2;
#else
        const int lanes=4;
#endif
        for (int k=0;k<lanes;++k) {
            uint b=pc.flags.y-1u+indices[k]*3u;
            float w=boneWeights[k];
            if(w>0.0) {
                vec4 a=skin.rows[b],d=skin.rows[b+1],c=skin.rows[b+2];
                pos+=affine(a,d,c,vec4(p,1))*w;
                norm+=affine(a,d,c,vec4(n,0))*w;
            }
        }
        p=pos; n=norm;
    }
#endif
    vec4 a0=pc.model[0],a1=pc.model[1],a2=pc.model[2];
#if !defined(SKIN) && !defined(LAND) && !defined(BLOCK)
    if (pc.flags.y!=0u) {
        uint start=pc.flags.y-1u+3u*uint(gl_InstanceIndex);
        a0=skin.rows[start];a1=skin.rows[start+1u];a2=skin.rows[start+2u];
    }
#endif
    vec3 wp;
#ifdef SKIN
#ifdef SHORT_TEST
    if(pc.flags.z==65u || pc.flags.z==66u){
#else
    if(pc.flags.z==65u){
#endif
        wp=p+vec3(a0.w,a1.w,a2.w);
    }else
#endif
    {
        wp=affine(a0,a1,a2,vec4(p,1));
#ifndef BLOCK
        n=affine(a0,a1,a2,vec4(n,0));
#endif
    }
    n*=inversesqrt(max(dot(n,n),0.000001));
    uint flags=pc.flags.x;
    float sun=1.0;
#ifdef LAND
    uv=(wp.xy+f.eye.xy)*vec2(1,-1)*(24./4096.);
    layers=weights;
    vec4 tint=vec4(color.rgb,1);
    sun=color.a;
#else
    uv=uv0*pc.uv.xy+pc.uv.zw;
    vec4 tint=vec4((flags&8u)!=0u?color.rgb:vec3(1),(flags&16u)!=0u?color.a:1.0);
    if(pc.flags.z==1u) {
        wp.xy+=vec2(wp.y,-wp.x)*inversesqrt(max(dot(wp.xy,wp.xy),1.0))*normal.x*color.a*pc.extra.a;
        n=vec3(0,0,1);
        tint.a=1.;
    }
    if ((flags&262144u)!=0u) {
        // Opacity falls off at grazing angles on sheets of fog and distant clouds.
        vec4 curve=unpackUnorm4x8(pc.flags.w);
        curve.xy=curve.xy*2.-1.;
        float d=curve.x-curve.y;
        float nv=abs(dot(n,wp))*inversesqrt(max(dot(wp,wp),.0001));
        float weight=abs(d)>.0001 ? smoothstep(0.,1.,(nv-curve.y)/d) : 1.;
        tint.a*=mix(curve.w,curve.z,weight);
    } else if(pc.flags.w!=0u && pc.flags.z!=64u) {
        vec4 t=unpackUnorm4x8(pc.flags.w);
        tint.rgb*=mix(vec3(1.),t.rgb,0.6);
    }
#endif
    vec4 v=vec4(wp,1);
    gl_Position=vec4(dot(f.vp[0],v),-dot(f.vp[1],v),dot(f.vp[2],v),dot(f.vp[3],v));
#if !defined(BLOCK) && !defined(LAND) && !defined(PALETTE)
    world=wp;
#endif
#ifdef PALETTE
    vec3 lighting=vec3(1);
#elif defined(BLOCK)
    vec3 lighting=f.ambient.rgb+f.sunlight.rgb*max(0.,dot(n,pc.extra.xyz));
#else
    vec3 lighting=f.ambient.rgb+f.sunlight.rgb*max(0.,dot(n,f.sunDir.xyz))*sun;
#endif
#if !defined(SUN_ONLY) && !defined(PALETTE)
    for(int i=0;i<4;i++){
        if(float(i)>=f.sunDir.w) break;
        if ((flags & (1u << (27+i))) != 0u) continue;
        vec4 lamp=f.lamps[i*2];
        vec3 delta=lamp.xyz-wp;
        float r2=dot(delta,delta);
        float falloff=max(0.,1.-r2*lamp.w);
        lighting+=f.lamps[i*2+1].rgb*falloff*falloff*max(.12,dot(n,delta)*inversesqrt(max(1.,r2)));
    }
    if ((flags&512u)!=0u) lighting=vec3(1.);
#endif
    if(experiment==4u) lighting=vec3(1);
    light=vec4(lighting*tint.rgb,tint.a*pc.bias.w);
    fogMix=clamp(f.horizon.a,0.,1.)*smoothstep(f.fog.a,f.sky.a,length(wp));
}
