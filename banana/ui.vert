#version 450
layout(location=0) in vec2 pos;
layout(location=1) in vec2 uv0;
layout(location=2) in vec4 color;
layout(location=3) in vec4 add;
layout(location=0) out vec2 uv;
layout(location=1) out vec4 tint;
layout(location=2) out vec4 extra;
void main(){
    // Original 960x544 layout centered on the 4:3 panel, square UI pixels.
    gl_Position=vec4((pos-vec2(480.,272.))/vec2(480.,360.),0,1);
    uv=uv0; tint=color; extra=add;
}
