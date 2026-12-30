/* Jelly5 for iPhone. SPDX-License-Identifier: GPL-3.0-or-later
 * device.h on OpenGL ES 3 without a window, for the test harness only. */
#include "device.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

std::atomic<const char *> g_shot{nullptr};
bool write_png(const char *path, const uint8_t *rgba, int w, int h);

namespace dev {
struct Tex { GLuint id; int w, h; };
namespace {
GLuint s_ui, s_blur, s_glass, s_vao, s_vbo, s_ibo, s_fbo[3], s_tex[3];
int s_w, s_h;
GLuint shader(GLenum kind, const std::string &src)
{
    GLuint s = glCreateShader(kind);
    const char *p = src.c_str();
    glShaderSource(s, 1, &p, nullptr);
    glCompileShader(s);
    GLint ok;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char b[2048]; glGetShaderInfoLog(s, sizeof b, nullptr, b); std::fprintf(stderr, "shader: %s\n", b); std::abort(); }
    return s;
}
GLuint program(const char *vs, const std::string &fs)
{
    GLuint p = glCreateProgram();
    glAttachShader(p, shader(GL_VERTEX_SHADER, vs));
    glAttachShader(p, shader(GL_FRAGMENT_SHADER, fs));
    glLinkProgram(p);
    return p;
}
const char *kVs = R"(#version 300 es
layout(location=0) in vec2 p; layout(location=1) in vec4 c; layout(location=2) in vec2 t;
uniform vec2 size; out vec4 vc; out vec2 vt;
void main(){ vc=c; vt=t; gl_Position=vec4(p/size*vec2(2,-2)+vec2(-1,1),0,1); })";
const char *kFs = R"(#version 300 es
precision highp float; in vec4 vc; in vec2 vt; out vec4 o; uniform sampler2D s; uniform vec4 clip; uniform float rad; uniform vec2 size;
void main(){ float a=1.0; if(rad>0.0){ vec2 px=vec2(gl_FragCoord.x,size.y-gl_FragCoord.y); vec2 c=0.5*(clip.xy+clip.zw), h=0.5*(clip.zw-clip.xy);
 vec2 q=abs(px-c)-(h-vec2(rad)); float d=length(max(q,0.0))+min(max(q.x,q.y),0.0)-rad; a=clamp(0.5-d,0.0,1.0);} o=texture(s,vt)*vc*a; })";
const char *kQuadVs = R"(#version 300 es
out vec2 uv; void main(){ vec2 p=vec2(float(gl_VertexID&1),float(gl_VertexID>>1)); uv=p; gl_Position=vec4(p*2.0-1.0,0,1); })";
const char *kBlurFs = R"(#version 300 es
precision highp float; in vec2 uv; out vec4 o; uniform sampler2D s; uniform vec2 dir; uniform float sigma;
void main(){ vec4 c=texture(s,uv); float t=1.0; for(int i=1;i<=15;i++){ float d=3.0*sigma*float(i)/15.0; float w=exp(-d*d/(2.0*sigma*sigma)); c+=w*(texture(s,uv+dir*d)+texture(s,uv-dir*d)); t+=2.0*w; } o=c/t; })";
std::string glass_fs()
{   /* the shader of app/shaders/liquid_glass.pipe, kept in port/shaders */
    FILE *f = std::fopen((std::string(std::getenv("JELLY5_PORT")) + "/shaders/liquid_glass.frag").c_str(), "rb");
    std::string s; char b[4096]; size_t n;
    while (f && (n = std::fread(b, 1, sizeof b, f)) > 0) s.append(b, n);
    if (f) std::fclose(f);
    return s;
}
void target(int i) { glBindFramebuffer(GL_FRAMEBUFFER, s_fbo[i]); glViewport(0, 0, s_w, s_h); }
}

