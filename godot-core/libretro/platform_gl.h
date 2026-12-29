#pragma once

#ifndef GLES_API_ENABLED
#define GLES_API_ENABLED
#endif

#ifndef GLAD_GLES2
#define GLAD_GLES2
#endif

// Before Godot 4.7 whoever wants EGL asks for this file.
#include <thirdparty/glad/glad/egl.h> // IWYU pragma: export.
#include <thirdparty/glad/glad/gl.h> // IWYU pragma: export.
