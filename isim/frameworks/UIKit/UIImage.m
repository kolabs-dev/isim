/* UIImage (host-decoded bitmaps/SVG + SF Symbol substitutes), UIImageView, asset catalogs
 * (isim-assets.plist written by `isim build`), and UIColor colorNamed:. */
#import "UIKitPrivate.h"
#include <math.h>
#include <isim_host_cg.h>
#include <objc/runtime.h>
@interface UIImageSymbolConfiguration (IsimClone)
- (instancetype)_isim_clone;
@end
@interface UIImageAsset (IsimCatalog)
+ (instancetype)_isim_assetNamed:(NSString *)name bundle:(NSBundle *)bundle variants:(NSArray *)variants;
@end

/* ---------------- asset catalog index ---------------- */
static NSDictionary *asset_index(NSBundle *bundle) {
    static NSMutableDictionary *cache;
    if (!cache) cache = [NSMutableDictionary dictionary];
    NSString *path = [bundle.bundlePath stringByAppendingPathComponent:@"isim-assets.plist"];
    id v = cache[path];
    if (!v) { v = [NSDictionary dictionaryWithContentsOfFile:path] ?: (id)[NSNull null]; cache[path] = v; }
    return v == [NSNull null] ? nil : v;
}

/* ---------------- host image handle (shared between derived images) ---------------- */
@interface __IsimImageData : NSObject
@property (nonatomic) int handle;
@property (nonatomic, strong) id owner;            /* set when the handle belongs to someone else (a CGImage) */
@end
@implementation __IsimImageData
- (void)dealloc { if (_handle && !_owner) isim_image_free(_handle); }
@end

