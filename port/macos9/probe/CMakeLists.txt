cmake_minimum_required(VERSION 3.9)
project(OpenGLProbe C)

add_application(OpenGLProbe TYPE "APPL" CREATOR "OGLp" opengl_probe.c opengl_probe.r)
set_target_properties(OpenGLProbe PROPERTIES C_STANDARD 99)
