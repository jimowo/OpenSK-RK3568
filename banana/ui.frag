#version 450
layout(set=1,binding=0) uniform sampler2D img[5];
layout(location=0) in vec2 uv;
layout(location=1) in vec4 tint;
layout(location=2) in vec4 extra;
layout(location=0) out vec4 result;
void main(){result=texture(img[0],uv)*tint+extra;}
