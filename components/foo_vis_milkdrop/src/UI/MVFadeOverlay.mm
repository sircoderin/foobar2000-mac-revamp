//
//  MVFadeOverlay.mm
//  foo_vis_milkdrop
//

#import "MVFadeOverlay.h"
#include "../fb2k_sdk.h"
#include <string>

#pragma clang diagnostic ignored "-Wdeprecated-declarations"   // OpenGL is deprecated but required here

namespace {

// A triangle covering clip space: (-1,-1), (3,-1), (-1,3). No vertex buffer.
const char *kVertexSource =
    "#version 150\n"
    "void main() {\n"
    "    vec2 p = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);\n"
    "    gl_Position = vec4(p, 0.0, 1.0);\n"
    "}\n";

const char *kFragmentSource =
    "#version 150\n"
    "uniform vec4 uColor;\n"
    "out vec4 fragColor;\n"
    "void main() { fragColor = uColor; }\n";

// The info log, cut to a length that fits one console line.
template <typename GetLog>
std::string infoLog(GLuint object, GetLog getLog) {
    char buf[512] = {0};
    GLsizei len = 0;
    getLog(object, (GLsizei)(sizeof(buf) - 1), &len, buf);
    return std::string(buf, (size_t)(len > 0 ? len : 0));
}

GLuint compile(GLenum type, const char *source) {
    GLuint s = glCreateShader(type);
    if (!s) return 0;
    glShaderSource(s, 1, &source, nullptr);
    glCompileShader(s);
    GLint ok = GL_FALSE;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (ok != GL_TRUE) {
        FB2K_console_formatter() << "[MilkDrop Visualizer] Overlay shader compile failed: "
                                 << infoLog(s, glGetShaderInfoLog).c_str();
        glDeleteShader(s);
        return 0;
    }
    return s;
}

} // namespace

bool MVFadeOverlay::create() {
    if (program_) return true;
    GLuint vs = compile(GL_VERTEX_SHADER, kVertexSource);
    GLuint fs = compile(GL_FRAGMENT_SHADER, kFragmentSource);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return false;
    }
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glBindFragDataLocation(p, 0, "fragColor");
    glLinkProgram(p);
    glDetachShader(p, vs);
    glDetachShader(p, fs);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = GL_FALSE;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (ok != GL_TRUE) {
        FB2K_console_formatter() << "[MilkDrop Visualizer] Overlay program link failed: "
                                 << infoLog(p, glGetProgramInfoLog).c_str();
        glDeleteProgram(p);
        return false;
    }
    program_ = p;
    colorLoc_ = glGetUniformLocation(p, "uColor");
    glGenVertexArrays(1, &vao_);   // core profile draws need a bound VAO, even without attributes
    return true;
}

void MVFadeOverlay::draw(float dim, float flash) {
    if (!program_ || !vao_ || (dim <= 0 && flash <= 0)) return;

    // Saved state, restored below.
    GLint prevProgram = 0, prevVao = 0;
    GLint srcRGB = 0, dstRGB = 0, srcA = 0, dstA = 0, eqRGB = 0, eqA = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &prevProgram);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
    glGetIntegerv(GL_BLEND_SRC_RGB, &srcRGB);
    glGetIntegerv(GL_BLEND_DST_RGB, &dstRGB);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &srcA);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &dstA);
    glGetIntegerv(GL_BLEND_EQUATION_RGB, &eqRGB);
    glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &eqA);
    const GLboolean blend = glIsEnabled(GL_BLEND);
    const GLboolean depth = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean cull = glIsEnabled(GL_CULL_FACE);
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);

    glEnable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glBlendEquation(GL_FUNC_ADD);
    // Colour: SRC_ALPHA, ONE_MINUS_SRC_ALPHA; the target's alpha stays as it is (opaque layer).
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    glUseProgram(program_);
    glBindVertexArray(vao_);
    if (dim > 0) {
        glUniform4f(colorLoc_, 0, 0, 0, dim > 1 ? 1 : dim);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    if (flash > 0) {
        glUniform4f(colorLoc_, 1, 1, 1, flash > 1 ? 1 : flash);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }

    glBindVertexArray((GLuint)prevVao);
    glUseProgram((GLuint)prevProgram);
    glBlendEquationSeparate((GLenum)eqRGB, (GLenum)eqA);
    glBlendFuncSeparate((GLenum)srcRGB, (GLenum)dstRGB, (GLenum)srcA, (GLenum)dstA);
    if (!blend) glDisable(GL_BLEND);
    if (depth) glEnable(GL_DEPTH_TEST);
    if (cull) glEnable(GL_CULL_FACE);
    if (scissor) glEnable(GL_SCISSOR_TEST);
}

void MVFadeOverlay::destroy() {
    if (vao_) glDeleteVertexArrays(1, &vao_);
    if (program_) glDeleteProgram(program_);
    vao_ = 0;
    program_ = 0;
    colorLoc_ = -1;
}
