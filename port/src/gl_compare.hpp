#pragma once

// Headless check of the OpenGL renderer (D-059, LX-12): with AMG_GL_COMPARE=1, every --shot of amagami_vm also draws the
// scene with GlRenderer in a hidden window and prints how far it is from the CPU renderer (one GLCMP line: stderr, or appended to the file AMG_GL_COMPARE names).
// AMG_GL_COMPARE_PNG=1 also writes the GPU picture beside the shot (FILE.gl.png). Only in builds with SDL3 (AMG_GL).

#include <string>

namespace amg {

struct Graphics;

bool gl_compare_wanted();
void gl_compare_shot(const Graphics& graphics, const std::string& path);

}  // namespace amg
