/* Jelly5 for iPhone. SPDX-License-Identifier: GPL-3.0-or-later
 * device.h on Metal. Everything is drawn into a picture of our own, so that glass can
 * read what is under it; the last step copies it to the screen. */
#include "device.h"
#include "platform.h"
#import "Phone.h"
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <algorithm>
#include <cmath>
#include <mutex>

static NSString *const kShaders = @R"(
#include <metal_stdlib>
using namespace metal;
struct V { float2 p; uchar4 c; float2 t; };
struct O { float4 pos [[position]]; float4 c; float2 t; };
struct U { float4 clip; float2 size; float radius; float pad; };
vertex O ui_v(uint i [[vertex_id]], const device packed_float2 *raw [[buffer(0)]], constant U &u [[buffer(1)]]) {
    const device uchar *b = (const device uchar *)raw + i * 20;
    float2 p = float2(*(const device packed_float2 *)b);
    uchar4 c = uchar4(*(const device packed_uchar4 *)(b + 8));
    float2 t = float2(*(const device packed_float2 *)(b + 12));
    return {float4(p / u.size * float2(2, -2) + float2(-1, 1), 0, 1), float4(c) / 255.0, t};
}
constexpr sampler smp(filter::linear, address::clamp_to_edge);
fragment float4 ui_f(O in [[stage_in]], constant U &u [[buffer(1)]], texture2d<float> s [[texture(0)]]) {
    float a = 1;
    if (u.radius > 0) {
        float2 c = 0.5 * (u.clip.xy + u.clip.zw), h = 0.5 * (u.clip.zw - u.clip.xy);
        float2 q = abs(in.pos.xy - c) - (h - u.radius);
        a = saturate(0.5 - (length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - u.radius));
    }
    return s.sample(smp, in.t) * in.c * a;
}
struct Q { float4 pos [[position]]; float2 uv; };
vertex Q quad_v(uint i [[vertex_id]]) {
    float2 p = float2(i & 1, i >> 1);
    return {float4(p * float2(2, -2) + float2(-1, 1), 0, 1), p};
}
struct B { float2 dir; float sigma; float pad; };
fragment float4 blur_f(Q in [[stage_in]], constant B &b [[buffer(0)]], texture2d<float> s [[texture(0)]]) {
    float4 c = s.sample(smp, in.uv); float t = 1;
    for (int i = 1; i <= 15; i++) {
        float d = 3.0 * b.sigma * float(i) / 15.0, w = exp(-d * d / (2.0 * b.sigma * b.sigma));
        c += w * (s.sample(smp, in.uv + b.dir * d) + s.sample(smp, in.uv - b.dir * d)); t += 2.0 * w;
    }
    return c / t;
}
fragment float4 copy_f(Q in [[stage_in]], texture2d<float> s [[texture(0)]]) { return s.sample(smp, in.uv); }

