// UIKit controls and a navigation bar drawn into bitmaps and driven without an app's run loop (UIKitControlsTest.app).
#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>
#include <math.h>
#include <stdio.h>

static int checks, failures;
#define CHECK(cond, ...) do { checks++; char what_[200]; snprintf(what_, sizeof what_, __VA_ARGS__); \
    if (cond) printf("PASS  %s\n", what_); else { failures++; printf("FAIL  %s  (%s:%d)\n", what_, __FILE__, __LINE__); } } while (0)

static CGContextRef bitmap(UIView *v, int scale) {
    int w = (int)v.bounds.size.width * scale, h = (int)v.bounds.size.height * scale;
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(NULL, w, h, 8, w * 4, rgb, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(rgb);
    CGContextTranslateCTM(c, 0, h); CGContextScaleCTM(c, scale, -scale);
    [v.layer renderInContext:c];
    return c;
}

/* the columns a view draws a colour in: red (0) or blue (2); from > to: none */
typedef struct { int from, to, middle; } span;
static span columns(UIView *v, int channel) {
    int w = (int)v.bounds.size.width, h = (int)v.bounds.size.height;
    CGContextRef c = bitmap(v, 1);
    const unsigned char *px = CGBitmapContextGetData(c);
    span s = { w, -1, -1 };
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        const unsigned char *p = px + (y * w + x) * 4;
        if (p[channel] > 100 && p[2 - channel] < 60 && p[1] < 60) {
            s.from = MIN(s.from, x); s.to = MAX(s.to, x);
            if (y == h / 2) s.middle = x;
        }
    }
    CGContextRelease(c);
    return s;
}
static UIImage *red_square(CGFloat side) {
    UIGraphicsBeginImageContextWithOptions(CGSizeMake(side, side), NO, 1);
    [UIColor.redColor setFill]; UIRectFill(CGRectMake(0, 0, side, side));
    UIImage *i = [UIGraphicsGetImageFromCurrentImageContext() imageWithRenderingMode:UIImageRenderingModeAlwaysOriginal];
    UIGraphicsEndImageContext();
    return i;
}

@interface Tap : UITouch @property (nonatomic) CGPoint at; @end
@implementation Tap
- (CGPoint)locationInView:(UIView *)v { return _at; }
@end
static void tap(UIControl *c, CGFloat x) {
    Tap *t = [Tap new]; t.at = CGPointMake(x, CGRectGetMidY(c.bounds));
    if ([c beginTrackingWithTouch:t withEvent:nil]) [c endTrackingWithTouch:t withEvent:nil];
}

static void labels(void) {
    NSMutableParagraphStyle *spaced = [NSMutableParagraphStyle new]; spaced.lineSpacing = 4;
    UIFont *small = [UIFont systemFontOfSize:12], *large = [UIFont systemFontOfSize:20];
    NSMutableAttributedString *text = [[NSMutableAttributedString alloc] initWithString:@"one two" attributes:@{
        NSParagraphStyleAttributeName: spaced, NSFontAttributeName: small, NSForegroundColorAttributeName: UIColor.redColor }];
    [text addAttribute:NSFontAttributeName value:large range:NSMakeRange(4, 3)];
    [text addAttribute:NSUnderlineStyleAttributeName value:@1 range:NSMakeRange(4, 3)];
    UILabel *l = [[UILabel alloc] initWithFrame:CGRectMake(0, 0, 200, 40)];
    l.textAlignment = NSTextAlignmentRight;
    l.attributedText = text;
    CHECK(l.textAlignment == NSTextAlignmentNatural && columns(l, 0).to < 100, "the text's own paragraph style wins over an earlier alignment");
    l.textAlignment = NSTextAlignmentRight;
    CHECK(l.textAlignment == NSTextAlignmentRight && columns(l, 0).from > 100, "an alignment set afterwards applies to it");
    CHECK([[l.attributedText attribute:NSParagraphStyleAttributeName atIndex:0 effectiveRange:NULL] lineSpacing] == 4, "and keeps its line spacing");
    CGFloat before = l.intrinsicContentSize.width;
    l.font = large; l.textColor = UIColor.blueColor;
    CHECK([[l.attributedText attribute:NSFontAttributeName atIndex:0 effectiveRange:NULL] pointSize] == 20 && l.intrinsicContentSize.width > before, "so does a font");
    CHECK(columns(l, 0).to < 0 && columns(l, 2).to > 100, "and a colour");
    CHECK([l.attributedText attribute:NSUnderlineStyleAttributeName atIndex:5 effectiveRange:NULL] && ![l.attributedText attribute:NSUnderlineStyleAttributeName atIndex:0 effectiveRange:NULL], "other attributes stay where they were");
    CHECK([text attribute:NSForegroundColorAttributeName atIndex:0 effectiveRange:NULL] == UIColor.redColor, "the app's string is not changed");
    l.attributedText = text;
    CHECK([[l.attributedText attribute:NSFontAttributeName atIndex:0 effectiveRange:NULL] pointSize] == 12, "a text set last has its own font");
}