/* ---------------- symbol configuration ---------------- */
static char k_config_traits;
@implementation UIImageConfiguration
- (id)copyWithZone:(NSZone *)z { return self; }
- (UITraitCollection *)traitCollection { return objc_getAssociatedObject(self, &k_config_traits); }
+ (instancetype)configurationWithTraitCollection:(UITraitCollection *)t { return [[self new] configurationWithTraitCollection:t]; }
- (instancetype)configurationWithTraitCollection:(UITraitCollection *)t {
    UIImageConfiguration *c = [self isKindOfClass:[UIImageSymbolConfiguration class]] ? [(UIImageSymbolConfiguration *)self _isim_clone] : [[self class] new];
    objc_setAssociatedObject(c, &k_config_traits, t, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    return c;
}
@end

/* ---------------- appearance variants: asset catalog keys ("any", "light", "dark", "+-high") ---------------- */
/* how well a variant's appearance key suits the traits (lower is better; >= 1000: unusable) */
static int appearance_score(NSString *key, UITraitCollection *t) {
    BOOL dark = (t.userInterfaceStyle == UIUserInterfaceStyleUnspecified ? isim_ui_style() : t.userInterfaceStyle) == UIUserInterfaceStyleDark;
    BOOL hc = t.accessibilityContrast == UIAccessibilityContrastUnspecified ? UIAccessibilityIsDarkerSystemColorsEnabled() : t.accessibilityContrast == UIAccessibilityContrastHigh;
    BOOL keyHigh = [key hasSuffix:@"-high"];
    NSString *lum = keyHigh ? [key substringToIndex:key.length - 5] : key;
    int s = 0;
    if ([lum isEqualToString:@"dark"]) s += dark ? 0 : 1000;
    else if ([lum isEqualToString:@"light"]) s += dark ? 1000 : 0;
    else if ([lum isEqualToString:@"any"]) s += dark ? 10 : 1;
    else return 5000;                                   /* tinted and other appearances: not for drawing */
    if (keyHigh) s += hc ? 0 : 1000; else s += hc ? 5 : 0;
    return s;
}

/* rendering modes */
enum { SYM_MODE_UNSPECIFIED, SYM_MODE_MONOCHROME, SYM_MODE_HIERARCHICAL, SYM_MODE_PALETTE, SYM_MODE_MULTICOLOR };
@implementation UIImageSymbolConfiguration { CGFloat _pointSize; UIImageSymbolWeight _weight; UIImageSymbolScale _scale; int _symMode; NSArray<UIColor *> *_symColors; }
+ (UIImageSymbolConfiguration *)unspecifiedConfiguration { return [self new]; }
+ (instancetype)configurationWithPointSize:(CGFloat)p weight:(UIImageSymbolWeight)w scale:(UIImageSymbolScale)s {
    UIImageSymbolConfiguration *c = [self new]; c->_pointSize = p; c->_weight = w; c->_scale = s; return c;
}
+ (instancetype)configurationWithPointSize:(CGFloat)p { return [self configurationWithPointSize:p weight:UIImageSymbolWeightUnspecified scale:UIImageSymbolScaleUnspecified]; }
+ (instancetype)configurationWithPointSize:(CGFloat)p weight:(UIImageSymbolWeight)w { return [self configurationWithPointSize:p weight:w scale:UIImageSymbolScaleUnspecified]; }
+ (instancetype)configurationWithScale:(UIImageSymbolScale)s { return [self configurationWithPointSize:0 weight:UIImageSymbolWeightUnspecified scale:s]; }
+ (instancetype)configurationWithWeight:(UIImageSymbolWeight)w { return [self configurationWithPointSize:0 weight:w scale:UIImageSymbolScaleUnspecified]; }
+ (instancetype)configurationWithTextStyle:(UIFontTextStyle)style { return [self configurationWithFont:[UIFont preferredFontForTextStyle:style]]; }
+ (instancetype)configurationWithTextStyle:(UIFontTextStyle)style scale:(UIImageSymbolScale)scale {
    UIImageSymbolConfiguration *c = [self configurationWithTextStyle:style]; c->_scale = scale; return c;
}
+ (instancetype)configurationWithFont:(UIFont *)font scale:(UIImageSymbolScale)scale {
    UIImageSymbolConfiguration *c = [self configurationWithFont:font]; c->_scale = scale; return c;
}
/* the font's weight carries over (Image(systemName:).fontWeight(.bold), .font(.system(size:weight:))) */
+ (instancetype)configurationWithFont:(UIFont *)font {
    CGFloat fw = font._isim_weight;
    UIImageSymbolWeight w = fw <= -0.7 ? UIImageSymbolWeightUltraLight : fw <= -0.5 ? UIImageSymbolWeightThin : fw <= -0.2 ? UIImageSymbolWeightLight
        : fw < 0.1 ? UIImageSymbolWeightUnspecified : fw < 0.27 ? UIImageSymbolWeightMedium : fw < 0.35 ? UIImageSymbolWeightSemibold
        : fw < 0.5 ? UIImageSymbolWeightBold : fw < 0.6 ? UIImageSymbolWeightHeavy : UIImageSymbolWeightBlack;
    return [self configurationWithPointSize:font.pointSize weight:w];
}
+ (instancetype)_isimMode:(int)mode colors:(NSArray<UIColor *> *)colors { UIImageSymbolConfiguration *c = [self new]; c->_symMode = mode; c->_symColors = [colors copy]; return c; }
+ (instancetype)configurationWithHierarchicalColor:(UIColor *)color { return [self _isimMode:SYM_MODE_HIERARCHICAL colors:color ? @[color] : @[]]; }
+ (instancetype)configurationWithPaletteColors:(NSArray<UIColor *> *)colors { return [self _isimMode:SYM_MODE_PALETTE colors:colors ?: @[]]; }
+ (instancetype)configurationPreferringMulticolor { return [self _isimMode:SYM_MODE_MULTICOLOR colors:nil]; }
+ (instancetype)configurationPreferringMonochrome { return [self _isimMode:SYM_MODE_MONOCHROME colors:nil]; }
- (instancetype)_isim_clone {
    UIImageSymbolConfiguration *c = [UIImageSymbolConfiguration new];
    c->_pointSize = _pointSize; c->_weight = _weight; c->_scale = _scale; c->_symMode = _symMode; c->_symColors = _symColors;
    return c;
}
/* the other configuration's values win where it has them (size, weight, scale, rendering mode and colours) */
- (instancetype)configurationByApplyingConfiguration:(UIImageSymbolConfiguration *)o {
    if (!o) return self;
    UIImageSymbolConfiguration *c = [UIImageSymbolConfiguration configurationWithPointSize:o->_pointSize ?: _pointSize weight:o->_weight ?: _weight scale:o->_scale ?: _scale];
    c->_symMode = o->_symMode ?: _symMode; c->_symColors = o->_symMode ? o->_symColors : _symColors;
    return c;
}
- (int)_isim_renderingMode { return _symMode; }
- (NSArray<UIColor *> *)_isim_renderingColors { return _symColors; }
- (CGFloat)_isim_pointSize { return _pointSize; }
- (UIImageSymbolWeight)_isim_weight { return _weight; }
+ (instancetype)configurationWithColorRenderingMode:(UIImageSymbolColorRenderingMode)m {
    UIImageSymbolConfiguration *c = [self new]; objc_setAssociatedObject(c, @selector(configurationWithColorRenderingMode:), @(m), OBJC_ASSOCIATION_RETAIN_NONATOMIC); return c;
}
+ (instancetype)configurationWithVariableValueMode:(UIImageSymbolVariableValueMode)m {
    UIImageSymbolConfiguration *c = [self new]; objc_setAssociatedObject(c, @selector(configurationWithVariableValueMode:), @(m), OBJC_ASSOCIATION_RETAIN_NONATOMIC); return c;
}
/* without one of its values (a text style's point size goes with the text style: isim keeps the point size it made) */
- (instancetype)configurationWithoutTextStyle { return [self _isim_clone]; }
- (instancetype)configurationWithoutScale { UIImageSymbolConfiguration *c = [self _isim_clone]; c->_scale = UIImageSymbolScaleUnspecified; return c; }
- (instancetype)configurationWithoutWeight { UIImageSymbolConfiguration *c = [self _isim_clone]; c->_weight = UIImageSymbolWeightUnspecified; return c; }
- (instancetype)configurationWithoutPointSizeAndWeight {
    UIImageSymbolConfiguration *c = [self _isim_clone]; c->_pointSize = 0; c->_weight = UIImageSymbolWeightUnspecified; return c;
}
- (BOOL)isEqualToConfiguration:(UIImageSymbolConfiguration *)o {
    if (o == self) return YES;
    if (![o isKindOfClass:[UIImageSymbolConfiguration class]]) return NO;
    return o->_pointSize == _pointSize && o->_weight == _weight && o->_scale == _scale && o->_symMode == _symMode
        && (o->_symColors == _symColors || [o->_symColors isEqualToArray:_symColors]);
}
- (UIImageSymbolScale)_isim_scale { return _scale; }
@end

/* ---------------- UIImage ---------------- */
@implementation UIImage {
    BOOL _flipsRTL;                     /* imageFlippedForRightToLeftLayoutDirection */
    __IsimImageData *_data;
    CGSize _size; CGFloat _scale;
    UIImageRenderingMode _mode;
    BOOL _symbol;
    double _unitW, _unitH;              /* symbols: size per 1pt */
    double _baseline;                   /* symbols: above the bottom, NAN if unknown (zero is a valid offset) */
    UIImageSymbolConfiguration *_config;
    UIColor *_tint;
    NSString *_name;
    CGRect _crop;                       /* pixel rectangle of the host image; CGRectNull = all */
    UIImageOrientation _orient;         /* how the stored pixels are shown (Left/Right swap the size) */
    UIEdgeInsets _caps; UIImageResizingMode _rmode; BOOL _resizable;
    NSArray<UIImage *> *_frames; NSTimeInterval _duration;      /* animated images */
    UIImageAsset *_asset;               /* appearance variants (asset catalog light/dark/high contrast, registered images) */
}
/* NSItemProviderReading / Writing: PNG, JPEG and HEIC data read; PNG written (like iOS, which also offers JPEG) */
+ (NSArray<NSString *> *)readableTypeIdentifiersForItemProvider { return @[@"public.png", @"public.jpeg", @"public.heic", @"public.image"]; }
+ (NSArray<NSString *> *)writableTypeIdentifiersForItemProvider { return @[@"public.png", @"public.jpeg"]; }
- (CGSize)preferredPresentationSizeForItemProvider { return self.size; }
+ (instancetype)objectWithItemProviderData:(NSData *)data typeIdentifier:(NSString *)t error:(NSError **)e {
    UIImage *img = [[self alloc] initWithData:data];
    if (!img && e) *e = [NSError errorWithDomain:NSItemProviderErrorDomain code:NSItemProviderUnavailableCoercionError userInfo:nil];
    return img;
}
- (NSProgress *)loadDataWithTypeIdentifier:(NSString *)t forItemProviderCompletionHandler:(void (^)(NSData *, NSError *))done {
    NSData *d = [t isEqualToString:@"public.jpeg"] ? UIImageJPEGRepresentation(self, 0.9) : UIImagePNGRepresentation(self);
    done(d, d ? nil : [NSError errorWithDomain:NSItemProviderErrorDomain code:NSItemProviderItemUnavailableError userInfo:nil]);
    return nil;
}
/* NSSecureCoding: the image as PNG data and its scale (symbol and template details are not kept) */
+ (BOOL)supportsSecureCoding { return YES; }
- (void)encodeWithCoder:(NSCoder *)c {
    NSData *png = UIImagePNGRepresentation(self);
    if (png) [c encodeObject:png forKey:@"UIImagePNG"];
    [c encodeDouble:self.scale forKey:@"UIImageScale"];
}
- (instancetype)initWithCoder:(NSCoder *)c {
    NSData *png = [c decodeObjectOfClass:[NSData class] forKey:@"UIImagePNG"];
    double scale = [c decodeDoubleForKey:@"UIImageScale"];
    return png ? [UIImage imageWithData:png scale:scale > 0 ? scale : 1] : nil;
}
- (id)copyWithZone:(NSZone *)z { return self; }          /* images are immutable */

- (UIImage *)_copy {
    UIImage *i = [UIImage new];
    i->_data = _data; i->_size = _size; i->_scale = _scale; i->_mode = _mode; i->_symbol = _symbol;
    i->_unitW = _unitW; i->_unitH = _unitH; i->_baseline = _baseline; i->_config = _config; i->_tint = _tint; i->_name = _name; i->_crop = _crop;
    i->_flipsRTL = _flipsRTL;
    i->_orient = _orient; i->_caps = _caps; i->_rmode = _rmode; i->_resizable = _resizable; i->_frames = _frames; i->_duration = _duration;
    i->_asset = _asset;
    extern void isim_ui_image_copy_extras(UIImage *from, UIImage *to);       /* UIImageExtras.m */
    isim_ui_image_copy_extras(self, i);
    return i;
}
- (UIImageAsset *)imageAsset { return _asset; }
- (void)_isim_setAsset:(UIImageAsset *)a { _asset = a; }
/* Keep rendering, resizing and RTL options when changing appearance variants. */
- (UIImage *)_isim_resolvedForTraits:(UITraitCollection *)t {
    if (!_asset) return self;
    UIImage *v = [_asset imageWithTraitCollection:t];
    if (!v || v == self || v->_data == _data) return self;
    if (v->_mode == _mode && v->_tint == _tint && !_resizable)
        return _flipsRTL && !v->_flipsRTL ? [v imageFlippedForRightToLeftLayoutDirection] : v;
    UIImage *c = [v _copy]; c->_mode = _mode; c->_tint = _tint; c->_caps = _caps; c->_rmode = _rmode; c->_resizable = _resizable;
    if (_flipsRTL) c->_flipsRTL = YES;
    return c;
}

static UIImage *image_from_handle(int h, double w, double hgt, CGFloat scale) {
    if (!h) return nil;
    UIImage *i = [UIImage new];
    i->_data = [__IsimImageData new]; i->_data.handle = h;
    i->_scale = scale; i->_size = CGSizeMake(w / scale, hgt / scale); i->_crop = CGRectNull;
    return i;
}
- (instancetype)init { if ((self = [super init])) _crop = CGRectNull; return self; }
+ (UIImage *)_isim_imageWithHandle:(int)h scale:(CGFloat)scale { double w, hh; isim_image_pixel_size(h, &w, &hh); return image_from_handle(h, w, hh, scale > 0 ? scale : 1); }
- (instancetype)initWithContentsOfFile:(NSString *)p { return [UIImage imageWithContentsOfFile:p]; }
+ (UIImage *)imageWithData:(NSData *)d { return [self imageWithData:d scale:1]; }
+ (UIImage *)imageWithData:(NSData *)d scale:(CGFloat)s {
    if (!d.length) return nil;
    double w, h; int hd = isim_image_load_data(d.bytes, d.length, &w, &h);
    return image_from_handle(hd, w, h, s > 0 ? s : 1);
}
- (instancetype)initWithData:(NSData *)d { return [UIImage imageWithData:d scale:1]; }
- (instancetype)initWithData:(NSData *)d scale:(CGFloat)s { return [UIImage imageWithData:d scale:s]; }

/* ---- CGImage ---- */
+ (UIImage *)imageWithCGImage:(CGImageRef)cg { return [[self alloc] initWithCGImage:cg scale:1 orientation:UIImageOrientationUp]; }
+ (UIImage *)imageWithCGImage:(CGImageRef)cg scale:(CGFloat)scale orientation:(UIImageOrientation)o { return [[self alloc] initWithCGImage:cg scale:scale orientation:o]; }
- (instancetype)initWithCGImage:(CGImageRef)cg { return [self initWithCGImage:cg scale:1 orientation:UIImageOrientationUp]; }
- (instancetype)initWithCGImage:(CGImageRef)cg scale:(CGFloat)scale orientation:(UIImageOrientation)o {
    CGRect r; int h = isim_cg_image_handle(cg, &r);
    if (!h || !(self = [super init])) return nil;
    _data = [__IsimImageData new]; _data.handle = h; _data.owner = (__bridge id)cg;
    _scale = scale > 0 ? scale : 1; _crop = r;
    _size = CGSizeMake(r.size.width / _scale, r.size.height / _scale);
    _orient = o;
    if (o == UIImageOrientationLeft || o == UIImageOrientationRight || o == UIImageOrientationLeftMirrored || o == UIImageOrientationRightMirrored)
        _size = CGSizeMake(_size.height, _size.width);
    return self;
}
- (CGImageRef)CGImage {
    if (_symbol || !_data.handle) return NULL;
    CGRect r = _crop;
    if (CGRectIsNull(r)) { double w, h; isim_image_pixel_size(_data.handle, &w, &h); r = CGRectMake(0, 0, w, h); }
    CGImageRef cg = isim_cg_image_create(_data.handle, r, (__bridge void *)(_data.owner ?: _data));
    return (CGImageRef)CFAutorelease(cg);
}
- (UIImageOrientation)imageOrientation { return _orient; }
- (UIImage *)imageWithHorizontallyFlippedOrientation {
    static const UIImageOrientation flip[] = { UIImageOrientationUpMirrored, UIImageOrientationDownMirrored, UIImageOrientationLeftMirrored, UIImageOrientationRightMirrored,
                                              UIImageOrientationUp, UIImageOrientationDown, UIImageOrientationLeft, UIImageOrientationRight };
    UIImage *i = [self _copy]; i->_orient = flip[_orient & 7]; return i;
}
/* drawn mirrored where the layout is right to left */
- (UIImage *)imageFlippedForRightToLeftLayoutDirection { UIImage *i = [self _copy]; i->_flipsRTL = YES; return i; }
- (BOOL)flipsForRightToLeftLayoutDirection { return _flipsRTL; }
- (UIImage *)resizableImageWithCapInsets:(UIEdgeInsets)c { return [self resizableImageWithCapInsets:c resizingMode:UIImageResizingModeTile]; }
- (UIImage *)resizableImageWithCapInsets:(UIEdgeInsets)c resizingMode:(UIImageResizingMode)m { UIImage *i = [self _copy]; i->_caps = c; i->_rmode = m; i->_resizable = YES; return i; }
- (UIImage *)stretchableImageWithLeftCapWidth:(NSInteger)l topCapHeight:(NSInteger)t {
    UIEdgeInsets c = UIEdgeInsetsMake(t, l, t ? _size.height - t - 1 : 0, l ? _size.width - l - 1 : 0);
    return [self resizableImageWithCapInsets:c resizingMode:UIImageResizingModeStretch];
}
- (UIEdgeInsets)capInsets { return _caps; }
/* the caps as stretchableImageWithLeftCapWidth:topCapHeight: set them (0 when the image is not stretchable) */
- (NSInteger)leftCapWidth { return _resizable && _rmode == UIImageResizingModeStretch ? (NSInteger)_caps.left : 0; }
- (NSInteger)topCapHeight { return _resizable && _rmode == UIImageResizingModeStretch ? (NSInteger)_caps.top : 0; }
- (UITraitCollection *)traitCollection { return self.symbolConfiguration.traitCollection ?: [UITraitCollection new]; }
+ (UIImage *)imageNamed:(NSString *)name inBundle:(NSBundle *)bundle compatibleWithTraitCollection:(UITraitCollection *)traits {
    return [self imageNamed:name inBundle:bundle withConfiguration:traits ? [UIImageConfiguration configurationWithTraitCollection:traits] : nil];
}
+ (UIImage *)systemImageNamed:(NSString *)name compatibleWithTraitCollection:(UITraitCollection *)traits {
    return [self systemImageNamed:name withConfiguration:traits ? [UIImageConfiguration configurationWithTraitCollection:traits] : nil];
}
- (UIImageResizingMode)resizingMode { return _rmode; }
+ (UIImage *)animatedImageWithImages:(NSArray<UIImage *> *)images duration:(NSTimeInterval)d {
    if (!images.count) return nil;
    UIImage *i = [images.firstObject _copy];
    i->_frames = [images copy]; i->_duration = d > 0 ? d : images.count / 30.0;
    return i;
}
+ (UIImage *)animatedImageNamed:(NSString *)name duration:(NSTimeInterval)d {
    NSMutableArray *a = [NSMutableArray array];
    for (int k = 0; k < 1024; k++) {
        UIImage *f = [UIImage imageNamed:[NSString stringWithFormat:@"%@%d", name, k]];
        if (!f) { if (k == 0) continue; break; }
        [a addObject:f];
    }
    return [self animatedImageWithImages:a duration:d];
}
- (NSArray<UIImage *> *)images { return _frames; }
- (NSTimeInterval)duration { return _duration; }

static CGFloat scale_from_name(NSString *path) {
    NSString *base = path.lastPathComponent.stringByDeletingPathExtension;
    if ([base hasSuffix:@"@3x"]) return 3;
    if ([base hasSuffix:@"@2x"]) return 2;
    return 1;
}

+ (UIImage *)imageWithContentsOfFile:(NSString *)path {
    double w, h;
    int hd = isim_image_load(path.UTF8String, &w, &h);
    UIImage *i = image_from_handle(hd, w, h, scale_from_name(path));
    if ([path.pathExtension.lowercaseString isEqualToString:@"svg"]) i->_scale = 1, i->_size = CGSizeMake(w, h);
    return i;
}

+ (UIImage *)imageNamed:(NSString *)name { return [self imageNamed:name inBundle:nil withConfiguration:nil]; }
+ (UIImage *)imageNamed:(NSString *)name inBundle:(NSBundle *)bundle withConfiguration:(UIImageConfiguration *)config {
    if (!name.length) return nil;
    bundle = bundle ?: NSBundle.mainBundle;
    CGFloat devScale = isim_ui_device()->scale;
    /* 1) asset catalog: pick the variant for the current appearance closest to the screen scale */
    NSArray *variants = asset_index(bundle)[@"images"][name];
    if (variants.count) {
        UITraitCollection *t = config.traitCollection ?: isim_ui_current_traits();
        NSMutableSet *appearances = [NSMutableSet set];
        for (NSDictionary *v in variants) [appearances addObject:v[@"appearance"] ?: @"any"];
        if (appearances.count > 1) {               /* light/dark/high-contrast variants: an image asset picks per traits */
            UIImageAsset *a = [UIImageAsset _isim_assetNamed:name bundle:bundle variants:variants];
            UIImage *i = [a imageWithTraitCollection:t];
            if (i) return i;
        }
        UIImage *i = [self _isim_catalogImage:name bundle:bundle variants:variants traits:t];
        if (i) return i;
    }
    /* 2) loose files in the bundle: name@3x.png, name@2x.png, name.png, name.jpg, name.svg */
    NSString *ext = name.pathExtension, *stem = ext.length ? name.stringByDeletingPathExtension : name;
    NSArray *exts = ext.length ? @[ext] : @[@"png", @"jpg", @"jpeg", @"svg"];
    NSFileManager *fm = NSFileManager.defaultManager;
    for (NSString *suffix in devScale >= 3 ? @[@"@3x", @"@2x", @""] : @[@"@2x", @"@3x", @""])
        for (NSString *e in exts) {
            NSString *path = [bundle.bundlePath stringByAppendingPathComponent:[NSString stringWithFormat:@"%@%@.%@", stem, suffix, e]];
            if ([fm fileExistsAtPath:path]) { UIImage *i = [self imageWithContentsOfFile:path]; i->_name = name; return i; }
        }
    return nil;
}

/* the asset-catalog variant for the traits, closest to the screen scale */
+ (UIImage *)_isim_catalogImage:(NSString *)name bundle:(NSBundle *)bundle variants:(NSArray *)variants traits:(UITraitCollection *)t {
    CGFloat devScale = isim_ui_device()->scale;
    NSDictionary *best = nil; double bestScore = 1e9;
    for (NSDictionary *v in variants) {
        double s = [v[@"scale"] doubleValue] ?: 1;
        double score = fabs(s - devScale) + appearance_score(v[@"appearance"] ?: @"any", t) * 10;
        if (score < bestScore) { bestScore = score; best = v; }
    }
    if (!best) return nil;
    NSString *path = [bundle.bundlePath stringByAppendingPathComponent:best[@"file"]];
    double w, h; int hd = isim_image_load(path.UTF8String, &w, &h);
    CGFloat s = [best[@"scale"] doubleValue] ?: 1;
    UIImage *i = image_from_handle(hd, w, h, [path.pathExtension isEqualToString:@"svg"] || [path.pathExtension isEqualToString:@"pdf"] ? 1 : s);
    if (!i) return nil;
    i->_name = name;
    if ([best[@"templateRendering"] boolValue]) i->_mode = UIImageRenderingModeAlwaysTemplate;
    return i;
}
+ (UIImage *)systemImageNamed:(NSString *)name { return [self systemImageNamed:name withConfiguration:nil]; }
+ (UIImage *)systemImageNamed:(NSString *)name withConfiguration:(UIImageConfiguration *)config {
    return [self systemImageNamed:name variableValue:NAN withConfiguration:config];
}
+ (UIImage *)imageNamed:(NSString *)name inBundle:(NSBundle *)bundle variableValue:(double)value withConfiguration:(UIImageConfiguration *)config {
    return [self imageNamed:name inBundle:bundle withConfiguration:config];      /* asset images have no variable layers in isim */
}
+ (UIImage *)systemImageNamed:(NSString *)name variableValue:(double)value withConfiguration:(UIImageConfiguration *)config {
    double w, h;
    int hd = isnan(value) ? isim_image_symbol(name.UTF8String, &w, &h) : isim_image_symbol_variable(name.UTF8String, value, &w, &h);
    if (!hd) return nil;
    UIImage *i = [UIImage new];
    i->_data = [__IsimImageData new]; i->_data.handle = hd;
    i->_symbol = YES; i->_unitW = w; i->_unitH = h; i->_scale = isim_ui_device()->scale; i->_name = name;
    i->_mode = UIImageRenderingModeAlwaysTemplate;
    i->_config = [config isKindOfClass:[UIImageSymbolConfiguration class]] ? (UIImageSymbolConfiguration *)config : nil;
    // Forward and backward follow the view's reading direction. Left and right are absolute.
    i->_flipsRTL = [name isEqualToString:@"chevron.forward"] || [name isEqualToString:@"chevron.backward"] ||
                   [name isEqualToString:@"arrow.forward"] || [name isEqualToString:@"arrow.backward"];
    [i _isim_updateSymbolSize];
    return i;
}
- (void)_isim_updateSymbolSize {
    CGFloat pt = _config._isim_pointSize > 0 ? _config._isim_pointSize : 17;
    CGFloat k = _config._isim_scale == UIImageSymbolScaleSmall ? 0.8 : _config._isim_scale == UIImageSymbolScaleLarge ? 1.3 : 1;
    double known[3];
    _baseline = NAN;
    if (!isim_ui_glass()) {
        if (isim_image_symbol_size(_data.handle, pt * k, 0, 0, known))
            _size = CGSizeMake(round(known[0]), round(known[1]));
        else
            _size = CGSizeMake(round(_unitW * pt * k), round(_unitH * pt * k));
        return;
    }
    CGFloat dp = _scale ?: 1;
    if (isim_image_symbol_size(_data.handle, pt, (int)_config._isim_weight, k < 1 ? 1 : k > 1 ? 3 : 2, known)) {
        _size = CGSizeMake(round(known[0] * dp) / dp, round(known[1] * dp) / dp); _baseline = round(known[2] * dp) / dp;
        return;
    }
    /* iOS 26: heavier symbols are a little larger; whole pixels, with a hair of room around the drawing */
    static const CGFloat grow[] = { 1, .98, .985, .99, 1, 1.012, 1.025, 1.04, 1.055, 1.07 };
    NSInteger weight = _config._isim_weight;
    if (weight > 0 && weight <= 9) k *= grow[weight];
    CGFloat px = _scale ?: 1;
    _size = CGSizeMake(round((_unitW * pt * k + .5) * px) / px, round((_unitH * pt * k + 2 / 3.) * px) / px);
}

- (CGFloat)scale { return _scale ?: 1; }
- (CGSize)size { return _size; }
- (UIImageRenderingMode)renderingMode { return _mode; }
- (BOOL)isSymbolImage { return _symbol; }
- (BOOL)_isim_hasSymbolMetrics { return _symbol && isfinite(_baseline); }
- (CGFloat)_isim_symbolBaseline { return [self _isim_hasSymbolMetrics] ? _baseline : 0; }
/* How far the middle of the alignment rect is below the top of the image. */
- (CGFloat)_isim_middle {
    if (![self _isim_hasSymbolMetrics]) return self.size.height / 2;
    UIEdgeInsets i = self.alignmentRectInsets;
    return (self.size.height + i.top - i.bottom) / 2;
}
- (UIImageSymbolConfiguration *)symbolConfiguration { return _config; }
- (BOOL)_isim_isTemplate { return _mode == UIImageRenderingModeAlwaysTemplate; }
- (NSString *)_isim_symbolName { return _symbol ? _name : nil; }
- (UIImage *)imageWithRenderingMode:(UIImageRenderingMode)m { UIImage *i = [self _copy]; i->_mode = m; return i; }
- (UIImage *)imageWithTintColor:(UIColor *)c { return [self imageWithTintColor:c renderingMode:UIImageRenderingModeAlwaysOriginal]; }
- (UIImage *)imageWithTintColor:(UIColor *)c renderingMode:(UIImageRenderingMode)m { UIImage *i = [self _copy]; i->_tint = c; i->_mode = m; return i; }
- (UIImage *)imageByApplyingSymbolConfiguration:(UIImageSymbolConfiguration *)c {
    if (!_symbol) return self;
    UIImage *i = [self _copy]; i->_config = _config ? [_config configurationByApplyingConfiguration:c] : c; [i _isim_updateSymbolSize]; return i;
}
- (UIImage *)imageWithConfiguration:(UIImageConfiguration *)c {
    UIImage *i = [c isKindOfClass:[UIImageSymbolConfiguration class]] ? [self imageByApplyingSymbolConfiguration:(UIImageSymbolConfiguration *)c] : self;
    if (c.traitCollection && i->_asset) i = [i _isim_resolvedForTraits:c.traitCollection];   /* the asset's variant for those traits */
    return i;
}
- (NSString *)description { return [NSString stringWithFormat:@"<UIImage:%p %@%@ {%g, %g}>", self, _symbol ? @"symbol(substitute) " : @"", _name ?: @"", _size.width, _size.height]; }

- (void)_isim_drawInRect:(CGRect)r tint:(UIColor *)tint alpha:(CGFloat)alpha { [self _isim_drawInRect:r tint:tint alpha:alpha nearest:NO]; }
/* multicolor: isim's colours for some common symbols, modelled on iOS's multicolor variants (primary, secondary);
   other symbols draw in monochrome, as iOS draws symbols without a multicolor variant (adapted) */
static NSDictionary<NSString *, NSArray<UIColor *> *> *multicolor_table(void) {
    static NSDictionary *t;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        UIColor *w = UIColor.whiteColor;
        t = @{ @"heart.fill": @[UIColor.systemRedColor], @"heart": @[UIColor.systemRedColor], @"star.fill": @[UIColor.systemYellowColor],
               @"bolt.fill": @[UIColor.systemYellowColor], @"flame.fill": @[UIColor.systemOrangeColor], @"flame": @[UIColor.systemOrangeColor],
               @"leaf.fill": @[UIColor.systemGreenColor], @"leaf": @[UIColor.systemGreenColor], @"drop.fill": @[UIColor.systemCyanColor],
               @"checkmark.circle.fill": @[w, UIColor.systemGreenColor], @"plus.circle.fill": @[w, UIColor.systemGreenColor],
               @"minus.circle.fill": @[w, UIColor.systemRedColor], @"xmark.circle.fill": @[w, UIColor.systemGrayColor],
               @"exclamationmark.triangle.fill": @[UIColor.blackColor, UIColor.systemYellowColor],
               @"exclamationmark.circle.fill": @[w, UIColor.systemRedColor], @"info.circle.fill": @[w, UIColor.systemBlueColor] };
    });
    return t;
}
/* A filled enclosure uses the tertiary style
   when present; a two-colour palette repeats its last colour for that position. */