/* Jelly5's liquid glass pane: port/shaders/liquid_glass.frag, where it is explained. */
fragment float4 glass_f(Q in [[stage_in]], constant float4 *g [[buffer(0)]], texture2d<float> src [[texture(0)]]) {
    #define S(p) src.sample(smp, (p) * g[1].zw)
    float2 px = in.pos.xy, lo = g[0].xy, hi = g[0].zw;
    float2 c = 0.5 * (lo + hi), half_size = 0.5 * (hi - lo);
    float r = min(g[1].x, min(half_size.x, half_size.y));
    float2 rel = px - c, q = abs(rel) - (half_size - r), qo = max(q, 0.0);
    float d = length(qo) + min(max(q.x, q.y), 0.0) - r;
    float2 n = (qo.x > 0 || qo.y > 0) ? normalize(qo) : (q.x > q.y ? float2(1, 0) : float2(0, 1));
    n *= sign(rel + 1e-4);
    float coverage = saturate(0.5 - d);
    if (coverage <= 0) discard_fragment();
    float h = max(min(half_size.x, half_size.y), 1.0);
    float t = max(-d, 0.0) / h;
    float f = 1.0 - 2.3 * pow(5.2 * 2.718281828, -6.9 * t - 0.7);
    float pull = h * (1.0 - pow(saturate(f), 3.0)) * g[2].w;
    float2 off = -n * pull - rel * (g[5].z / (1.0 + g[5].z)), spread = -n * pull * g[5].w;
    float3 col = float3(S(px + off - spread).r, S(px + off).g, S(px + off + spread).b);
    float luma = dot(col, float3(0.2126, 0.7152, 0.0722));
    col = mix(float3(luma), col, g[3].x) * g[3].y;
    col = mix(col, g[4].rgb, g[3].z);
    col *= 1.0 - g[5].y * smoothstep(0.42, 0.9, luma);
    col = mix(col, float3(1), 0.09 * g[5].x);
    float2 L = normalize(g[2].xy);
    float lit = dot(n, L);
    float edge = 1.0 - smoothstep(0.0, 0.12 * h, -d);
    float ang = dot(normalize(rel / max(half_size, 1.0) + 1e-6), L);
    col *= 1.0 + 0.32 * g[2].z * ang * edge;
    float inner = smoothstep(1.5, 4.0, -d) * (1.0 - smoothstep(4.0, 14.0, -d));
    col *= 1.0 - inner * (0.10 + 0.12 * max(-lit, 0.0)) * g[2].z;
    float band = 1.0 - smoothstep(0.0, max(0.22 * h, 3.0), -d), hair = 1.0 - smoothstep(0.0, 1.4, -d);
    float side = 0.45 * pow(max(lit, 0.0), 1.5) + 0.12 * pow(max(-lit, 0.0), 1.5);
    col += (band * band * side * 0.45 + hair * side * 0.6) * g[2].z * (1.0 + 0.5 * g[5].x);
    float from_top = (px.y - lo.y) / max(hi.y - lo.y, 1.0);
    col += (1.0 - smoothstep(0.0, 0.5, from_top)) * g[4].a;
    col += (fract(sin(dot(px, float2(12.9898, 78.233))) * 43758.5453) - 0.5) * 0.02 * (1.0 - g[5].x);
    float a = coverage * g[3].w;
    return float4(saturate(col) * a, a * mix(0.62, 1.0, S(px).a));
}
)";