/* texts in a list: an attributed one keeps its own style */
static UILabel *label_in(UIView *v, NSString *text) {
    if ([v isKindOfClass:[UILabel class]] && [((UILabel *)v).text isEqualToString:text]) return (UILabel *)v;
    for (UIView *s in v.subviews) { UILabel *l = label_in(s, text); if (l) return l; }
    return nil;
}
static void lists(void) {
    NSMutableParagraphStyle *right = [NSMutableParagraphStyle new]; right.alignment = NSTextAlignmentRight;
    NSAttributedString *text = [[NSAttributedString alloc] initWithString:@"one two" attributes:@{
        NSParagraphStyleAttributeName: right, NSFontAttributeName: [UIFont systemFontOfSize:12], NSForegroundColorAttributeName: UIColor.redColor }];
    UIListContentConfiguration *c = [UIListContentConfiguration cellConfiguration];
    c.attributedText = text;
    UITableViewCell *cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:nil];
    cell.frame = CGRectMake(0, 0, 200, 44); cell.contentConfiguration = c; [cell layoutIfNeeded];
    CHECK(label_in(cell, @"one two").textAlignment == NSTextAlignmentRight, "a table cell keeps its attributed text's alignment");
    UIListContentView *v = [[UIListContentView alloc] initWithConfiguration:c];
    v.frame = CGRectMake(0, 0, 200, 44); [v layoutIfNeeded];
    CHECK(label_in(v, @"one two").textAlignment == NSTextAlignmentRight, "and so does a list content view");

    cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleSubtitle reuseIdentifier:nil];
    cell.frame = CGRectMake(0, 0, 200, 60); cell.textLabel.attributedText = text; cell.detailTextLabel.attributedText = text;
    [cell layoutIfNeeded];
    for (UILabel *l in @[cell.textLabel, cell.detailTextLabel])
        CHECK([l.attributedText attribute:NSForegroundColorAttributeName atIndex:0 effectiveRange:NULL] == UIColor.redColor
              && [[l.attributedText attribute:NSFontAttributeName atIndex:0 effectiveRange:NULL] pointSize] == 12, "a cell's own label keeps its attributed text");
}