static BOOL filled_enclosure(NSString *name) {
    return [name hasSuffix:@".circle.fill"] || [name hasSuffix:@".square.fill"] ||
           [name hasSuffix:@".triangle.fill"] || [name hasSuffix:@".rectangle.fill"];
}
/* Resolve the visible groups, retaining the caller’s alpha. nil: monochrome. */
- (NSArray<UIColor *> *)_isim_layerColors:(UIColor *)tint {
    int mode = [_config _isim_renderingMode];
    NSArray<UIColor *> *colors = [_config _isim_renderingColors];
    /* A device display is a translucent pane unless a single-colour
       template was explicitly requested. Use the resolved foreground
       opacity, including an alpha inherited from the surrounding view. */
    if ((mode == SYM_MODE_UNSPECIFIED || mode == SYM_MODE_HIERARCHICAL) &&
        isim_ui_glass() && [_name isEqualToString:@"iphone"]) {
        UIColor *ink = colors.firstObject ?: tint;
        return @[ink, [ink colorWithAlphaComponent:CGColorGetAlpha(ink.CGColor) * .25]];
    }
    switch (mode) {
    case SYM_MODE_HIERARCHICAL:
    case SYM_MODE_PALETTE:
        /* Hierarchical tints use the same style slots as explicit palettes. */
        if (mode == SYM_MODE_HIERARCHICAL) {
            UIColor *base = colors.firstObject ?: tint;
            CGFloat a = CGColorGetAlpha(base.CGColor);
            colors = @[base, [base colorWithAlphaComponent:a * .5], [base colorWithAlphaComponent:a * .25]];
        }
        if (!colors.count) return nil;
        if (colors.count >= 3 && isim_ui_glass() && filled_enclosure(_name)) return @[colors[0], colors[2]];
        return colors;
    case SYM_MODE_MULTICOLOR:
        if (isim_ui_glass()) {
            if ([_name isEqualToString:@"bell.badge"] || [_name isEqualToString:@"bell.badge.fill"])
                return @[UIColor.systemRedColor, tint];
            if ([_name isEqualToString:@"person.badge.plus"] || [_name isEqualToString:@"folder.badge.plus"])
                return @[UIColor.systemGreenColor, tint, UIColor.whiteColor];
            if ([_name isEqualToString:@"calendar.badge.clock"])
                return @[UIColor.systemGrayColor, UIColor.systemRedColor, UIColor.whiteColor];
            if ([_name isEqualToString:@"exclamationmark.triangle.fill"])
                return @[UIColor.whiteColor, UIColor.systemYellowColor];
            if ([_name isEqualToString:@"battery.100percent.bolt"] || [_name isEqualToString:@"battery.100.bolt"])
                return @[UIColor.labelColor, UIColor.systemGreenColor];
            /* Match only known weather drawings. A fallback such as the single
               Adwaita cloud.sun.bolt would otherwise turn solid white. */
            if ([_name hasPrefix:@"cloud."] || [_name hasPrefix:@"sun."]) {
                NSString *sky = [_name hasSuffix:@".fill"] ? [_name substringToIndex:_name.length - 5] : _name;
                UIColor *cloud = UIColor.whiteColor, *rain = UIColor.systemCyanColor;
                if ([sky isEqualToString:@"sun.haze"]) return @[cloud, UIColor.systemYellowColor];
                if ([sky isEqualToString:@"cloud.sun"] || [sky isEqualToString:@"cloud.sun.rain"])
                    return @[cloud, UIColor.systemYellowColor, rain];
                if ([sky isEqualToString:@"cloud.moon"] || [sky isEqualToString:@"cloud.moon.rain"])
                    return @[cloud, cloud, rain];
                if ([sky isEqualToString:@"cloud.rain"] || [sky isEqualToString:@"cloud.bolt"] ||
                    [sky isEqualToString:@"cloud.bolt.rain"]) return @[cloud, rain];
            }
        }
        return multicolor_table()[_name ?: @""];
    default: return nil;
    }
}
- (void)_isim_drawInRect:(CGRect)r tint:(UIColor *)tint alpha:(CGFloat)alpha nearest:(BOOL)nearest {
    if (_asset) {                                       /* dynamic image: the variant for the traits it is drawn with */
        UIImage *v = [self _isim_resolvedForTraits:isim_ui_current_traits()];
        if (v != self) { [v _isim_drawInRect:r tint:tint alpha:alpha nearest:nearest]; return; }
    }
    if (_flipsRTL && isim_ui_drawing_rtl) {
        UIImage *m = [self imageWithHorizontallyFlippedOrientation]; m->_flipsRTL = NO;
        [m _isim_drawInRect:r tint:tint alpha:alpha nearest:nearest];
        return;
    }
    if (_frames.count) { [_frames.firstObject _isim_drawInRect:r tint:tint alpha:alpha nearest:nearest]; return; }
    if (_orient != UIImageOrientationUp) {
        /* the stored pixels go into the rect turned / mirrored */
        BOOL mirrored = _orient >= UIImageOrientationUpMirrored;
        UIImageOrientation base = mirrored ? _orient - UIImageOrientationUpMirrored : _orient;
        isim_gfx_save();
        if (mirrored) { isim_gfx_translate(r.origin.x * 2 + r.size.width, 0); isim_gfx_scale(-1, 1); }
        CGRect d = CGRectMake(0, 0, r.size.width, r.size.height);
        switch (base) {
        case UIImageOrientationDown: isim_gfx_translate(r.origin.x + r.size.width, r.origin.y + r.size.height); isim_gfx_rotate(M_PI); break;
        case UIImageOrientationLeft: isim_gfx_translate(r.origin.x, r.origin.y + r.size.height); isim_gfx_rotate(-M_PI / 2); d.size = CGSizeMake(r.size.height, r.size.width); break;
        case UIImageOrientationRight: isim_gfx_translate(r.origin.x + r.size.width, r.origin.y); isim_gfx_rotate(M_PI / 2); d.size = CGSizeMake(r.size.height, r.size.width); break;
        default: isim_gfx_translate(r.origin.x, r.origin.y); break;
        }
        UIImageOrientation saved = _orient; _orient = UIImageOrientationUp;
        [self _isim_drawInRect:d tint:tint alpha:alpha nearest:nearest];
        _orient = saved;
        isim_gfx_restore();
        return;
    }
    double rgba[4]; const double *t = NULL;
    UIColor *c = _tint ?: (_mode == UIImageRenderingModeAlwaysTemplate ? (tint ?: UIColor.labelColor) : nil);
    if (c) { isim_ui_paint_rgba(c, rgba); t = rgba; }
    /* Apply orientation to the whole nine-slice drawing, including an RTL reflection. */
    if (_resizable && !_symbol && _data.handle && [self _isim_drawSlices:r alpha:alpha tint:t]) return;
    if (!t && (nearest || !CGRectIsNull(_crop)) && !_symbol) {
        CGRect src = _crop;
        if (CGRectIsNull(src)) { double w, h; isim_image_pixel_size(_data.handle, &w, &h); src = CGRectMake(0, 0, w, h); }
        isim_image_draw_part(_data.handle, src.origin.x, src.origin.y, src.size.width, src.size.height,
                             r.origin.x, r.origin.y, r.size.width, r.size.height, nearest, NULL, 0, alpha);
        return;
    }
    if (_symbol) {
        int style = (int)_config._isim_weight;
        if (isim_ui_glass()) {
            CGFloat pt = _config._isim_pointSize > 0 ? _config._isim_pointSize : 17;
            style |= (MAX(0, (int)_config._isim_scale) & 3) << 8 | (int)lround(MIN(pt, 4096) * 32) << 10;
        }
        NSArray<UIColor *> *layers = [self _isim_layerColors:c ?: tint ?: UIColor.labelColor];
        if (layers) {                                   /* hierarchical, palette, multicolor: a colour per layer */
            double palette[12];
            BOOL three = layers.count >= 3 && ([_config _isim_renderingMode] == SYM_MODE_MULTICOLOR ||
                                                isim_image_symbol_layers(_data.handle) == 3);
            for (NSUInteger i = 0; i < (three ? 3 : 2); ++i)
                isim_ui_paint_rgba(i < layers.count ? layers[i] : layers.lastObject, palette + 4 * i);
            if (three) isim_image_draw_symbol_palette(_data.handle, r.origin.x, r.origin.y, r.size.width, r.size.height, palette, alpha, style);
            else isim_image_draw_symbol_layered(_data.handle, r.origin.x, r.origin.y, r.size.width, r.size.height, palette, alpha, style);
        } else isim_image_draw_symbol(_data.handle, r.origin.x, r.origin.y, r.size.width, r.size.height, t, alpha, style);
    }
    else isim_image_draw(_data.handle, r.origin.x, r.origin.y, r.size.width, r.size.height, t, alpha);
}
/* Cairo rounds fractional subsurfaces inward, which can discard a whole strip.
 * Pick integral source pixels without changing the tile period in points. */