namespace dev {
struct Tex { id<MTLTexture> t; };
namespace {
struct Uniform { float clip[4], size[2], radius, pad; };
static_assert(sizeof(Vertex) == 20, "the vertex shader reads 20 bytes each");
constexpr int kFrames = 3;
constexpr NSUInteger kChunk = 2u << 20;

id<MTLDevice> s_dev;
id<MTLCommandQueue> s_queue;
id<MTLRenderPipelineState> s_ui, s_blur, s_glass, s_copy;
id<MTLTexture> s_pic[3];           /* the picture; blurred across; blurred down */
id<MTLCommandBuffer> s_cmd;
id<MTLRenderCommandEncoder> s_enc;
id<CAMetalDrawable> s_drawable;
dispatch_semaphore_t s_slots;
NSMutableArray<id<MTLBuffer>> *s_chunks[kFrames];
int s_frame, s_w, s_h;
size_t s_chunk;
NSUInteger s_used;
MTLScissorRect s_sc;
std::mutex s_gpu;                  /* held while a frame is made: the app may not leave the screen meanwhile */

id<MTLRenderPipelineState> pipeline(id<MTLLibrary> lib, NSString *v, NSString *f, bool blend)
{
    MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
    d.vertexFunction = [lib newFunctionWithName:v];
    d.fragmentFunction = [lib newFunctionWithName:f];
    MTLRenderPipelineColorAttachmentDescriptor *c = d.colorAttachments[0];
    c.pixelFormat = MTLPixelFormatBGRA8Unorm;
    if (blend) {
        c.blendingEnabled = YES;
        c.sourceRGBBlendFactor = c.sourceAlphaBlendFactor = MTLBlendFactorOne;
        c.destinationRGBBlendFactor = c.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    }
    NSError *e = nil;
    id<MTLRenderPipelineState> p = [s_dev newRenderPipelineStateWithDescriptor:d error:&e];
    if (!p)
        NSLog(@"jelly5: %@/%@: %@", v, f, e);
    return p;
}
void begin_pass(id<MTLTexture> to, MTLLoadAction load)
{
    MTLRenderPassDescriptor *d = [MTLRenderPassDescriptor new];
    d.colorAttachments[0].texture = to;
    d.colorAttachments[0].loadAction = load;
    d.colorAttachments[0].storeAction = MTLStoreActionStore;
    d.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
    s_enc = [s_cmd renderCommandEncoderWithDescriptor:d];
}
void end_pass() { [s_enc endEncoding]; s_enc = nil; }
MTLScissorRect cut(int x, int y, int w, int h)   /* Metal takes no scissor outside the target */
{
    const int x0 = std::clamp(x, 0, s_w), y0 = std::clamp(y, 0, s_h);
    const int x1 = std::clamp(x + w, x0, s_w), y1 = std::clamp(y + h, y0, s_h);
    return {(NSUInteger)x0, (NSUInteger)y0, (NSUInteger)(x1 - x0), (NSUInteger)(y1 - y0)};
}
/* Room for n bytes in this frame's buffers. */
id<MTLBuffer> room(NSUInteger n, NSUInteger *at)
{
    NSMutableArray<id<MTLBuffer>> *a = s_chunks[s_frame];
    s_used = (s_used + 15) & ~(NSUInteger)15;
    if (s_chunk < a.count && s_used + n > a[s_chunk].length)
        s_chunk++, s_used = 0;
    while (s_chunk < a.count && a[s_chunk].length < n)
        s_chunk++;
    if (s_chunk >= a.count)
        [a addObject:[s_dev newBufferWithLength:std::max(n, kChunk) options:MTLResourceStorageModeShared]], s_used = 0;
    *at = s_used;
    s_used += n;
    return a[s_chunk];
}
} // namespace

void wait_idle() { std::lock_guard<std::mutex> g(s_gpu); }

bool init()
{
    CAMetalLayer *layer = phone_ui_layer();
    s_dev = layer.device;
    if (!s_dev)
        return false;
    s_queue = [s_dev newCommandQueue];
    NSError *e = nil;
    id<MTLLibrary> lib = [s_dev newLibraryWithSource:kShaders options:nil error:&e];
    if (!lib) {
        NSLog(@"jelly5: shaders: %@", e);
        return false;
    }
    s_ui = pipeline(lib, @"ui_v", @"ui_f", true);
    s_blur = pipeline(lib, @"quad_v", @"blur_f", false);
    s_glass = pipeline(lib, @"quad_v", @"glass_f", true);
    s_copy = pipeline(lib, @"quad_v", @"copy_f", false);
    s_slots = dispatch_semaphore_create(kFrames);
    for (auto &c : s_chunks)
        c = [NSMutableArray new];
    return s_ui && s_blur && s_glass && s_copy;
}

Tex *tex_create(const uint32_t *px, int w, int h, int stride)
{
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384)
        return nullptr;
    @autoreleasepool {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                     width:(NSUInteger)w
                                                                                    height:(NSUInteger)h
                                                                                 mipmapped:NO];
        d.usage = MTLTextureUsageShaderRead;
        id<MTLTexture> t = [s_dev newTextureWithDescriptor:d];
        if (!t)
            return nullptr;
        [t replaceRegion:MTLRegionMake2D(0, 0, (NSUInteger)w, (NSUInteger)h) mipmapLevel:0 withBytes:px bytesPerRow:(NSUInteger)stride * 4];
        return new Tex{t};
    }
}
void tex_free(Tex *t) { delete t; }   /* a frame still drawing keeps its own hold on it */

bool frame_begin(int w, int h)
{
    s_gpu.lock();
    if (!port_is_active() || w <= 0 || h <= 0) {
        s_gpu.unlock();
        return false;
    }
    @autoreleasepool {
        CAMetalLayer *layer = phone_ui_layer();
        if (w != s_w || h != s_h) {
            MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                         width:(NSUInteger)w
                                                                                        height:(NSUInteger)h
                                                                                     mipmapped:NO];
            d.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
            d.storageMode = MTLStorageModePrivate;
            for (auto &p : s_pic)
                p = [s_dev newTextureWithDescriptor:d];
            layer.drawableSize = CGSizeMake(w, h);
            s_w = w, s_h = h;
        }
        s_drawable = [layer nextDrawable];
        if (!s_drawable) {
            s_gpu.unlock();
            return false;
        }
        dispatch_semaphore_wait(s_slots, DISPATCH_TIME_FOREVER);
        s_frame = (s_frame + 1) % kFrames;
        s_chunk = 0, s_used = 0;
        s_cmd = [s_queue commandBuffer];
        s_sc = {0, 0, (NSUInteger)w, (NSUInteger)h};
        begin_pass(s_pic[0], MTLLoadActionClear);
    }
    return true;
}

