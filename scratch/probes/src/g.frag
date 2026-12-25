#version 450
layout(push_constant) uniform P { int iters; float t; } pc;
layout(location = 0) out vec4 o;
void main() {
  float a = gl_FragCoord.x * 0.001 + pc.t, b = gl_FragCoord.y * 0.001;
  for (int i = 0; i < pc.iters; i++) { a = sin(a * 1.0001 + b); b = cos(b * 0.9999 + a); }
  o = vec4(a, b, a * b, 1);
}
