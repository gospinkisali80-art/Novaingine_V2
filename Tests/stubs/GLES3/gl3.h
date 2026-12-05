#pragma once

#include <cstddef>
#include <cstdint>

using GLenum = unsigned int;
using GLuint = unsigned int;
using GLint = int;
using GLsizei = int;
using GLboolean = unsigned char;
using GLsizeiptr = std::ptrdiff_t;
using GLintptr = std::ptrdiff_t;

constexpr GLenum GL_ARRAY_BUFFER = 0x8892;
constexpr GLenum GL_ELEMENT_ARRAY_BUFFER = 0x8893;
constexpr GLenum GL_DYNAMIC_DRAW = 0x88E8;
constexpr GLenum GL_STATIC_DRAW = 0x88E4;
constexpr GLenum GL_FLOAT = 0x1406;
constexpr GLboolean GL_FALSE = 0;

inline void glDeleteBuffers(GLsizei, const GLuint*) {}
inline void glDeleteVertexArrays(GLsizei, const GLuint*) {}
inline void glGenBuffers(GLsizei n, GLuint* buffers) {
    for (GLsizei i=0;i<n;++i) buffers[i]=0;
}
inline void glGenVertexArrays(GLsizei n, GLuint* arrays) {
    for (GLsizei i=0;i<n;++i) arrays[i]=0;
}
inline void glBindBuffer(GLenum, GLuint) {}
inline void glBindVertexArray(GLuint) {}
inline void glBufferData(GLenum, GLsizeiptr, const void*, GLenum) {}
inline void glBufferSubData(GLenum, GLintptr, GLsizeiptr, const void*) {}
inline void glEnableVertexAttribArray(GLuint) {}
inline void glVertexAttribPointer(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*) {}