/* counts how often it is laid out anew */
@interface Laid : UIButton @property (nonatomic) int changes; @end
@implementation Laid
- (void)setNeedsLayout { _changes++; [super setNeedsLayout]; }
@end
/* the image is red, the title blue */
static void sides(UIButton *b, BOOL imageFirst, const char *what) {
    span image = columns(b, 0), title = columns(b, 2);
    CHECK(image.to >= image.from && title.to >= title.from && (imageFirst ? image.to < title.from : title.to < image.from),
          "%s: the image is on the %s (image %d-%d, title %d-%d)", what, imageFirst ? "left" : "right", image.from, image.to, title.from, title.to);
}
static void buttons(void) {
    const UISemanticContentAttribute ltr = UISemanticContentAttributeForceLeftToRight, rtl = UISemanticContentAttributeForceRightToLeft;
    UIButton *b = [UIButton buttonWithType:UIButtonTypeCustom];
    b.frame = CGRectMake(0, 0, 200, 44);
    [b setImage:red_square(16) forState:UIControlStateNormal]; [b setTitle:@"Title" forState:UIControlStateNormal]; [b setTitleColor:UIColor.blueColor forState:UIControlStateNormal];
    b.semanticContentAttribute = ltr; sides(b, YES, "plain, left to right");
    span centre = columns(b, 0);
    b.semanticContentAttribute = rtl; sides(b, NO, "plain, right to left");
    CHECK(centre.from > 40 && columns(b, 2).from > 40, "both are centred");
    b.contentHorizontalAlignment = UIControlContentHorizontalAlignmentLeading;
    CHECK(columns(b, 0).to >= 198, "leading is the right edge from right to left (%d)", columns(b, 0).to);
    b.contentHorizontalAlignment = UIControlContentHorizontalAlignmentLeft; b.semanticContentAttribute = ltr;
    CHECK(columns(b, 0).from <= 1, "content aligned left starts at the edge (%d)", columns(b, 0).from);
    b.contentHorizontalAlignment = UIControlContentHorizontalAlignmentTrailing;
    CHECK(columns(b, 2).to >= 196, "trailing content ends at the other (%d)", columns(b, 2).to);
    [b setImage:nil forState:UIControlStateNormal]; b.semanticContentAttribute = rtl;
    CHECK(columns(b, 2).from <= 3, "a title alone is aligned the same way (%d)", columns(b, 2).from);

    Laid *moved = [Laid buttonWithType:UIButtonTypeCustom];
    int was = moved.changes; moved.contentHorizontalAlignment = UIControlContentHorizontalAlignmentLeft;
    CHECK(moved.changes > was, "a new alignment is laid out");

    UIButtonConfiguration *c = [UIButtonConfiguration plainButtonConfiguration];
    c.image = red_square(16); c.title = @"Title"; c.baseForegroundColor = UIColor.blueColor; c.imagePadding = 8;
    c.contentInsets = NSDirectionalEdgeInsetsMake(4, 40, 4, 10);
    b = [UIButton buttonWithConfiguration:c primaryAction:nil];
    CGSize size = b.intrinsicContentSize; b.frame = CGRectMake(0, 0, ceil(size.width), 44);
    b.semanticContentAttribute = ltr; sides(b, YES, "leading image, left to right");
    CHECK(abs(columns(b, 0).from - 40) <= 1, "the leading inset is on the left (%d)", columns(b, 0).from);
    b.semanticContentAttribute = rtl; sides(b, NO, "leading image, right to left");
    CHECK(abs((int)b.bounds.size.width - 1 - columns(b, 0).to - 40) <= 1, "the leading inset is on the right (%d of %d)", columns(b, 0).to, (int)b.bounds.size.width);
    c.imagePlacement = NSDirectionalRectEdgeTrailing; b.configuration = c; sides(b, YES, "trailing image, right to left");
    b.semanticContentAttribute = ltr; sides(b, NO, "trailing image, left to right");

    /* Tab buttons take their enabled state and accessibility properties from the item. */
    UITabBar *bar = [[UITabBar alloc] initWithFrame:CGRectMake(0, 0, 390, 62)];
    UITabBarItem *home = [[UITabBarItem alloc] initWithTitle:@"Home" image:nil tag:0];
    UITabBarItem *mail = [[UITabBarItem alloc] initWithTitle:@"Mail" image:nil tag:1];
    mail.enabled = NO;
    bar.items = @[home, mail]; bar.selectedItem = home;
    [bar layoutIfNeeded];
    UIControl *button = (UIControl *)[bar hitTest:CGPointMake(280, 24) withEvent:nil];
    CHECK([button isKindOfClass:UIControl.class] && !button.enabled, "a disabled tab stays dimmed");
    if (![button isKindOfClass:UIControl.class]) return;
    NSSet *touches = [NSSet setWithObject:[Tap new]];
    [button touchesBegan:touches withEvent:nil];
    CHECK(!button.tracking && !button.highlighted, "a disabled tab ignores a press");
    mail.enabled = YES; [bar layoutIfNeeded];
    [button touchesBegan:touches withEvent:nil];
    CHECK(button.tracking && button.highlighted, "the same tab tracks once enabled");
    [button touchesCancelled:touches withEvent:nil];
    CHECK(!button.tracking && !button.highlighted && bar.selectedItem == home, "cancelling the press leaves the selection alone");
    mail.accessibilityLabel = @"Messages"; mail.accessibilityValue = @"None unread";
    CHECK([button.accessibilityLabel isEqual:@"Messages"] && [button.accessibilityValue isEqual:@"None unread"],
          "tab item accessibility overrides reach the existing button");

    __block int releases = 0;
    [button addAction:[UIAction actionWithHandler:^(UIAction *a) { releases++; }] forControlEvents:UIControlEventTouchUpInside];
    [button touchesBegan:touches withEvent:nil];
    bar.items = @[home, mail]; [bar layoutIfNeeded];
    CHECK(button.tracking, "refreshing the same items preserves a press");
    UITabBarItem *other = [[UITabBarItem alloc] initWithTitle:@"Other" image:nil tag:2];
    bar.items = @[home, other]; [bar layoutIfNeeded];
    [button touchesEnded:touches withEvent:nil];
    CHECK(!releases && !button.highlighted, "a replacement tab never receives the previous tab's release");
    [button touchesBegan:touches withEvent:nil];
    other.enabled = NO; [bar layoutIfNeeded];
    other.enabled = YES; [bar layoutIfNeeded];
    [button touchesEnded:touches withEvent:nil];
    CHECK(!releases, "re-enabling a tab does not revive its cancelled press");
    [button touchesBegan:touches withEvent:nil];
    [button touchesEnded:touches withEvent:nil];
    CHECK(releases == 1, "a fresh press on the replacement fires once");
}

