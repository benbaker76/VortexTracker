#include "gfx/Gl.h"

#include <SDL3/SDL.h>

#include <string>

namespace gl {

#ifndef __EMSCRIPTEN__
#define VT_GL_DEFINE(ret, name, args) ret(APIENTRY* vtgl_##name) args = nullptr;
VT_GL_FUNCTIONS(VT_GL_DEFINE)
#undef VT_GL_DEFINE
#endif

bool Load(const char** missing)
{
#ifndef __EMSCRIPTEN__
#define VT_GL_LOAD(ret, name, args)                                                  \
    vtgl_##name = reinterpret_cast<ret(APIENTRY*) args>(SDL_GL_GetProcAddress(#name)); \
    if (!vtgl_##name) {                                                              \
        if (missing)                                                                 \
            *missing = #name;                                                        \
        return false;                                                                \
    }
    VT_GL_FUNCTIONS(VT_GL_LOAD)
#undef VT_GL_LOAD
#endif
    (void)missing;
    return true;
}

const char* ShaderHeader()
{
#ifdef __EMSCRIPTEN__
    return "#version 300 es\nprecision highp float;\n";
#else
    return "#version 330 core\n";
#endif
}

static GLuint compile(GLenum type, const char* source)
{
    GLuint shader = glCreateShader(type);
    const char* parts[2] = {ShaderHeader(), source};
    glShaderSource(shader, 2, parts, nullptr);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(shader, sizeof log, nullptr, log);
        SDL_Log("shader: %s", log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

GLuint MakeProgram(const char* vertexSource, const char* fragmentSource)
{
    GLuint vs = compile(GL_VERTEX_SHADER, vertexSource);
    GLuint fs = compile(GL_FRAGMENT_SHADER, fragmentSource);
    if (!vs || !fs) {
        if (vs)
            glDeleteShader(vs);
        if (fs)
            glDeleteShader(fs);
        return 0;
    }
    GLuint program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(program, sizeof log, nullptr, log);
        SDL_Log("program: %s", log);
        glDeleteProgram(program);
        return 0;
    }
    return program;
}

} // namespace gl
