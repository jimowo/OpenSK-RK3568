#version 450
layout(location=0) out vec2 xy;
void main() {
    xy=vec2((gl_VertexIndex<<1)&2,gl_VertexIndex&2)*2.-1.;
    gl_Position=vec4(xy,1,1);
}