void frame_end()
{
    @autoreleasepool {
        end_pass();
        begin_pass(s_drawable.texture, MTLLoadActionDontCare);
        [s_enc setRenderPipelineState:s_copy];
        [s_enc setFragmentTexture:s_pic[0] atIndex:0];
        [s_enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        end_pass();
        [s_cmd presentDrawable:s_drawable];
        dispatch_semaphore_t slots = s_slots;
        [s_cmd addCompletedHandler:^(id<MTLCommandBuffer>) { dispatch_semaphore_signal(slots); }];
        [s_cmd commit];
        [s_cmd waitUntilScheduled];
        s_cmd = nil, s_drawable = nil;
    }
    s_gpu.unlock();
}

void scissor(int x, int y, int w, int h) { s_sc = cut(x, y, w, h); }

void draw(const Vertex *v, int nv, const uint16_t *idx, int ni, const Tex *t, const float *clip, float radius)
{
    if (!s_enc || !t || nv <= 0 || ni <= 0 || !s_sc.width || !s_sc.height)
        return;
    NSUInteger va, ia;
    id<MTLBuffer> vb = room((NSUInteger)nv * sizeof *v, &va);
    std::memcpy((char *)vb.contents + va, v, (size_t)nv * sizeof *v);
    id<MTLBuffer> ib = room((NSUInteger)ni * 2, &ia);
    std::memcpy((char *)ib.contents + ia, idx, (size_t)ni * 2);
    const Uniform u = {{clip[0], clip[1], clip[2], clip[3]}, {(float)s_w, (float)s_h}, radius, 0};
    [s_enc setRenderPipelineState:s_ui];
    [s_enc setScissorRect:s_sc];
    [s_enc setVertexBuffer:vb offset:va atIndex:0];
    [s_enc setVertexBytes:&u length:sizeof u atIndex:1];
    [s_enc setFragmentBytes:&u length:sizeof u atIndex:1];
    [s_enc setFragmentTexture:t->t atIndex:0];
    [s_enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle
                      indexCount:(NSUInteger)ni
                       indexType:MTLIndexTypeUInt16
                     indexBuffer:ib
               indexBufferOffset:ia];
}

bool glass(int x0, int y0, int x1, int y1, float sigma, int sx, int sy, int sw, int sh, const Glass &g)
{
    if (!s_enc)
        return false;
    const MTLScissorRect pane = cut(sx, sy, sw, sh);
    if (!pane.width || !pane.height)
        return true;
    @autoreleasepool {
        end_pass();
        const float s = std::max(sigma, 0.5f);
        const int reach = (int)std::ceil(3 * s + 2);
        auto blur = [&](int from, int to, MTLScissorRect r, float dx, float dy) {
            if (!r.width || !r.height)
                return;
            const float b[4] = {dx, dy, s, 0};
            begin_pass(s_pic[to], MTLLoadActionDontCare);
            [s_enc setRenderPipelineState:s_blur];
            [s_enc setScissorRect:r];
            [s_enc setFragmentBytes:b length:sizeof b atIndex:0];
            [s_enc setFragmentTexture:s_pic[from] atIndex:0];
            [s_enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
            end_pass();
        };
        blur(0, 1, cut(x0, y0 - reach, x1 - x0, y1 - y0 + 2 * reach), 1.f / s_w, 0);
        blur(1, 2, cut(x0, y0, x1 - x0, y1 - y0), 0, 1.f / s_h);
        begin_pass(s_pic[0], MTLLoadActionLoad);
        [s_enc setRenderPipelineState:s_glass];
        [s_enc setScissorRect:pane];
        [s_enc setFragmentBytes:g.rect length:sizeof g atIndex:0];
        [s_enc setFragmentTexture:s_pic[2] atIndex:0];
        [s_enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    }
    return true;
}
} // namespace dev
