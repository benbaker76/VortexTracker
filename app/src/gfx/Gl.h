// The OpenGL the tracker draws with: 3.3 core on the desktop, ES 3.0 (WebGL 2)
// on the web. The shaders are written once for both (see Gl::ShaderHeader).
//
// On the desktop the entry points are loaded through SDL at start-up rather
// than with a loader library: the list below is all the app calls.
#pragma once

#ifdef __EMSCRIPTEN__
#include <GLES3/gl3.h>
#else
#include <SDL3/SDL_opengl.h>
#endif

namespace gl {

#ifndef __EMSCRIPTEN__
// X(return, name, args)
#define VT_GL_FUNCTIONS(X)                                                                          \
    X(void, glActiveTexture, (GLenum))                                                              \
    X(void, glAttachShader, (GLuint, GLuint))                                                       \
    X(void, glBindBuffer, (GLenum, GLuint))                                                         \
    X(void, glBindTexture, (GLenum, GLuint))                                                        \
    X(void, glBindVertexArray, (GLuint))                                                            \
    X(void, glBlendFunc, (GLenum, GLenum))                                                          \
    X(void, glBlendFuncSeparate, (GLenum, GLenum, GLenum, GLenum))                                  \
    X(void, glBufferData, (GLenum, GLsizeiptr, const void*, GLenum))                                \
    X(void, glBufferSubData, (GLenum, GLintptr, GLsizeiptr, const void*))                           \
    X(void, glClear, (GLbitfield))                                                                  \
    X(void, glClearColor, (GLfloat, GLfloat, GLfloat, GLfloat))                                     \
    X(void, glCompileShader, (GLuint))                                                              \
    X(GLuint, glCreateProgram, (void))                                                              \
    X(GLuint, glCreateShader, (GLenum))                                                             \
    X(void, glDeleteBuffers, (GLsizei, const GLuint*))                                              \
    X(void, glDeleteProgram, (GLuint))                                                              \
    X(void, glDeleteShader, (GLuint))                                                               \
    X(void, glDeleteTextures, (GLsizei, const GLuint*))                                             \
    X(void, glDeleteVertexArrays, (GLsizei, const GLuint*))                                         \
    X(void, glDisable, (GLenum))                                                                    \
    X(void, glDrawArrays, (GLenum, GLint, GLsizei))                                                 \
    X(void, glDrawElements, (GLenum, GLsizei, GLenum, const void*))                                 \
    X(void, glEnable, (GLenum))                                                                     \
    X(void, glEnableVertexAttribArray, (GLuint))                                                    \
    X(void, glGenBuffers, (GLsizei, GLuint*))                                                       \
    X(void, glGenTextures, (GLsizei, GLuint*))                                                      \
    X(void, glGenVertexArrays, (GLsizei, GLuint*))                                                  \
    X(GLenum, glGetError, (void))                                                                   \
    X(void, glGetProgramInfoLog, (GLuint, GLsizei, GLsizei*, GLchar*))                              \
    X(void, glGetProgramiv, (GLuint, GLenum, GLint*))                                               \
    X(void, glGetShaderInfoLog, (GLuint, GLsizei, GLsizei*, GLchar*))                               \
    X(void, glGetShaderiv, (GLuint, GLenum, GLint*))                                                \
    X(GLint, glGetUniformLocation, (GLuint, const GLchar*))                                         \
    X(void, glLinkProgram, (GLuint))                                                                \
    X(void, glPixelStorei, (GLenum, GLint))                                                         \
    X(void, glReadPixels, (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*))                   \
    X(void, glScissor, (GLint, GLint, GLsizei, GLsizei))                                            \
    X(void, glShaderSource, (GLuint, GLsizei, const GLchar* const*, const GLint*))                  \
    X(void, glTexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*)) \
    X(void, glTexParameteri, (GLenum, GLenum, GLint))                                               \
    X(void, glTexSubImage2D, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void*)) \
    X(void, glUniform1f, (GLint, GLfloat))                                                          \
    X(void, glUniform1i, (GLint, GLint))                                                            \
    X(void, glUniform2f, (GLint, GLfloat, GLfloat))                                                 \
    X(void, glUniform3f, (GLint, GLfloat, GLfloat, GLfloat))                                        \
    X(void, glUniform4f, (GLint, GLfloat, GLfloat, GLfloat, GLfloat))                               \
    X(void, glUseProgram, (GLuint))                                                                 \
    X(void, glVertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void*))        \
    X(void, glViewport, (GLint, GLint, GLsizei, GLsizei))

#define VT_GL_DECLARE(ret, name, args) extern ret(APIENTRY* vtgl_##name) args;
VT_GL_FUNCTIONS(VT_GL_DECLARE)
#undef VT_GL_DECLARE
#endif

// Loads the entry points from the current context. false names the first
// one missing in `missing`.
bool Load(const char** missing);

// "#version 330 core" or "#version 300 es" with a float precision, for the
// top of every shader.
const char* ShaderHeader();

// Compiles and links a program; 0 on failure (the log goes to SDL_Log).
GLuint MakeProgram(const char* vertexSource, const char* fragmentSource);

} // namespace gl

#ifndef __EMSCRIPTEN__
// The calls read as GL: each name is redirected to its loaded pointer, as a
// loader library does. (SDL_opengl.h has declared the real prototypes by
// now; nothing calls them.)
#define VT_GL_REDIRECT(ret, name, args) using gl::vtgl_##name;
VT_GL_FUNCTIONS(VT_GL_REDIRECT)
#undef VT_GL_REDIRECT
#include "gfx/GlNames.h"
#endif
