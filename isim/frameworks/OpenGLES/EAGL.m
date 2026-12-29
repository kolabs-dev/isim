#import <OpenGLES/EAGL.h>
#import <OpenGLES/ES3/gl.h>
#import <QuartzCore/CAEAGLLayer.h>
#include <pthread.h>
#include <math.h>

extern void *isim_gles_create(int version, void *share);
extern int isim_gles_current(void *context);
extern void isim_gles_destroy(void *context);

NSString *const kEAGLDrawablePropertyRetainedBacking = @"EAGLDrawablePropertyRetainedBacking";
NSString *const kEAGLDrawablePropertyColorFormat = @"EAGLDrawablePropertyColorFormat";
NSString *const kEAGLColorFormatRGBA8 = @"RGBA8";
NSString *const kEAGLColorFormatRGB565 = @"RGB565";
NSString *const kEAGLColorFormatSRGBA8 = @"SRGBA8";

@implementation CAEAGLLayer
@end

@implementation EAGLSharegroup {
@public
    void *_root;
}
- (void)dealloc { isim_gles_destroy(_root); }
@end

static pthread_key_t current;
static void releaseContext(void *p) { CFRelease(p); }
static void makeKey(void) { pthread_key_create(&current, releaseContext); }

@implementation EAGLContext {
    void *_context;
    __weak CAEAGLLayer *_layer;
}
- (instancetype)initWithAPI:(EAGLRenderingAPI)api { return [self initWithAPI:api sharegroup:nil]; }
- (instancetype)initWithAPI:(EAGLRenderingAPI)api sharegroup:(EAGLSharegroup *)group {
    if (!(self = [super init])) return nil;
    _API = api;
    _sharegroup = group ?: [EAGLSharegroup new];
    if (!group) _sharegroup->_root = isim_gles_create(api, NULL);
    if (!_sharegroup->_root) return nil;
    _context = isim_gles_create(api, _sharegroup->_root);
    return _context ? self : nil;
}
- (void)dealloc { isim_gles_destroy(_context); }
+ (EAGLContext *)currentContext {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, makeKey);
    return (__bridge EAGLContext *)pthread_getspecific(current);
}
+ (BOOL)setCurrentContext:(EAGLContext *)context {
    EAGLContext *old = self.currentContext;
    if (old == context) return YES;
    if (!isim_gles_current(context ? context->_context : NULL)) return NO;
    pthread_setspecific(current, (__bridge_retained void *)context);
    if (old) CFRelease((__bridge CFTypeRef)old);
    return YES;
}
- (BOOL)renderbufferStorage:(NSUInteger)target fromDrawable:(id<EAGLDrawable>)drawable {
    if ([EAGLContext currentContext] != self || target != GL_RENDERBUFFER) return NO;
    CAEAGLLayer *layer = (CAEAGLLayer *)drawable;
    NSString *color = layer.drawableProperties[kEAGLDrawablePropertyColorFormat];
    GLenum format = [color isEqual:kEAGLColorFormatRGB565] ? GL_RGB565 : [color isEqual:kEAGLColorFormatSRGBA8] ? GL_SRGB8_ALPHA8 : GL_RGBA8;
    glRenderbufferStorage(target, format, lround(layer.bounds.size.width * layer.contentsScale),
                          lround(layer.bounds.size.height * layer.contentsScale));
    _layer = layer;
    return glGetError() == GL_NO_ERROR;
}
- (BOOL)presentRenderbuffer:(NSUInteger)target {
    CAEAGLLayer *layer = _layer;
    if (!layer || target != GL_RENDERBUFFER || [EAGLContext currentContext] != self) return NO;
    GLint w = 0, h = 0, buffer, previous;
    GLenum binding = _API == kEAGLRenderingAPIOpenGLES3 ? GL_READ_FRAMEBUFFER : GL_FRAMEBUFFER;
    glGetRenderbufferParameteriv(target, GL_RENDERBUFFER_WIDTH, &w);
    glGetRenderbufferParameteriv(target, GL_RENDERBUFFER_HEIGHT, &h);
    if (w <= 0 || h <= 0) return NO;
    glGetIntegerv(GL_RENDERBUFFER_BINDING, &buffer);
    glGetIntegerv(binding == GL_READ_FRAMEBUFFER ? GL_READ_FRAMEBUFFER_BINDING : GL_FRAMEBUFFER_BINDING, &previous);
    GLuint framebuffer;
    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(binding, framebuffer);
    glFramebufferRenderbuffer(binding, GL_COLOR_ATTACHMENT0, target, buffer);
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(NULL, w, h, 8, w * 4, space, kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
    CGColorSpaceRelease(space);
    if (ctx) {
        unsigned char *pixels = CGBitmapContextGetData(ctx);
        // Presentation must not inherit the app's buffer offsets, stride or pixel pack buffer.
        const GLenum names[] = { GL_PACK_ALIGNMENT, GL_PACK_ROW_LENGTH, GL_PACK_SKIP_ROWS, GL_PACK_SKIP_PIXELS };
        GLint saved[4], pbo = 0;
        int count = _API == kEAGLRenderingAPIOpenGLES3 ? 4 : 1;
        if (count == 4) {
            glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pbo);
            glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        }
        for (int i = 0; i < count; ++i) {
            glGetIntegerv(names[i], &saved[i]);
            glPixelStorei(names[i], i ? 0 : 4);
        }
        glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        for (int i = 0; i < count; ++i) glPixelStorei(names[i], saved[i]);
        if (pbo) glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo);
        for (int y = 0; y < h / 2; y++) {
            unsigned char *a = pixels + y * w * 4, *b = pixels + (h - y - 1) * w * 4;
            for (int x = 0; x < w * 4; x++) { unsigned char v = a[x]; a[x] = b[x]; b[x] = v; }
        }
        CGImageRef image = CGBitmapContextCreateImage(ctx);
        layer.contents = (__bridge id)image;
        CGImageRelease(image);
        CGContextRelease(ctx);
    }
    glBindFramebuffer(binding, previous);
    glDeleteFramebuffers(1, &framebuffer);
    return ctx && glGetError() == GL_NO_ERROR;
}
@end