static void directions(void) {
    UIImageView *v = [[UIImageView alloc] initWithFrame:CGRectMake(0, 0, 40, 40)];
    v.tintColor = UIColor.redColor;
    v.image = [UIImage systemImageNamed:@"chevron.forward"];
    v.semanticContentAttribute = UISemanticContentAttributeForceLeftToRight;
    CHECK(columns(v, 0).middle > 20, "forward points right in a left-to-right view");
    v.semanticContentAttribute = UISemanticContentAttributeForceRightToLeft;
    int tip = columns(v, 0).middle;
    CHECK(tip >= 0 && tip < 20, "the same image points left in a right-to-left view");
    v.image = [UIImage systemImageNamed:@"chevron.right"];
    CHECK(columns(v, 0).middle > 20, "right still points right");
}

static void progress(void) {
    for (int images = 0; images < 2; images++) {
        UIProgressView *p = [[UIProgressView alloc] initWithProgressViewStyle:UIProgressViewStyleDefault];
        p.frame = CGRectMake(0, 0, 200, 8); p.progress = .25; p.progressTintColor = UIColor.redColor; p.trackTintColor = UIColor.whiteColor;
        if (images) p.progressImage = red_square(8);
        p.semanticContentAttribute = UISemanticContentAttributeForceLeftToRight;
        span s = columns(p, 0);
        CHECK(s.from <= 2 && abs(s.to - 49) <= 2, "a quarter of the progress is on the left (%d-%d)", s.from, s.to);
        p.semanticContentAttribute = UISemanticContentAttributeForceRightToLeft;
        s = columns(p, 0);
        CHECK(abs(s.from - 150) <= 2 && s.to >= 197, "and from right to left on the right (%d-%d)", s.from, s.to);
    }
}

static void steppers(void) {
    UIStepper *s = [UIStepper new];
    s.value = s.maximumValue;
    const int scale = 3;
    CGContextRef c = bitmap(s, scale);
    int w = (int)CGBitmapContextGetWidth(c), h = (int)CGBitmapContextGetHeight(c);
    const unsigned char *row = (const unsigned char *)CGBitmapContextGetData(c) + h / 2 * w * 4;
    int x = 3 * w / 4, armX = x + 4 * scale;
    int centre = row[4 * x + 3], arm = row[4 * armX + 3], track = row[4 * (x + 8 * scale) + 3];
    CHECK(arm > track && arm < 255 && centre == arm, "the disabled plus has uniform opacity (centre %d, arm %d, track %d)", centre, arm, track);
    BOOL smooth = NO;
    for (int dy = -2 * scale; dy <= 2 * scale; dy++) {
        int edge = row[4 * (dy * w + armX) + 3];
        if (edge > track && edge < arm) smooth = YES;
    }
    CHECK(smooth, "a fractional stroke extends into the neighbouring pixel");
    CGContextRelease(c);
}