static double slice_pixels(double start, double end, double *origin) {
    double lo = round(start), hi = round(end);
    if (hi <= lo) {
        *origin = floor((start + end) * .5);
        return 1;
    }
    *origin = lo;
    return hi - lo;
}

/* Adjacent antialiased fills leave a translucent seam at a fractional device pixel.
 * Share pixel-aligned interior cuts, preserving the caller's exact outer bounds. */
static void slice_edges(double d[4], double start, double length, double first, double last,
                        double source, double scale, double offset) {
    d[0] = start;
    d[3] = start + length;
    double caps = first + last;
    if (caps >= length || caps >= source) {
        /* No room for a centre on this axis. Join the caps without overlap. */
        d[1] = d[2] = last == 0 ? d[3] : start + length * (first / caps);
    } else {
        d[1] = start + first;
        d[2] = d[3] - last;
    }
    if (scale == 0) return;
    for (int i = 1; i <= 2; i++) {
        if (d[i] <= start || d[i] >= d[3]) continue;
        /* Break half-pixel ties towards the same source edge after reflection. */
        double pos = d[i] * scale + offset;
        double edge = ((scale < 0 ? ceil(pos - .5) : floor(pos + .5)) - offset) / scale;
        d[i] = MIN(d[3], MAX(start, edge));
    }
}

