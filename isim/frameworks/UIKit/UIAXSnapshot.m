/* Accessibility snapshot for XCUITest (script command "dump FILE"): the app's element tree, one element per
 * line, tab-separated:  depth  type  x  y  w  h  identifier  label  value  placeholder  flags
 * Frames are in screen points. Types follow XCUIElement.ElementType names (button, staticText, textField, ...),
 * derived from the view class and accessibility traits. Controls are leaves (their labels fold into the control's
 * label, as in the iOS accessibility tree). flags: e enabled, s selected, f has keyboard focus, h hittable,
 * y a system (SpringBoard) alert, b (the application row) in the background. The application row has a 12th field:
 * the device orientation (UIDeviceOrientation), which XCUIDevice.orientation reads.
 * The system keyboard's window holds a `keyboard` element with its keys (`key`, labelled like iOS: "q", "shift",
 * "delete", "more", "space"; the return key is a `button` "Return" titled by returnKeyType). */
#import "UIKitInputPrivate.h"

static NSString *esc(NSString *s) {
    if (!s) return @"";
    s = [s stringByReplacingOccurrencesOfString:@"\\" withString:@"\\\\"];
    s = [s stringByReplacingOccurrencesOfString:@"\t" withString:@"\\t"];
    s = [s stringByReplacingOccurrencesOfString:@"\n" withString:@"\\n"];
    return [s stringByReplacingOccurrencesOfString:@"\r" withString:@"\\r"];
}
static BOOL class_named_like(UIView *v, const char *frag) { return strstr(class_getName(object_getClass(v)), frag) != NULL; }

/* a key of the system keyboard (UIKeyboard.m: buttons with the keyboard-key trait, identifiers isim-kb-...):
   its iOS element type, identifier and label */
static BOOL keyboard_key(UIView *v, NSString **type, NSString **ident, NSString **label) {
    if (![v isKindOfClass:[UIButton class]] || !(v.accessibilityTraits & UIAccessibilityTraitKeyboardKey)) return NO;
    NSString *i = v.accessibilityIdentifier;
    if (![i hasPrefix:@"isim-kb-"]) return NO;
    NSString *k = [i substringFromIndex:8], *title = ((UIButton *)v).currentTitle ?: @"";
    /* iPad: a second shift and .?123 / ABC key (-right), the bottom row's emoji, mic and hide-keyboard keys */
    NSDictionary *named = @{ @"shift": @[@"shift", @"shift"], @"shift-right": @[@"shift", @"shift"], @"delete": @[@"delete", @"delete"],
                             @"123": @[@"more", @"numbers"], @"123-right": @[@"more", @"numbers"], @"abc": @[@"more", @"letters"],
                             @"abc-right": @[@"more", @"letters"], @"space": @[@"space", @"space"], @"dotcom": @[@".com", @".com"] };
    *type = @"key";
    if ([k isEqualToString:@"return"]) { *type = @"button"; *ident = @"Return"; *label = title.length ? title : @"return"; }
    else if ([k isEqualToString:@"globe"]) { *type = @"button"; *ident = @"Next keyboard"; *label = @"Next keyboard"; }
    else if ([k isEqualToString:@"emoji"]) { *type = @"button"; *ident = @"Emoji"; *label = @"Emoji"; }
    else if ([k isEqualToString:@"dictation"]) { *type = @"button"; *ident = @"Dictate"; *label = v.accessibilityLabel ?: @"Dictate"; }
    /* "Hide keyboard": the name iPad UI tests use for this key (app.keyboards.buttons["Hide keyboard"]) */
    else if ([k isEqualToString:@"dismiss"]) { *type = @"button"; *ident = @"Hide keyboard"; *label = @"Hide keyboard"; }
    else if (named[k]) { *ident = named[k][0]; *label = named[k][1]; }
    else { *ident = title; *label = title; }
    return YES;
}