/* counts how often its size is asked for anew */
@interface Sized : UISegmentedControl @property (nonatomic) int changes; @end
@implementation Sized
- (void)invalidateIntrinsicContentSize { _changes++; [super invalidateIntrinsicContentSize]; }
@end
static void segments(void) {
    UISegmentedControl *s = [[UISegmentedControl alloc] initWithItems:@[@"A", @"B", @"C"]];
    CGFloat narrow = s.intrinsicContentSize.width;
    [s setTitle:@"A much longer title" forSegmentAtIndex:0];
    CHECK(s.intrinsicContentSize.width > narrow + 100, "a longer title makes the control wider");
    [s setTitle:@"A" forSegmentAtIndex:0];
    CHECK(s.intrinsicContentSize.width == narrow, "and the old one as wide as before");
    [s setWidth:120 forSegmentAtIndex:1];
    CGFloat wide = s.intrinsicContentSize.width;
    CHECK(wide > 120 && wide < 120 + narrow, "a segment's width counts (%g)", wide);
    [s setEnabled:NO forSegmentAtIndex:1];
    s.selectedSegmentIndex = 2;
    [s insertSegmentWithTitle:@"0" atIndex:0 animated:NO];
    CHECK(s.selectedSegmentIndex == 3, "the selection follows its segment");
    CHECK([s widthForSegmentAtIndex:2] == 120 && [s widthForSegmentAtIndex:1] == 0, "an inserted segment moves the widths along");
    CHECK(![s isEnabledForSegmentAtIndex:2] && [s isEnabledForSegmentAtIndex:1], "and the disabled segments");
    [s removeSegmentAtIndex:0 animated:NO];
    CHECK(s.selectedSegmentIndex == 2, "the selection moves back");
    CHECK([s widthForSegmentAtIndex:1] == 120 && ![s isEnabledForSegmentAtIndex:1] && [s isEnabledForSegmentAtIndex:2], "a removed one moves them back");
    [s setWidth:0 forSegmentAtIndex:1];
    CHECK(s.intrinsicContentSize.width == narrow, "width 0 is automatic again");
    [s removeSegmentAtIndex:1 animated:NO];
    CHECK([s isEnabledForSegmentAtIndex:0] && [s isEnabledForSegmentAtIndex:1], "a removed segment takes its state with it");

    Sized *z = [[Sized alloc] initWithItems:@[@"A", @"B"]];
    int was = z.changes; [z setTitle:@"Longer" forSegmentAtIndex:0]; CHECK(z.changes > was, "a new title is laid out");
    was = z.changes; [z setImage:red_square(16) forSegmentAtIndex:0]; CHECK(z.changes > was, "a new image too");
    was = z.changes; [z setWidth:90 forSegmentAtIndex:0]; CHECK(z.changes > was, "and a new width");

    s = [[UISegmentedControl alloc] initWithItems:@[@"A", @"Wide title"]];
    s.frame = CGRectMake(0, 0, 300, 32); s.apportionsSegmentWidthsByContent = YES; s.selectedSegmentIndex = 1; [s layoutIfNeeded];
    CGFloat thumb = s.subviews.firstObject.frame.size.width;
    [s setTitleTextAttributes:@{ NSFontAttributeName: [UIFont systemFontOfSize:30] } forState:UIControlStateNormal]; [s layoutIfNeeded];
    CHECK(s.subviews.firstObject.frame.size.width > thumb + 5, "a larger font moves the selection with its segment (%g, was %g)", s.subviews.firstObject.frame.size.width, thumb);

    __block NSInteger seen = -2, count = 0, ran = 0;
    UISegmentedControl *m = [[UISegmentedControl alloc] initWithFrame:CGRectMake(0, 0, 300, 32) actions:@[
        [UIAction actionWithTitle:@"A" image:nil identifier:nil handler:^(UIAction *a) { ran = 1; }],
        [UIAction actionWithTitle:@"B" image:nil identifier:nil handler:^(UIAction *a) { ran = 2; }] ]];
    m.frame = CGRectMake(0, 0, 300, 32); m.momentary = YES;
    [m addAction:[UIAction actionWithHandler:^(UIAction *a) { seen = ((UISegmentedControl *)a.sender).selectedSegmentIndex; count++; }] forControlEvents:UIControlEventValueChanged];
    tap(m, 225);
    CHECK(seen == 1 && ran == 2, "a momentary control reports the tapped segment (%ld) and runs its action (%ld)", (long)seen, (long)ran);
    tap(m, 225);
    CHECK(count == 2, "each time it is tapped");
    CHECK(m.selectedSegmentIndex == UISegmentedControlNoSegment, "a momentary tap leaves no selection");
    [m setEnabled:NO forSegmentAtIndex:0]; tap(m, 75);
    CHECK(count == 2 && ran == 2, "but not for a disabled segment");
}