/* Cairo repeats in both directions. When only one axis repeats, a magnified
 * first or last texel on the other axis must not sample the opposite edge.
 * Paint those two bands from one row/column each, keeping the tile phase. */
static void slice_band(int handle, CGRect src, CGRect dst, double tw, double th,
                       BOOL horizontal, double scale, double offset) {
    double length = horizontal ? dst.size.height : dst.size.width;
    double pixels = horizontal ? src.size.height : src.size.width;
    double start = horizontal ? dst.origin.y : dst.origin.x;
    double half = .5 * length / pixels, edges[4];
    slice_edges(edges, start, length, half, half, length, scale, offset);
    for (int i = 0; i < 3; i++) {
        double extent = edges[i + 1] - edges[i];
        if (extent <= 0) continue;
        CGRect s = src, d = dst;
        if (i == 1) {
            isim_gfx_save();
            double lo = edges[1] == edges[0] ? edges[0] - 1 : edges[1];
            double hi = edges[2] == edges[3] ? edges[3] + 1 : edges[2];
            if (horizontal) isim_gfx_clip_rounded(d.origin.x - 1, lo, d.size.width + 2, hi - lo, 0);
            else isim_gfx_clip_rounded(lo, d.origin.y - 1, hi - lo, d.size.height + 2, 0);
        } else if (horizontal) {
            if (i == 2) s.origin.y += pixels - 1;
            s.size.height = 1; d.origin.y = edges[i]; d.size.height = extent;
        } else {
            if (i == 2) s.origin.x += pixels - 1;
            s.size.width = 1; d.origin.x = edges[i]; d.size.width = extent;
        }
        isim_cg_draw_image_tiled(handle, s.origin.x, s.origin.y, s.size.width, s.size.height,
                                 d.origin.x, d.origin.y, d.size.width, d.size.height, tw, th);
        if (i == 1) isim_gfx_restore();
    }
}