static NSString *ax_type(UIView *v, BOOL *leaf) {
    *leaf = NO;
    UIResponder *nr = v.nextResponder;
    if ([nr isKindOfClass:[UIAlertController class]] && ((UIAlertController *)nr).view == v)
        return ((UIAlertController *)nr).preferredStyle == UIAlertControllerStyleAlert ? @"alert" : @"sheet";
    if ([v isKindOfClass:[UIWindow class]]) return @"window";
    if ([v isKindOfClass:[UITextField class]]) { *leaf = YES; return ((UITextField *)v).secureTextEntry ? @"secureTextField" : @"textField"; }
    if ([v isKindOfClass:[UITextView class]]) { *leaf = YES; return @"textView"; }
    if ([v isKindOfClass:[UISearchBar class]]) { *leaf = YES; return @"searchField"; }
    if ([v isKindOfClass:[UISwitch class]]) { *leaf = YES; return @"switch"; }
    if ([v isKindOfClass:[UISlider class]]) { *leaf = YES; return @"slider"; }
    if ([v isKindOfClass:[UIStepper class]]) { *leaf = YES; return @"stepper"; }
    if ([v isKindOfClass:[UISegmentedControl class]]) { *leaf = YES; return @"segmentedControl"; }
    if ([v isKindOfClass:[UIPageControl class]]) { *leaf = YES; return @"pageIndicator"; }
    if ([v isKindOfClass:[UIDatePicker class]]) { *leaf = YES; return @"datePicker"; }
    if ([v isKindOfClass:[UIPickerView class]]) { *leaf = YES; return @"picker"; }
    if ([v isKindOfClass:[UIActivityIndicatorView class]]) { *leaf = YES; return @"activityIndicator"; }
    if ([v isKindOfClass:[UIProgressView class]]) { *leaf = YES; return @"progressIndicator"; }
    /* SwiftUI list cells handle a whole-row press, but their switches and links are the elements. */
    if (class_named_like(v, "SUIListRow")) return @"cell";
    if ([v isKindOfClass:[UIButton class]] || (v.accessibilityTraits & UIAccessibilityTraitButton) || class_named_like(v, "SUIControl")) { *leaf = YES; return @"button"; }
    if ([v isKindOfClass:[UIControl class]]) { *leaf = YES; return @"button"; }
    if ([v isKindOfClass:[UILabel class]]) { *leaf = YES; return @"staticText"; }
    if ([v isKindOfClass:[UIImageView class]]) return @"image";
    if ([v isKindOfClass:[UINavigationBar class]] || class_named_like(v, "SUINavBar")) return @"navigationBar";
    if ([v isKindOfClass:[UITabBar class]] || class_named_like(v, "SUITabBar")) return @"tabBar";
    if ([v isKindOfClass:[UIToolbar class]]) return @"toolbar";
    if ([v isKindOfClass:[UITableViewCell class]] || [v isKindOfClass:[UICollectionViewCell class]]) return @"cell";
    if ([v isKindOfClass:[UITableView class]]) return @"table";
    if ([v isKindOfClass:[UICollectionView class]] || class_named_like(v, "SUIListScroll")) return @"collectionView";
    if ([v isKindOfClass:[UIScrollView class]]) return @"scrollView";
    return @"other";
}

/* Match the VoiceOver traversal, including when deriving a label from descendants. */
static BOOL ax_visible(UIView *v) {
    return !v.hidden && v.alpha > 0.01 && !v.accessibilityElementsHidden;
}

/* the texts a container's label is made of: its labels' text, or a subview's own accessibility label (an icon-only
   button's image keeps its title, as on iOS) */
static void collect_text(UIView *v, NSMutableArray *out) {
    if (!ax_visible(v)) return;
    if ([v isKindOfClass:[UILabel class]]) { NSString *t = v.accessibilityLabel.length ? v.accessibilityLabel : ((UILabel *)v).text; if (t.length) [out addObject:t]; return; }
    if (v.accessibilityLabel.length && ![v isKindOfClass:[UIControl class]]) { [out addObject:v.accessibilityLabel]; return; }
    for (UIView *s in v.subviews) collect_text(s, out);
}
static NSString *trimmed_nonempty(NSString *s) { return s.length ? s : nil; }

static BOOL focused_in(UIView *v) {
    UIResponder *fr = isim_ui_first_responder();
    return [fr isKindOfClass:[UIView class]] && ((UIView *)fr == v || [(UIView *)fr isDescendantOfView:v]);
}

/* A hit on an ancestor can represent a child, unless interaction was blocked
   on the way down. Keep actual hits from custom hitTest: implementations. */
static BOOL hit_interactive_ancestor(UIView *v, UIView *hit) {
    for (UIView *s = v.superview; s; s = s.superview) {
        if (!s.userInteractionEnabled) return NO;
        if (s == hit) return YES;
    }
    return NO;
}