API_AVAILABLE(ios(26.0))
static void slider_return(void) {
    UISlider *s = [[UISlider alloc] initWithFrame:CGRectMake(0, 0, 237, 34)];
    s.semanticContentAttribute = UISemanticContentAttributeForceLeftToRight;
    s.continuous = NO;
    __block int changes = 0;
    [s addAction:[UIAction actionWithHandler:^(UIAction *a) { changes++; }] forControlEvents:UIControlEventValueChanged];
    for (int mode = 0; mode < 3; mode++) {
        UISliderTrackConfiguration *c = [UISliderTrackConfiguration configurationWithNumberOfTicks:mode == 0 ? 3 : 0];
        if (mode == 1) c.minimumEnabledValue = .25;
        s.trackConfiguration = c;
        s.value = .1f;
        changes = 0;
        CGRect thumb = [s thumbRectForBounds:s.bounds trackRect:[s trackRectForBounds:s.bounds] value:s.value];
        CGPoint start = CGPointMake(CGRectGetMidX(thumb), CGRectGetMidY(thumb));
        Tap *t = [Tap new]; t.at = start;
        CHECK([s beginTrackingWithTouch:t withEvent:nil], "grab the slider thumb");
        [s continueTrackingWithTouch:t withEvent:nil];
        CHECK(s.value == .1f, "a stationary touch preserves the programmatic value");
        t.at = CGPointMake(start.x + 100, start.y);
        [s continueTrackingWithTouch:t withEvent:nil];
        CHECK(s.value > .4f, "drag the thumb away from its start");
        t.at = start;
        [s continueTrackingWithTouch:t withEvent:nil];
        [s endTrackingWithTouch:t withEvent:nil];
        float expected = mode == 0 ? 0 : mode == 1 ? .25f : .1f;
        CHECK(s.value == expected && changes == (mode != 2), "return to the grab point with ticks, bounds or neither (mode %d, value %g, events %d)", mode, s.value, changes);
    }
}