/* nine slices: corners at their size, edges and center stretched or tiled (in points of the image) */
- (BOOL)_isim_drawSlices:(CGRect)r alpha:(CGFloat)alpha tint:(const double *)tint {
    if (r.size.width <= 0 || r.size.height <= 0) return YES;
    UIEdgeInsets c = _caps; CGFloat k = _scale ?: 1;
    CGRect px = _crop;
    if (CGRectIsNull(px)) { double w, h; isim_image_pixel_size(_data.handle, &w, &h); px = CGRectMake(0, 0, w, h); }
    /* The CTM already handles orientation. Slice in the stored image's axes. */
    CGSize s = CGSizeMake(px.size.width / k, px.size.height / k);
    /* At natural size keep the original sampling grid, even for fractional caps. */
    if (!tint && CGSizeEqualToSize(s, r.size)) return NO;
    if (s.width == r.size.width) c.left = c.right = 0;
    if (s.height == r.size.height) c.top = c.bottom = 0;
    double sx[4] = { 0, c.left, s.width - c.right, s.width }, sy[4] = { 0, c.top, s.height - c.bottom, s.height };
    if (!(s.width > 0 && s.height > 0)) return YES;
    if (c.left < 0 || c.right < 0 || c.top < 0 || c.bottom < 0 || sx[2] < sx[1] || sy[2] < sy[1]) return NO;
    double m[7], dx[4], dy[4];
    isim_cg_get_ctm(m);
    BOOL aligned = fabs(m[1]) < 1e-9 && fabs(m[2]) < 1e-9;
    BOOL turned = fabs(m[0]) < 1e-9 && fabs(m[3]) < 1e-9;
    double scaleX = aligned ? m[0] : turned ? m[1] : 0, offsetX = turned ? m[5] : m[4];
    double scaleY = aligned ? m[3] : turned ? m[2] : 0, offsetY = turned ? m[4] : m[5];
    slice_edges(dx, r.origin.x, r.size.width, c.left, c.right, s.width, scaleX, offsetX);
    slice_edges(dy, r.origin.y, r.size.height, c.top, c.bottom, s.height, scaleY, offsetY);
    BOOL group = tint || alpha < 0.999;
    if (group) {
        /* Confine even a copy blend to the destination. For orthogonal axes,
           round the clip outwards so the image alone antialiases its edges. */
        isim_gfx_save();
        CGRect clip = r;
        if (aligned || turned) {
            CGAffineTransform t = CGAffineTransformMake(m[0], m[1], m[2], m[3], m[4], m[5]);
            CGRect device = CGRectApplyAffineTransform(r, t);
            device = CGRectIntegral(CGRectInset(device, 1e-9, 1e-9));
            clip = CGRectApplyAffineTransform(device, CGAffineTransformInvert(t));
        }
        isim_gfx_clip_rounded(clip.origin.x, clip.origin.y, clip.size.width, clip.size.height, 0);
        isim_gfx_push_group();
        isim_cg_set_blend(kCGBlendModeNormal);
    }
    for (int j = 0; j < 3; j++) for (int i = 0; i < 3; i++) {
        double sw = sx[i + 1] - sx[i], sh = sy[j + 1] - sy[j], w = dx[i + 1] - dx[i], h = dy[j + 1] - dy[j];
        if (sw <= 0 || sh <= 0 || w <= 0 || h <= 0) continue;
        double psx, psy;
        double pw = slice_pixels(px.origin.x + sx[i] * k, px.origin.x + sx[i + 1] * k, &psx);
        double ph = slice_pixels(px.origin.y + sy[j] * k, px.origin.y + sy[j + 1] * k, &psy);
        BOOL stretch = _rmode == UIImageResizingModeStretch || (i != 1 && j != 1);
        double tw = stretch || i != 1 ? w : sw, th = stretch || j != 1 ? h : sh;
        BOOL padY = tw < w - 1e-9 && th == h && ph > 1 && h * fabs(scaleY) > ph;
        BOOL padX = th < h - 1e-9 && tw == w && pw > 1 && w * fabs(scaleX) > pw;
        if (padX || padY) {
            slice_band(_data.handle, CGRectMake(psx, psy, pw, ph), CGRectMake(dx[i], dy[j], w, h),
                       tw, th, padY, padY ? scaleY : scaleX, padY ? offsetY : offsetX);
            continue;
        }
        isim_cg_draw_image_tiled(_data.handle, psx, psy, pw, ph, dx[i], dy[j], w, h, tw, th);
    }
    if (tint) {
        /* Use the assembled crop as an alpha mask. Cover the group so fractional
           outer edges get their coverage from the image exactly once. */
        double clip[4];
        isim_cg_query(2, 0, 0, clip);
        isim_cg_set_blend(kCGBlendModeSourceIn);
        isim_gfx_fill_rounded(clip[0], clip[1], clip[2] - clip[0], clip[3] - clip[1], 0, tint);
    }
    if (group) {
        isim_gfx_pop_group(alpha);
        isim_gfx_restore();
    }
    return YES;
}
- (void)drawInRect:(CGRect)r { [self _isim_drawInRect:r tint:nil alpha:1]; }
- (void)drawInRect:(CGRect)r blendMode:(CGBlendMode)m alpha:(CGFloat)a {
    CGContextRef ctx = UIGraphicsGetCurrentContext();
    CGContextSaveGState(ctx); CGContextSetBlendMode(ctx, m);
    [self _isim_drawInRect:r tint:nil alpha:a];
    CGContextRestoreGState(ctx);
}
- (void)drawAtPoint:(CGPoint)p { [self drawInRect:(CGRect){ p, _size }]; }
- (void)drawAtPoint:(CGPoint)p blendMode:(CGBlendMode)m alpha:(CGFloat)a { [self drawInRect:(CGRect){ p, _size } blendMode:m alpha:a]; }
@end

