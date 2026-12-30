/* Jelly5 for iPhone. SPDX-License-Identifier: GPL-3.0-or-later
 * The phone's own picture decoder (JPEG, PNG, WebP, HEIC, AVIF, GIF), upright and
 * no larger than asked for. */
#include "image.h"
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>
#import <CoreGraphics/CoreGraphics.h>

int port_image_decode(const uint8_t *d, size_t n, int max_w, int max_h, ui_image *out)
{
    int rc = -1;
    @autoreleasepool {
        CFDataRef data = CFDataCreateWithBytesNoCopy(NULL, d, (CFIndex)n, kCFAllocatorNull);
        CGImageSourceRef src = data ? CGImageSourceCreateWithData(data, NULL) : NULL;
        NSDictionary *p = src ? CFBridgingRelease(CGImageSourceCopyPropertiesAtIndex(src, 0, NULL)) : nil;
        double w = [p[(id)kCGImagePropertyPixelWidth] doubleValue], h = [p[(id)kCGImagePropertyPixelHeight] doubleValue];
        if ([p[(id)kCGImagePropertyOrientation] intValue] >= 5) {
            const double t = w;
            w = h, h = t;
        }
        if (w >= 1 && h >= 1 && w * h <= 40e6 && max_w > 0 && max_h > 0) {
            const double s = MIN(1.0, MIN(max_w / w, max_h / h));
            NSDictionary *o = @{(id)kCGImageSourceCreateThumbnailFromImageAlways : @YES,
                                (id)kCGImageSourceCreateThumbnailWithTransform : @YES,
                                (id)kCGImageSourceShouldCacheImmediately : @YES,
                                (id)kCGImageSourceThumbnailMaxPixelSize : @(MAX(1, ceil(MAX(w, h) * s)))};
            CGImageRef img = CGImageSourceCreateThumbnailAtIndex(src, 0, (__bridge CFDictionaryRef)o);
            const int iw = MAX(1, (int)lround(w * s)), ih = MAX(1, (int)lround(h * s));
            if (img && ui_image_alloc(out, iw, ih) == 0) {
                memset(out->px, 0, (size_t)iw * ih * 4);
                CGColorSpaceRef rgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
                CGContextRef c = CGBitmapContextCreate(out->px, iw, ih, 8, (size_t)iw * 4, rgb,
                                                       (uint32_t)kCGImageAlphaPremultipliedLast | (uint32_t)kCGBitmapByteOrder32Big);
                if (c) {
                    CGContextSetInterpolationQuality(c, kCGInterpolationHigh);
                    CGContextDrawImage(c, CGRectMake(0, 0, iw, ih), img);
                    CGContextRelease(c);
                    rc = 0;
                } else {
                    ui_image_free(out);
                }
                CGColorSpaceRelease(rgb);
            }
            if (img)
                CGImageRelease(img);
        }
        if (src)
            CFRelease(src);
        if (data)
            CFRelease(data);
    }
    return rc;
}