bool init()
{
    auto get = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDisplay d = get(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
    if (!eglInitialize(d, nullptr, nullptr)) return false;
    eglBindAPI(EGL_OPENGL_ES_API);
    const EGLint ca[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE}, cf[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, 0, EGL_NONE};
    EGLConfig c; EGLint n = 0;
    eglChooseConfig(d, cf, &c, 1, &n);
    EGLContext x = eglCreateContext(d, n ? c : (EGLConfig)0, EGL_NO_CONTEXT, ca);
    if (!eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, x)) return false;
    s_ui = program(kVs, kFs), s_blur = program(kQuadVs, kBlurFs), s_glass = program(kQuadVs, glass_fs());
    glGenVertexArrays(1, &s_vao); glBindVertexArray(s_vao);
    glGenBuffers(1, &s_vbo); glGenBuffers(1, &s_ibo);
    glGenFramebuffers(3, s_fbo); glGenTextures(3, s_tex);
    glDisable(GL_CULL_FACE);
    return true;
}
Tex *tex_create(const uint32_t *px, int w, int h, int stride)
{
    Tex *t = new Tex{0, w, h};
    glGenTextures(1, &t->id); glBindTexture(GL_TEXTURE_2D, t->id);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, stride);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    for (GLenum p : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, p, GL_LINEAR);
    for (GLenum p : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, p, GL_CLAMP_TO_EDGE);
    return t;
}
void tex_free(Tex *t) { if (t) { glDeleteTextures(1, &t->id); delete t; } }
bool frame_begin(int w, int h)
{
    if (w != s_w || h != s_h) {
        s_w = w, s_h = h;
        for (int i = 0; i < 3; i++) {
            glBindTexture(GL_TEXTURE_2D, s_tex[i]);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            for (GLenum p : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, p, GL_LINEAR);
            for (GLenum p : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, p, GL_CLAMP_TO_EDGE);
            glBindFramebuffer(GL_FRAMEBUFFER, s_fbo[i]);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_tex[i], 0);
        }
    }
    target(0);
    glDisable(GL_SCISSOR_TEST); glClearColor(0, 0, 0, 0); glClear(GL_COLOR_BUFFER_BIT);
    glEnable(GL_SCISSOR_TEST); glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    return true;
}
void frame_end()
{
    glFinish();
    if (const char *path = g_shot.load()) {
        std::vector<uint8_t> px((size_t)s_w * s_h * 4);
        glReadPixels(0, 0, s_w, s_h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        write_png(path, px.data(), s_w, s_h);
        g_shot = nullptr;
    }
}
void scissor(int x, int y, int w, int h) { glScissor(x, s_h - y - h, w, h); }
void draw(const Vertex *v, int nv, const uint16_t *idx, int ni, const Tex *t, const float *clip, float radius)
{
    glUseProgram(s_ui);
    glBindBuffer(GL_ARRAY_BUFFER, s_vbo); glBufferData(GL_ARRAY_BUFFER, nv * sizeof *v, v, GL_STREAM_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s_ibo); glBufferData(GL_ELEMENT_ARRAY_BUFFER, ni * 2, idx, GL_STREAM_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, 0, sizeof *v, (void *)0);
    glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, 1, sizeof *v, (void *)8);
    glVertexAttribPointer(2, 2, GL_FLOAT, 0, sizeof *v, (void *)12);
    for (int i = 0; i < 3; i++) glEnableVertexAttribArray(i);
    glBindTexture(GL_TEXTURE_2D, t->id);
    glUniform2f(glGetUniformLocation(s_ui, "size"), s_w, s_h);
    glUniform4fv(glGetUniformLocation(s_ui, "clip"), 1, clip);
    glUniform1f(glGetUniformLocation(s_ui, "rad"), radius);
    glDrawElements(GL_TRIANGLES, ni, GL_UNSIGNED_SHORT, 0);
}
bool glass(int x0, int y0, int x1, int y1, float sigma, int sx, int sy, int sw, int sh, const Glass &g)
{
    for (int i = 0; i < 3; i++) glDisableVertexAttribArray(i);
    glDisable(GL_BLEND);
    const int reach = (int)std::ceil(3 * sigma + 2);
    glUseProgram(s_blur);
    glUniform1f(glGetUniformLocation(s_blur, "sigma"), std::max(sigma, 0.5f));
    target(1); glBindTexture(GL_TEXTURE_2D, s_tex[0]);
    scissor(x0, std::max(0, y0 - reach), x1 - x0, y1 - y0 + 2 * reach);
    glUniform2f(glGetUniformLocation(s_blur, "dir"), 1.f / s_w, 0); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    target(2); glBindTexture(GL_TEXTURE_2D, s_tex[1]);
    scissor(x0, y0, x1 - x0, y1 - y0);
    glUniform2f(glGetUniformLocation(s_blur, "dir"), 0, 1.f / s_h); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    target(0); glBindTexture(GL_TEXTURE_2D, s_tex[2]); glEnable(GL_BLEND);
    glUseProgram(s_glass);
    scissor(sx, sy, sw, sh);
    glUniform4fv(glGetUniformLocation(s_glass, "g"), 6, g.rect);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    return true;
}
}