/* ---------------- UIImageView ---------------- */
@protocol IsimSwiftUIImage
- (CGFloat)_isimRoomBelow;
@end
@implementation UIImageView { CADisplayLink *_animLink; double _animStart; NSInteger _isimPrefRange; }
@dynamic adjustsImageSizeForAccessibilityContentSizeCategory;      /* UIAccessibilityExtras.m */
/* stored + 2 so that 0 (a new view) reads as unspecified */
- (UIImageDynamicRange)preferredImageDynamicRange { return _isimPrefRange ? (UIImageDynamicRange)(_isimPrefRange - 2) : UIImageDynamicRangeUnspecified; }
- (void)setPreferredImageDynamicRange:(UIImageDynamicRange)r { _isimPrefRange = r + 2; }
- (UIImageDynamicRange)imageDynamicRange { return UIImageDynamicRangeStandard; }      /* isim renders SDR */
- (instancetype)initWithImage:(UIImage *)image {
    if ((self = [self initWithFrame:CGRectMake(0, 0, image.size.width, image.size.height)])) { _image = image; if (image.images.count) [self startAnimating]; }
    return self;
}
- (instancetype)initWithImage:(UIImage *)image highlightedImage:(UIImage *)hi {
    if ((self = [self initWithImage:image])) _highlightedImage = hi;
    return self;
}
- (void)setImage:(UIImage *)image {
    BOOL wasAnimated = _image.images.count > 0;
    _image = image; [self invalidateIntrinsicContentSize]; isim_ui_set_needs_display();
    if (image.images.count) [self startAnimating];            /* an animated image plays by itself, as on iOS */
    else if (wasAnimated && !_animationImages.count) [self stopAnimating];
}
- (void)setHighlightedImage:(UIImage *)i { _highlightedImage = i; isim_ui_set_needs_display(); }
- (void)setHighlighted:(BOOL)h { _highlighted = h; isim_ui_set_needs_display(); }
- (NSArray<UIImage *> *)_isim_frames {
    if (_highlighted && _highlightedAnimationImages.count) return _highlightedAnimationImages;
    return _animationImages.count ? _animationImages : _image.images;
}
- (NSTimeInterval)_isim_frameDuration {
    NSArray *f = [self _isim_frames];
    if (_animationImages.count) return _animationDuration > 0 ? _animationDuration : f.count / 30.0;
    return _image.duration > 0 ? _image.duration : f.count / 30.0;
}
- (void)startAnimating {
    if (![self _isim_frames].count) return;
    _animStart = isim_time();
    if (!_animating) {
        _animating = YES;
        _animLink = [CADisplayLink _isim_displayLinkWithWeakTarget:self selector:@selector(_isim_animTick:)];
        [_animLink addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    }
    isim_ui_set_needs_display();
}
- (void)stopAnimating { if (!_animating) return; _animating = NO; [_animLink invalidate]; _animLink = nil; isim_ui_set_needs_display(); }
- (void)_isim_animTick:(CADisplayLink *)l {
    NSInteger reps = _animationImages.count ? _animationRepeatCount : 0;
    if (reps > 0 && isim_time() - _animStart >= [self _isim_frameDuration] * reps) { [self stopAnimating]; return; }
    if (self.window) isim_ui_set_needs_display();
}
- (UIImage *)_isim_currentFrame {
    NSArray<UIImage *> *f = [self _isim_frames];
    if (!_animating || !f.count) return nil;
    double d = [self _isim_frameDuration], t = isim_time() - _animStart;
    NSUInteger i = d > 0 ? (NSUInteger)floor(fmod(t, d) / d * f.count) : 0;
    return f[MIN(i, f.count - 1)];
}
- (void)setPreferredSymbolConfiguration:(UIImageSymbolConfiguration *)c { _preferredSymbolConfiguration = c; [self invalidateIntrinsicContentSize]; isim_ui_set_needs_display(); }
- (UIImage *)_shown {
    UIImage *frame = [self _isim_currentFrame];
    if (frame) return frame;
    UIImage *i = _highlighted && _highlightedImage ? _highlightedImage : _image;
    return _preferredSymbolConfiguration && i.symbolImage ? [i imageByApplyingSymbolConfiguration:_preferredSymbolConfiguration] : i;
}
/* A tint can be the fallback for a layered symbol. Preserve its actual
   palette, even with a template override or a configured UIImage. */
- (BOOL)_isim_preservesMaterialColors {
    /* A highlight or a reused view can change the displayed palette. */
    UIImage *image = [self _shown];
    return [image.symbolConfiguration _isim_renderingMode] != SYM_MODE_UNSPECIFIED &&
           [image _isim_layerColors:self.tintColor].count != 0;
}
/* adjustsImageSizeForAccessibilityContentSizeCategory: larger at the accessibility text sizes (UIAccessibilityExtras.m) */
- (CGSize)intrinsicContentSize {
    extern CGFloat isim_ui_accessibility_image_scale(UIView *);
    UIImage *i = [self _shown];
    if (!i) return CGSizeMake(UIViewNoIntrinsicMetric, UIViewNoIntrinsicMetric);
    CGFloat k = isim_ui_accessibility_image_scale(self);
    return CGSizeMake(i.size.width * k, i.size.height * k);
}
- (void)tintColorDidChange { isim_ui_set_needs_display(); }
- (void)_isim_drawContent {
    UIImage *img = [self _shown];
    if (!img) return;
    CGRect b = self.bounds; CGSize s = img.size;
    CGRect r = b;
    switch (self.contentMode) {
    case UIViewContentModeScaleAspectFit: case UIViewContentModeScaleAspectFill: {
        double k = self.contentMode == UIViewContentModeScaleAspectFit ? fmin(b.size.width / s.width, b.size.height / s.height) : fmax(b.size.width / s.width, b.size.height / s.height);
        if (!isfinite(k)) return;
        r = CGRectMake((b.size.width - s.width * k) / 2, (b.size.height - s.height * k) / 2, s.width * k, s.height * k);
        break; }
    case UIViewContentModeScaleToFill: case UIViewContentModeRedraw: break;
    default: {
        CGFloat x = (b.size.width - s.width) / 2, y = (b.size.height - s.height) / 2;
        UIViewContentMode m = self.contentMode;
        if (m == UIViewContentModeTop || m == UIViewContentModeTopLeft || m == UIViewContentModeTopRight) y = 0;
        if (m == UIViewContentModeBottom || m == UIViewContentModeBottomLeft || m == UIViewContentModeBottomRight) y = b.size.height - s.height;
        if (m == UIViewContentModeLeft || m == UIViewContentModeTopLeft || m == UIViewContentModeBottomLeft) x = 0;
        if (m == UIViewContentModeRight || m == UIViewContentModeTopRight || m == UIViewContentModeBottomRight) x = b.size.width - s.width;
        BOOL swiftUI = [self respondsToSelector:@selector(_isimRoomBelow)];
        if (swiftUI) y -= [(id<IsimSwiftUIImage>)self _isimRoomBelow] / 2;
        if (swiftUI || img.symbolImage) {                               /* on whole pixels of the view, halves right and down */
            CGFloat u = isim_ui_device()->scale; x = floor(x * u + .5 + 1e-4) / u; y = floor(y * u + .5 + 1e-4) / u;
        }
        r = CGRectMake(x, y, s.width, s.height);
    } }
    /* symbols keep their aspect even with scaleToFill (as on iOS) */
    if (img.symbolImage && self.contentMode == UIViewContentModeScaleToFill) {
        double k = fmin(b.size.width / s.width, b.size.height / s.height);
        r = CGRectMake((b.size.width - s.width * k) / 2, (b.size.height - s.height * k) / 2, s.width * k, s.height * k);
    }
    [img _isim_drawInRect:r tint:self.tintColor alpha:1 nearest:[self.layer.magnificationFilter isEqualToString:kCAFilterNearest]];
}
@end

/* ---------------- named colors from the asset catalog ---------------- */
@implementation UIColor (UIColorNamedColors)
+ (UIColor *)colorNamed:(NSString *)name { return [self colorNamed:name inBundle:nil compatibleWithTraitCollection:nil]; }
+ (UIColor *)colorNamed:(NSString *)name inBundle:(NSBundle *)bundle compatibleWithTraitCollection:(UITraitCollection *)traits {
    NSDictionary *variants = asset_index(bundle ?: NSBundle.mainBundle)[@"colors"][name];
    if (!variants.count) return nil;
    /* light/dark and high-contrast variants (Any, Light, Dark appearances x High Contrast), resolved per traits */
    NSMutableDictionary<NSString *, UIColor *> *colors = [NSMutableDictionary dictionary];
    for (NSString *k in variants) {
        NSArray *v = variants[k];
        if ([v isKindOfClass:[NSArray class]] && v.count >= 4) colors[k] = [UIColor colorWithRed:[v[0] doubleValue] green:[v[1] doubleValue] blue:[v[2] doubleValue] alpha:[v[3] doubleValue]];
    }
    UIColor *fallback = colors[@"any"] ?: colors[@"light"] ?: colors.allValues.firstObject;
    UIColor *c = [UIColor colorWithDynamicProvider:^UIColor *(UITraitCollection *t) {
        NSString *best = nil; int bestScore = 1000;
        for (NSString *k in colors) { int s = appearance_score(k, t); if (s < bestScore) { bestScore = s; best = k; } }
        return best ? colors[best] : fallback;
    }];
    if (traits) return [c resolvedColorWithTraitCollection:traits];
    return c;
}
@end



/* ---------------- UIImageAsset ---------------- */
@implementation UIImageAsset { NSMutableArray<NSArray *> *_registered; NSString *_name; NSBundle *_bundle; NSArray *_variants; NSMutableDictionary *_cache; }
- (instancetype)init { if ((self = [super init])) { _registered = [NSMutableArray array]; _cache = [NSMutableDictionary dictionary]; } return self; }
+ (BOOL)supportsSecureCoding { return YES; }
- (void)encodeWithCoder:(NSCoder *)c {}
- (instancetype)initWithCoder:(NSCoder *)c { return [self init]; }
+ (instancetype)_isim_assetNamed:(NSString *)name bundle:(NSBundle *)bundle variants:(NSArray *)variants {
    static NSMutableDictionary *assets;
    if (!assets) assets = [NSMutableDictionary dictionary];
    NSString *key = [NSString stringWithFormat:@"%@|%@", bundle.bundlePath, name];
    UIImageAsset *a = assets[key];
    if (!a) { a = [self new]; a->_name = name; a->_bundle = bundle; a->_variants = variants; assets[key] = a; }
    return a;
}
/* the image for the traits: an asset-catalog variant (cached per appearance), or the registered image whose traits the
   collection contains (the most specific one) */
- (UIImage *)imageWithTraitCollection:(UITraitCollection *)t {
    if (!t) t = isim_ui_current_traits();
    if (_variants) {
        NSString *bestKey = @"any"; int bestScore = 100000;
        for (NSDictionary *v in _variants) { NSString *k = v[@"appearance"] ?: @"any"; int s = appearance_score(k, t); if (s < bestScore) { bestScore = s; bestKey = k; } }
        UIImage *i = _cache[bestKey];
        if (!i) {
            NSMutableArray *same = [NSMutableArray array];
            for (NSDictionary *v in _variants) if ([(v[@"appearance"] ?: @"any") isEqualToString:bestKey]) [same addObject:v];
            i = [UIImage _isim_catalogImage:_name bundle:_bundle variants:same traits:t];
            if (i) { [i _isim_setAsset:self]; _cache[bestKey] = i; }
        }
        if (i) return i;
    }
    UIImage *best = nil; NSUInteger bestN = 0;
    for (NSArray *e in _registered) {
        UITraitCollection *et = e[0];
        if (![t containsTraitsInCollection:et]) continue;
        NSUInteger n = [et _isim_traitCount];
        if (!best || n > bestN) { best = e[1]; bestN = n; }
    }
    return best ?: _registered.firstObject[1];
}
- (UIImage *)imageWithConfiguration:(UIImageConfiguration *)c { return [self imageWithTraitCollection:c.traitCollection]; }
- (void)registerImage:(UIImage *)image withTraitCollection:(UITraitCollection *)t {
    if (!image) return;
    t = t ?: [UITraitCollection new];
    [self unregisterImageWithTraitCollection:t];
    UIImage *i = [image _copy]; [i _isim_setAsset:self];
    [_registered addObject:@[t, i]];
}
- (void)registerImage:(UIImage *)image withConfiguration:(UIImageConfiguration *)c { [self registerImage:image withTraitCollection:c.traitCollection]; }
- (void)unregisterImageWithTraitCollection:(UITraitCollection *)t {
    for (NSArray *e in [_registered copy]) if ([e[0] isEqual:t]) [_registered removeObjectIdenticalTo:e];
}
- (void)unregisterImageWithConfiguration:(UIImageConfiguration *)c { [self unregisterImageWithTraitCollection:c.traitCollection ?: [UITraitCollection new]]; }
@end

/* the app's accent color (asset catalog: ASSETCATALOG_COMPILER_GLOBAL_ACCENT_COLOR_NAME, else "AccentColor"): the
   default tint of views and UIColor.tintColor */
UIColor *isim_ui_accent_color(void) {
    static UIColor *accent; static BOOL looked;
    if (!looked) {
        looked = YES;
        NSString *name = NSBundle.mainBundle.infoDictionary[@"ISIMGlobalAccentColorName"];
        if ([name isKindOfClass:[NSString class]]) accent = [UIColor colorNamed:name];
        if (!accent) accent = [UIColor colorNamed:@"AccentColor"];
    }
    return accent;
}