static void emit(NSMutableString *out, UIView *v, int depth, CGRect screen) {
    if (!ax_visible(v)) return;
    CGRect r = [v convertRect:v.bounds toView:nil];
    UIWindow *w = [v isKindOfClass:[UIWindow class]] ? (UIWindow *)v : v.window;
    if (w && v != w) r.origin = CGPointMake(r.origin.x + w.frame.origin.x, r.origin.y + w.frame.origin.y);
    else if (w) r = w.frame;                                  /* a window: where it is on the screen (the keyboard's) */
    BOOL leaf = NO;
    NSString *type = ax_type(v, &leaf);
    NSString *ident = isim_ui_accessibility_identifier(v), *label = trimmed_nonempty(v.accessibilityLabel), *value = v.accessibilityValue, *placeholder = nil;
    BOOL enabled = v.userInteractionEnabled, selected = (v.accessibilityTraits & UIAccessibilityTraitSelected) != 0;
    if ([v isKindOfClass:[UIControl class]]) { enabled = enabled && ((UIControl *)v).enabled; selected = selected || ((UIControl *)v).selected; }
    if ([v isKindOfClass:[UILabel class]]) { label = label ?: ((UILabel *)v).text; }
    else if ([v isKindOfClass:[UIButton class]]) { UIButton *b = (UIButton *)v; label = label ?: trimmed_nonempty(b.currentTitle) ?: trimmed_nonempty(b.titleLabel.text); }
    else if ([v isKindOfClass:[UITextField class]]) {
        UITextField *f = (UITextField *)v;
        placeholder = f.placeholder;
        value = value ?: (f.secureTextEntry ? [@"" stringByPaddingToLength:f.text.length withString:@"•" startingAtIndex:0] : (f.text.length ? f.text : f.placeholder));
    } else if ([v isKindOfClass:[UITextView class]]) value = value ?: ((UITextView *)v).text;
    else if ([v isKindOfClass:[UISearchBar class]]) { UISearchBar *sb = (UISearchBar *)v; placeholder = sb.placeholder; value = value ?: (sb.text.length ? sb.text : sb.placeholder); }
    else if ([v isKindOfClass:[UISwitch class]]) value = value ?: (((UISwitch *)v).on ? @"1" : @"0");
    else if ([v isKindOfClass:[UISlider class]]) {
        UISlider *s = (UISlider *)v;
        double f = s.maximumValue > s.minimumValue ? (s.value - s.minimumValue) / (s.maximumValue - s.minimumValue) : 0;
        value = value ?: [NSString stringWithFormat:@"%d%%", (int)lround(f * 100)];
    } else if ([v isKindOfClass:[UIProgressView class]]) value = value ?: [NSString stringWithFormat:@"%d%%", (int)lround(((UIProgressView *)v).progress * 100)];
    else if ([v isKindOfClass:[UIPageControl class]]) value = value ?: [NSString stringWithFormat:@"page %ld of %ld", (long)((UIPageControl *)v).currentPage + 1, (long)((UIPageControl *)v).numberOfPages];
    else if ([v isKindOfClass:[UIStepper class]]) value = value ?: [NSString stringWithFormat:@"%g", ((UIStepper *)v).value];
    else if ([type isEqualToString:@"button"] && !label) {
        NSMutableArray *texts = [NSMutableArray array];
        for (UIView *s in v.subviews) collect_text(s, texts);
        label = texts.count ? [texts componentsJoinedByString:@", "] : nil;
    } else if ([type isEqualToString:@"alert"] || [type isEqualToString:@"sheet"]) {
        UIAlertController *ac = (UIAlertController *)v.nextResponder;
        label = label ?: ac.title; ident = ident ?: ac.title; value = value ?: ac.message;
    } else if ([type isEqualToString:@"navigationBar"]) {
        NSString *title = [v isKindOfClass:[UINavigationBar class]] ? ((UINavigationBar *)v).topItem.title : nil;
        if (!title) {
            for (UIView *s in v.subviews) {
                if (![s isKindOfClass:[UILabel class]] || !ax_visible(s)) continue;
                title = trimmed_nonempty(((UILabel *)s).text);
                if (title) break;
            }
        }
        ident = ident ?: title; label = label ?: title;              /* like iOS: the bar is identified by its title */
    }
    NSString *kt = nil, *ki = nil, *kl = nil;
    if (keyboard_key(v, &kt, &ki, &kl)) { type = kt; ident = ki; label = kl; }
    BOOL systemAlert = NO;
    if ([type isEqualToString:@"alert"] || [type isEqualToString:@"sheet"]) systemAlert = [(UIAlertController *)v.nextResponder _isim_isSystemAlert];
    if (![value isKindOfClass:[NSString class]]) value = value ? [NSString stringWithFormat:@"%@", value] : nil;
    BOOL focused = focused_in(v);
    CGPoint c = CGPointMake(CGRectGetMidX(r), CGRectGetMidY(r));
    BOOL hittable = NO;
    if (w && CGRectContainsPoint(screen, c) && enabled) {
        UIView *hit = [w hitTest:[w convertPoint:CGPointMake(c.x - w.frame.origin.x, c.y - w.frame.origin.y) fromView:nil] withEvent:nil];
        hittable = hit && (hit == v || [hit isDescendantOfView:v] || hit_interactive_ancestor(v, hit));
    }
    [out appendFormat:@"%d\t%@\t%g\t%g\t%g\t%g\t%@\t%@\t%@\t%@\t%@%@%@%@%@\n", depth, type, r.origin.x, r.origin.y, r.size.width, r.size.height,
        esc(ident), esc(label), esc(value), esc(placeholder), enabled ? @"e" : @"", selected ? @"s" : @"", focused ? @"f" : @"", hittable ? @"h" : @"",
        systemAlert ? @"y" : @""];
    if (v == w && class_named_like(v, "IsimKeyboardWindow")) {        /* the system keyboard: a keyboard element with its keys */
        [out appendFormat:@"%d\tkeyboard\t%g\t%g\t%g\t%g\t\t\t\t\te%@\n", depth + 1, r.origin.x, r.origin.y, r.size.width, r.size.height, hittable ? @"h" : @""];
        for (UIView *s in v.subviews) emit(out, s, depth + 2, screen);
        return;
    }
    if ([v isKindOfClass:[UISegmentedControl class]]) {                /* segments are buttons */
        UISegmentedControl *sc = (UISegmentedControl *)v;
        NSInteger n = sc.numberOfSegments;
        for (NSInteger i = 0; i < n; i++) {
            CGRect s = [sc convertRect:[sc _segmentRect:(NSUInteger)i] toView:nil];
            if (w) s = CGRectOffset(s, w.frame.origin.x, w.frame.origin.y);
            BOOL on = enabled && [sc isEnabledForSegmentAtIndex:(NSUInteger)i];
            NSString *name = [sc titleForSegmentAtIndex:(NSUInteger)i] ?: [sc imageForSegmentAtIndex:(NSUInteger)i].accessibilityLabel;
            [out appendFormat:@"%d\tbutton\t%g\t%g\t%g\t%g\t\t%@\t\t\t%@%@%@\n", depth + 1, s.origin.x, s.origin.y, s.size.width, s.size.height,
                esc(name), on ? @"e" : @"", sc.selectedSegmentIndex == i && !sc.momentary ? @"s" : @"", on && hittable ? @"h" : @""];
        }
    }
    if (leaf) return;
    for (UIView *s in v.subviews) emit(out, s, depth + 1, screen);
}

