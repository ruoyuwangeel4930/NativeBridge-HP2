#version 450
// glslang and spirv-val smoke test. This shader is never packaged.
layout(location=0) in vec4 position;
layout(location=1) in vec4 color;
layout(location=0) out vec4 diffuse;

void main() {
    gl_Position = position;
    diffuse = color;
}