/* The sheet may dim the page, but must leave its own tint setting alone. */
static void sheet_tint(void) {
    UIWindow *window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    UIViewController *page = [UIViewController new], *sheet = [UIViewController new];
    window.rootViewController = page;
    page.view.tintAdjustmentMode = UIViewTintAdjustmentModeDimmed;
    sheet.modalPresentationStyle = UIModalPresentationPageSheet;
    __block BOOL done = NO;
    [page presentViewController:sheet animated:NO completion:^{
        [sheet dismissViewControllerAnimated:NO completion:^{ done = YES; }];
    }];
    NSDate *end = [NSDate dateWithTimeIntervalSinceNow:2];
    while (!done && end.timeIntervalSinceNow > 0)
        [NSRunLoop.mainRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
    CHECK(done && page.view.tintAdjustmentMode == UIViewTintAdjustmentModeDimmed, "sheet dismissal preserves a dimmed presenter");
}

/* The first and last row of a view's bitmap with ink in it, from column `x` for `w` points: red, or any at all. */
static NSRange rows(UIView *v, int x, int w, BOOL red) {
    enum { scale = 3 };
    CGContextRef c = bitmap(v, scale);
    const unsigned char *px = CGBitmapContextGetData(c);
    size_t stride = CGBitmapContextGetBytesPerRow(c), from = NSNotFound, to = 0;
    for (size_t j = 0; j < CGBitmapContextGetHeight(c); j++) for (int i = x * scale; i < (x + w) * scale; i++) {
        const unsigned char *p = px + j * stride + i * 4;
        if (p[3] > 60 && (!red || (p[0] > 200 && p[1] < 60 && p[2] < 80))) { from = MIN(from, j); to = j + 1; break; }
    }
    CGContextRelease(c);
    return from == NSNotFound ? NSMakeRange(NSNotFound, 0) : NSMakeRange(from, to - from);
}

/* A large title and the view under it are whole at rest and go under the bar's row as the content scrolls. */
API_AVAILABLE(ios(26.0))
static void large_titles(void) {
    UIWindow *window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    UIViewController *home = [UIViewController new];
    UIScrollView *scroll = [UIScrollView new];
    scroll.contentSize = CGSizeMake(100, 3000);
    home.view = scroll; home.title = @"Happy pygmy"; home.navigationItem.largeTitleDisplayMode = UINavigationItemLargeTitleDisplayModeAlways;
    UINavigationController *nav = [[UINavigationController alloc] initWithRootViewController:home];
    UINavigationBar *bar = nav.navigationBar;
    bar.prefersLargeTitles = YES;
    window.rootViewController = nav; window.hidden = NO;
    for (int sub = 0; sub < 2; sub++) {
        if (sub) {
            UIView *red = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 140, 20)];
            red.backgroundColor = UIColor.redColor;
            home.navigationItem.largeSubtitleView = red;
        }
        [nav.view setNeedsLayout]; [window layoutIfNeeded];
        CGFloat top = scroll.adjustedContentInset.top;
        scroll.contentOffset = CGPointMake(0, -top);
        [nav.view setNeedsLayout]; [window layoutIfNeeded]; [bar layoutIfNeeded];
        CGFloat full = bar.bounds.size.height, row = full - 52 - 20 * sub;
        CHECK(row >= 44 && row <= 54, "the bar is a row and the large title (%g)", full);
        UILabel *title = nil;
        for (UIView *clip in bar.subviews) for (UIView *v in clip.subviews) if ([v.accessibilityIdentifier isEqual:@"nav-large-title"]) title = (UILabel *)v;
        NSRange own = rows(title, 0, 200, NO), shown = rows(bar, title.frame.origin.x, 200, NO);
        if (!sub) CHECK(own.length > 60 && shown.length == own.length, "the title's letters are whole (%lu of %lu px)", (unsigned long)shown.length, (unsigned long)own.length);
        else {
            shown = rows(bar, title.frame.origin.x + 2, 130, YES);
            CHECK(shown.length == 60, "and so is the view under them (%lu of 60 px)", (unsigned long)shown.length);
        }
        for (int left = 12; left >= 0; left -= 2) {
            scroll.contentOffset = CGPointMake(0, full - row - left - top);
            [bar layoutIfNeeded];
            CHECK(fabs(bar.bounds.size.height - row - left) < .01, "%d points of the large title are left (%g)", left, bar.bounds.size.height - row);
            if (sub) {
                shown = rows(bar, title.frame.origin.x + 2, 130, YES);
                CHECK(!shown.length || shown.location >= row * 3, "none of it is over the row (%lu px at %lu)", (unsigned long)shown.length, (unsigned long)shown.location);
            }
        }
        CHECK(title.superview.hidden, "and in the end nothing");
    }
    window.hidden = YES;
}

int main(void) {
    @autoreleasepool {
        labels(); lists(); buttons(); directions(); progress(); steppers(); segments(); sheet_tint();
        if (@available(iOS 26.0, *)) { slider_return(); large_titles(); }
        printf("uikit controls: %d/%d passed\n", checks - failures, checks);
    }
    return failures ? 1 : 0;
}