void isim_ui_write_ax_snapshot(const char *path) {
    UIApplication *app = UIApplication.sharedApplication;
    NSBundle *b = NSBundle.mainBundle;
    const struct isim_device *d = isim_ui_device();
    NSString *name = [b objectForInfoDictionaryKey:@"CFBundleDisplayName"] ?: [b objectForInfoDictionaryKey:@"CFBundleName"] ?: @"";
    CGRect screen = UIScreen.mainScreen.bounds;
    NSMutableString *out = [NSMutableString string];
    [out appendFormat:@"0\tapplication\t0\t0\t%g\t%g\t%@\t%@\t\t\te%@%@\t%ld\n", screen.size.width, screen.size.height,
        esc(b.bundleIdentifier), esc(name), app.applicationState == UIApplicationStateActive ? @"h" : @"",
        app.applicationState == UIApplicationStateBackground ? @"b" : @"", (long)UIDevice.currentDevice.orientation];
    (void)d;
    NSArray *ws = [app.windows sortedArrayUsingComparator:^NSComparisonResult(UIWindow *a, UIWindow *c) {
        return a.windowLevel < c.windowLevel ? NSOrderedAscending : a.windowLevel > c.windowLevel ? NSOrderedDescending : NSOrderedSame; }];
    for (UIWindow *w in ws) if (!w.hidden) emit(out, w, 1, screen);
    NSString *tmp = [NSString stringWithFormat:@"%s.tmp", path];
    [out writeToFile:tmp atomically:NO encoding:NSUTF8StringEncoding error:nil];
    rename(tmp.UTF8String, path);
}
