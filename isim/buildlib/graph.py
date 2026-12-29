"""isim's build graph: the host runtime (Linux ELF), the iOS-simulator SDK (headers, .tbd stubs, Mach-O frameworks),
Swift (swift.py) and the apps (apps.py). Every path is relative to the isim directory, where Ninja runs."""
import glob
import os
import shlex
import shutil
import subprocess

from . import act, apps, icons, swift
from .ninja import Ninja

OUT = "out"
SDK = "out/sdk"
FW = f"{SDK}/System/Library/Frameworks"
MINOS = "15.0"
# warnings are errors (issue #40); deprecations stay warnings. ISIM_WERROR=0 builds with a compiler that warns more
WERROR = os.environ.get("ISIM_WERROR", "1") != "0"
C_WERROR = ["-Werror", "-Wno-error=deprecated-declarations"] if WERROR else []


class Ctx:
    def __init__(self, root):
        self.root = root
        self.repo = os.path.dirname(root)
        self.tp = "../third_party"
        self.n = Ninja()
        self.cc = os.environ.get("CLANG", "clang")
        self.cxx = os.environ.get("CLANGXX", "clang++")
        self.ld = os.environ.get("LD64", "ld64.lld")
        self.ar = os.environ.get("LLVM_AR", "llvm-ar")
        self.notes = []                                  # parts left out, reported before the build
        self.header_stamps = []                          # sync stamps of SDK headers (order-only for guest compiles)
        self.fw_header_stamp = {}

    def act(self, *args):
        return ["python3", "buildlib/act.py", *map(str, args)]

    def glob(self, pattern):
        return sorted(glob.glob(pattern, root_dir=self.root, recursive=True))

    def compile(self, src, obj, cmd, desc=None, implicit=(), order_only=(), reldeps=False):
        """a C/ObjC/C++ compile edge (clang dependency file: -MD, with the system headers, as the SDK's are included
        through -isystem / -iframework; -MMD left them out, so header changes rebuilt nothing, issue #608)"""
        cmd = list(cmd) + ["-MD", "-MF", f"{obj}.d", "-c", src, "-o", obj]
        if reldeps:                                    # isim cc names the SDK by its absolute path (act.py reldeps)
            cmd = self.act("reldeps", f"{obj}.d", "--") + cmd
        return self.n.build(obj, cmd, inputs=[src],
                            implicit=implicit, order_only=list(order_only), desc=desc or f"CC {src}", rule="cc")[0]

    def sync(self, stamp, spec, desc, implicit=()):
        """mirror files (act.py sync); every destination is an output, so Ninja knows which edge makes it"""
        mapping, _ = act.parse_sync(spec)              # (generation runs in the isim directory)
        outs, ins = list(mapping), list(mapping.values())
        self.n.build([stamp] + outs, self.act("sync", stamp, *spec), inputs=ins, implicit=implicit, desc=desc)
        return stamp


def pkg(*mods, flags="--cflags --libs"):
    try:
        r = subprocess.run(["pkg-config", *flags.split(), *mods], capture_output=True, text=True)
    except OSError:
        return None
    return shlex.split(r.stdout) if r.returncode == 0 else None


def host_runtime(c):
    """isim-runtime (the loader and every host library) and the optional WebKitGTK helper"""
    n = c.n
    mods = "sdl3 cairo pangocairo pangoft2 fontconfig librsvg-2.0 gdk-pixbuf-2.0"
    cflags, libs = pkg(*mods.split(), flags="--cflags"), pkg(*mods.split(), flags="--libs")
    if cflags is None or libs is None:
        raise SystemExit(f"build.py: pkg-config cannot find {mods} (see the README for the packages)")
    objs = [c.compile(s, f"{OUT}/obj/host/{os.path.basename(s)}.o",
                      [c.cc, "-O2", "-g", "-Wall", "-Wextra", "-Wno-unused-parameter", *C_WERROR, "-std=gnu11", *cflags])
            for s in host_sources(c)]
    n.build(f"{OUT}/bin/isim-runtime", [c.cc, "-o", f"{OUT}/bin/isim-runtime", *objs, *libs, "-lm", "-lpthread", "-ldl"],
            inputs=objs, desc="LINK isim-runtime")
    targets = [f"{OUT}/bin/isim-runtime"]
    web = pkg("webkitgtk-6.0", "gtk4")
    if web is not None and shutil.which("gtk4-broadwayd"):
        o = c.compile("runtime/isim-webkit.c", f"{OUT}/obj/host/isim-webkit.o",
                      [c.cc, "-O2", "-g", "-Wall", "-Wno-unused-parameter", *C_WERROR, "-std=gnu11", *pkg("webkitgtk-6.0", "gtk4", flags="--cflags")])
        targets += n.build(f"{OUT}/bin/isim-webkit", [c.cc, "-o", f"{OUT}/bin/isim-webkit", o, *pkg("webkitgtk-6.0", "gtk4", flags="--libs")],
                           inputs=[o], desc="LINK isim-webkit")
    else:
        c.notes.append("web engine helper: skipped (needs webkitgtk-6.0 and gtk4-broadwayd; WKWebView shows a placeholder)")
        try:
            os.remove(os.path.join(c.root, OUT, "bin", "isim-webkit"))
        except OSError:
            pass
    # isim's UI fonts (fonts/, OFL): the runtime registers ../share/fonts, so text renders the same everywhere
    spec = []
    for f in c.glob("fonts/*.ttf") + c.glob("fonts/LICENSE*"):
        spec += ["--file", f, f"{OUT}/share/fonts/{os.path.basename(f)}"]
    targets.append(c.sync(f"{OUT}/stamps/fonts", spec, "fonts"))
    # the app icon (icons/, README there): hicolor PNGs for the desktop entry (isim desktop install) and the window icon
    srcs = ["icons/isim.svg", "icons/isim-small.svg"]
    targets += n.build(icons.outputs(f"{OUT}/share/icons/hicolor"),
                       ["python3", "buildlib/icons.py", *srcs, f"{OUT}/share/icons/hicolor"],
                       inputs=srcs, implicit=["buildlib/icons.py"], desc="ICONS")
    n.phony("runtime", targets)


def host_sources(c):
    """the runtime's translation units (release packaging builds the same list)"""
    return [s for s in c.glob("runtime/*.c") if os.path.basename(s) != "isim-webkit.c"]


def sdk_headers(c):
    """SDK/usr/include: isim's headers plus libc++'s (llvmorg-22.1.8, configured for isim)"""
    spec = ["--tree", "sdk-src/usr/include", f"{SDK}/usr/include", "--file", "sdk-src/SDKSettings.json", f"{SDK}/SDKSettings.json"]
    # Khronos C headers, independent of the host ABI.
    for directory in ("KHR", "GLES", "GLES2", "GLES3"):
        spec += ["--tree", f"/usr/include/{directory}", f"{SDK}/usr/include/{directory}"]
    L = f"{c.tp}/llvm-project"
    if os.path.isdir(os.path.join(c.root, L, "libcxx/include")):
        v1 = f"{SDK}/usr/include/c++/v1"
        # libc++ as Clang modules (Swift's `import CxxStdlib`): its module map, with the config site entry CMake adds;
        # the "only supports Clang 20 and later" warning stays quiet in Swift's importer (Swift 6.2 imports with its
        # clang 17), not for C/C++ compiled with the host clang
        gen = f"{OUT}/gen/libcxx"
        mm = open(os.path.join(c.root, L, "libcxx/include/module.modulemap.in")).read()
        act.write_if_changed(os.path.join(c.root, gen, "module.modulemap"),
                             mm.replace("@LIBCXX_CONFIG_SITE_MODULE_ENTRY@", 'textual header "__config_site"'))
        ch = open(os.path.join(c.root, L, "libcxx/include/__configuration/compiler.h")).read()
        old = "#    if _LIBCPP_CLANG_VER < 2001\n"
        assert old in ch, "libc++ __configuration/compiler.h: the Clang version check changed"
        act.write_if_changed(os.path.join(c.root, gen, "compiler.h"), ch.replace(old, "#    if _LIBCPP_CLANG_VER < 2001 && !defined(__swift__)\n"))
        spec += ["--tree", f"{L}/libcxx/include", v1, "--exclude", "*.in", "--exclude", "CMakeLists.txt",
                 "--exclude", "__configuration/compiler.h",
                 "--file", f"{gen}/module.modulemap", f"{v1}/module.modulemap",
                 "--file", f"{gen}/compiler.h", f"{v1}/__configuration/compiler.h",
                 "--file", "sdk-src/libcxx/__config_site", f"{v1}/__config_site",
                 "--file", f"{L}/libcxx/vendor/llvm/default_assertion_handler.in", f"{v1}/__assertion_handler"]
        for h in c.glob(f"{L}/libcxxabi/include/*.h"):
            spec += ["--file", h, f"{v1}/{os.path.basename(h)}"]
    else:
        c.notes.append("libc++ headers: skipped (third_party/llvm-project missing; run build.py fetch)")
    # the sync of usr/include owns the whole tree, so the c++/v1 tree is part of the same edge
    c.header_stamps.append(c.sync(f"{OUT}/stamps/headers-usr-include", spec, "SDK headers"))
    # Metal on the CPU (issue #328): isim's metal_stdlib for translated kernels, and the headers .metal files see while
    # tools/mslc.py preprocesses them
    c.header_stamps.append(c.sync(f"{OUT}/stamps/headers-metal", ["--tree", "sdk-src/metal/include", f"{SDK}/usr/lib/isim/metal/include",
                                                                  "--tree", "sdk-src/metal/msl", f"{SDK}/usr/lib/isim/metal/msl"],
                                  "Metal shading language headers"))
    # stubs for the host libraries, generated from the runtime's export tables
    tbds = []
    for name, lib in (("libSystem", "/usr/lib/libSystem.B.dylib"), ("libobjc", "/usr/lib/libobjc.A.dylib"),
                      ("libiconv", "/usr/lib/libSystem.B.dylib"),
                      ("libisim_host", "/usr/lib/libisim_host.dylib"), ("libsqlite3", "/usr/lib/libsqlite3.dylib"),
                      ("libz", "/usr/lib/libz.1.dylib"), ("libcompression", "/usr/lib/libcompression.dylib"),
                      ("libisim_gles", "/usr/lib/libisim_gles.dylib"), ("libisim_jsc", "/usr/lib/libisim_jsc.dylib")):
        tbds += c.n.build(f"{SDK}/usr/lib/{name}.tbd", c.act("tbd", f"{OUT}/bin/isim-runtime", lib, f"{SDK}/usr/lib/{name}.tbd"),
                          implicit=[f"{OUT}/bin/isim-runtime"], desc=f"TBD {name}")
    c.n.phony("tbds", tbds)


def _newlapack_aliases():
    """-alias flags binding Accelerate's ACCELERATE_NEW_LAPACK symbols (<name>$NEWLAPACK) to the classic functions
    (data/newlapack-symbols.txt, written by tools/newlapack-headers.py)"""
    out = []
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "data", "newlapack-symbols.txt")) as f:
        for line in f:
            if line.strip() and not line.startswith("#"):
                old, new = line.split()
                out += f" -alias _{old} _{new}".split()
    return " ".join(out)


FRAMEWORKS = [  # name, link arguments (frameworks build in this order; each links against the ones before it)
    ("CoreFoundation", "-reexport_framework Foundation"),
    # vecLib's BLAS, LAPACK, vDSP and vForce, and vImage, in C (frameworks/Accelerate); vImage's Core Foundation and
    # Core Graphics calls resolve at load time (flat lookup: CoreGraphics builds after it)
    ("Accelerate", "-U _CFRetain -U _CFRelease -U _CFEqual -U _CFDataGetBytePtr -U _CFDataGetLength -U _CGColorSpaceCreateDeviceGray -U _CGColorSpaceCreateDeviceRGB -U _CGColorSpaceGetNumberOfComponents -U _CGColorSpaceRelease -U _CGColorSpaceRetain -U _CGDataProviderCopyData -U _CGDataProviderCreateWithData -U _CGDataProviderRelease -U _CGImageCreate -U _CGImageGetBitmapInfo -U _CGImageGetBitsPerComponent -U _CGImageGetBitsPerPixel -U _CGImageGetBytesPerRow -U _CGImageGetColorSpace -U _CGImageGetDataProvider -U _CGImageGetDecode -U _CGImageGetHeight -U _CGImageGetRenderingIntent -U _CGImageGetWidth -U _isim_cg_obj_new -U _CGColorSpaceCreateWithICCData -U _CFDataCreate " + _newlapack_aliases()),
    # CoreGraphics sits below Foundation: the CF strings/data/collections it uses resolve at load time (flat lookup)
    ("CoreGraphics", "-lisim_host -U ___CFConstantStringClassReference -U _CFDataCreate -U _CFDataGetBytePtr "
                     "-U _CFDataGetLength -U _CFDataAppendBytes -U _CFArrayGetCount -U _CFArrayGetValueAtIndex "
                     "-U _CFDictionaryGetValue -U _CFRetain -U _CFRelease "
                     "-U _CFStringCreateWithBytes -U _CFStringCreateWithCString "
                     "-U _CFDateCreate -U _CFArrayCreate -U _CFArrayCreateMutable -U _CFArrayAppendValue "
                     "-U _CFDictionaryCreateMutable -U _CFDictionarySetValue -U _CFNumberCreate -U _CFNumberGetValue "
                     "-U _CFStringGetCString -U _CFStringGetLength -U _CFStringGetMaximumSizeForEncoding "
                     "-U _CFURLGetString -U _CFGetTypeID -U _CFStringGetTypeID -U _CFArrayGetTypeID -U _CFDataGetTypeID "
                     "-U _CFDictionaryGetTypeID -U _CFNumberGetTypeID -U _kCFTypeDictionaryKeyCallBacks "
                     "-U _kCFTypeDictionaryValueCallBacks -U _kCFTypeArrayCallBacks -lz"),
    ("Foundation", "-framework CoreGraphics -lisim_host -lcompression"),
    ("CoreText", "-framework Foundation -framework CoreGraphics -lisim_host"),
    ("UIKit", "-framework Foundation -framework CoreGraphics -lisim_host"),
    ("OpenGLES", "-framework Foundation -framework UIKit -framework CoreGraphics -reexport-lisim_gles"),
    ("ImageIO", "-framework Foundation -framework CoreGraphics -lisim_host"),
    ("Metal", "-framework Foundation -lisim_host"),   # issue #328: Metal on the CPU (kernels from tools/mslc.py)
    # issue #365: on the CPU, after Metal: MPS kernels add blocks to isim's command buffers
    ("MetalPerformanceShaders", "-framework Foundation -framework Metal -framework CoreGraphics -framework Accelerate"),
    ("MetalPerformanceShadersGraph", "-framework Foundation -framework Metal -framework MetalPerformanceShaders -framework Accelerate"),
    ("MetalFX", "-framework Foundation -framework Metal"),
    ("CoreImage", "-framework Foundation -framework CoreGraphics -framework ImageIO -framework UIKit -lisim_host"),
    ("UserNotifications", "-framework Foundation -framework UIKit -framework CoreGraphics -lisim_host"),
    ("UserNotificationsUI", "-framework Foundation -framework UIKit -framework UserNotifications"),
    ("Social", "-framework Foundation -framework UIKit -framework CoreGraphics"),
    ("Accessibility", "-framework Foundation -framework CoreGraphics -lisim_host"),   # issue #425: audio graphs play through isim's audio
    ("PDFKit", "-framework Foundation -framework UIKit -framework CoreGraphics"),
    ("PencilKit", "-framework Foundation -framework UIKit -framework CoreGraphics"),
    ("QuickLook", "-framework Foundation -framework UIKit -framework CoreGraphics -framework PDFKit -lisim_host"),   # PDF previews
    ("QuickLookThumbnailing", "-framework Foundation -framework UIKit -framework CoreGraphics -framework ImageIO -framework PDFKit "
                              "-framework QuickLook -lisim_host"),   # issue #359
    ("CoreData", "-framework Foundation -lsqlite3"),
    ("XCTest", "-framework Foundation -framework UIKit -framework CoreGraphics -lisim_host"),
    ("Intents", "-framework Foundation -framework UIKit -framework CoreGraphics"),
    ("IntentsUI", "-framework Foundation -framework UIKit -framework CoreGraphics -framework Intents"),
    ("SystemConfiguration", "-framework Foundation -lisim_host"),
    ("CFNetwork", "-framework Foundation -framework SystemConfiguration"),   # CFHost over the host resolver
    ("CoreTelephony", "-framework Foundation"),
    ("AppleArchive", "-lisim_host -lcompression -lz"),   # issue #348: Apple's archive format, its streams and compression
    ("CoreMIDI", "-framework Foundation -lisim_host"),   # issue #390: the MIDI server, the host's ALSA sequencer ports
    # the Objective-C API over JavaScriptCore's C API, which the host's JavaScriptCore (libisim_jsc) implements
    ("JavaScriptCore", "-framework Foundation -framework CoreGraphics -reexport-lisim_jsc"),
    # issue #314: frameworks for other devices, each like Apple's Simulator (none paired, nearby or connected)
    ("WatchConnectivity", "-framework Foundation"),
    ("ExternalAccessory", "-framework Foundation"),
    ("AccessorySetupKit", "-framework Foundation -framework UIKit"),
    ("CoreLocationUI", "-framework Foundation -framework UIKit -framework CoreGraphics"),   # LocationButton is its Swift overlay's
]

# Objective-C frameworks whose classes are a Swift overlay's (`@objc(WKWebView)`...): headers in sdk-src/Frameworks/<Name>
# (hidden from Swift, which uses the overlay), a binary that re-exports libswift<Name>.dylib, so Objective-C code and
# binary SDKs link the classes (_OBJC_CLASS_$_WKWebView) and subclass them, plus C constants from frameworks/<Name>/*.m.
# They link after the overlays (swift.py): name, link arguments of the C/Objective-C part[, the overlay if not <name>]
SWIFT_FRAMEWORKS = [
    ("WebKit", "-framework Foundation -framework UIKit"),
    ("AVKit", "-framework Foundation -framework UIKit -framework AVFoundation"),   # issue #811: capture events
    ("NearbyInteraction", "-framework Foundation"),   # issue #314
    # issue #315: sensors and health from Objective-C
    ("CoreBluetooth", "-framework Foundation"),
    ("CoreNFC", "-framework Foundation"),
    ("CryptoTokenKit", "-framework Foundation"),   # issue #403: smart cards
    ("VisionKit", "-framework Foundation -framework UIKit"),   # issue #379: the document camera
    ("HealthKit", "-framework Foundation -framework CoreLocation"),
    ("AdSupport", "-framework Foundation"),
    ("AppTrackingTransparency", "-framework Foundation"),
    ("CoreMotion", "-framework Foundation"),
    ("MessageUI", "-framework Foundation -framework UIKit"),
    ("Messages", "-framework Foundation -framework UIKit"),   # issue #406
    ("BackgroundAssets", "-framework Foundation"),   # issue #407: background downloads and asset packs
    ("FileProvider", "-framework Foundation"),   # issue #408: replicated file provider extensions
    ("FileProviderUI", "-framework Foundation -framework UIKit -framework FileProvider"),   # issue #408: their action UI
    ("CarPlay", "-framework Foundation -framework UIKit"),   # issue #410: CarPlay templates
    ("StoreKit", "-framework Foundation -framework UIKit"),
    ("MarketplaceKit", []),
    ("Security", "-framework Foundation"),
    ("Network", []),
    ("UniformTypeIdentifiers", "-framework Foundation"),   # the UTType class (the overlay's UTTypeReference) and UTCoreTypes.h
    ("MobileCoreServices", "-framework Foundation", "UniformTypeIdentifiers"),
    ("CoreMedia", "-framework Foundation"),   # issue #383: CMTimeRange.c and CMBufferQueue.m use Core Foundation and blocks
    ("AVFoundation", "-framework Foundation -framework UIKit -framework CoreMedia"),
    ("CoreVideo", "-framework Foundation -framework CoreGraphics"),
    # Core Animation's classes are UIKit's (UIKit/CALayer.h): QuartzCore re-exports UIKit as well as libswiftQuartzCore
    # CAMetalLayer and CAMetalDisplayLink are the Metal overlay's (issue #329): QuartzCore re-exports it for Objective-C
    ("QuartzCore", "-framework Foundation -framework UIKit -reexport_framework UIKit -reexport_library @SWIFT@/libswiftMetal.dylib"),
    ("MetalKit", "-framework Foundation -framework UIKit -framework Metal"),   # issue #329: MTKView, MTKTextureLoader from Objective-C
    # module shims (issue #223): headers over isim's AVFoundation and AudioToolbox; AVFAudio's classes are AVFoundation's
    ("AVFAudio", "-framework Foundation -framework AVFoundation -reexport_framework AVFoundation"),
    ("AudioToolbox", "-framework Foundation"),   # issue #286: the C interface over isim's Swift AudioToolbox (CAPI.swift)
    ("Vision", "-framework Foundation -framework CoreGraphics"),   # issue #537: Vision from Objective-C
    ("SoundAnalysis", "-framework Foundation -framework AVFoundation -framework CoreMedia"),   # issue #368
    ("Photos", "-framework Foundation -framework UIKit -framework CoreGraphics"),   # issue #545: Photos and PhotosUI from Objective-C
    ("PhotosUI", "-framework Foundation -framework UIKit -framework Photos"),
    ("CoreHaptics", "-framework Foundation"),   # issue #548: CoreHaptics and GameController from Objective-C
    ("GameController", "-framework Foundation -framework UIKit -framework CoreHaptics"),
    ("GameKit", "-framework Foundation -framework UIKit"),   # issue #559: GameKit from Objective-C
    ("SceneKit", "-framework Foundation -framework UIKit -framework Metal"),   # issue #560: SceneKit and ARKit from Objective-C
    ("ARKit", "-framework Foundation -framework UIKit -framework SceneKit"),
    ("StoreKitTest", "-framework Foundation -framework StoreKit"),   # issue #564: SKTestSession from Objective-C
    ("PassKit", "-framework Foundation -framework UIKit -framework Contacts"),   # issue #566: Apple Pay and Wallet from Objective-C
    ("CloudKit", "-framework Foundation -framework UIKit -framework CoreLocation"),   # issue #573: CloudKit from Objective-C
    ("SpriteKit", "-framework Foundation -framework UIKit"),   # issue #618: SpriteKit from Objective-C
    ("AudioUnit", "-framework Foundation -framework AudioToolbox -reexport_framework AudioToolbox"),
    ("CoreAudio", "-framework Foundation"),
    # issue #231: the frameworks ad, login and VoIP SDKs use from Objective-C
    ("SafariServices", "-framework Foundation -framework UIKit"),
    ("LinkPresentation", "-framework Foundation -framework UIKit"),   # issue #323
    ("CallKit", "-framework Foundation -framework AVFoundation"),
    ("PushKit", "-framework Foundation"),
    ("BackgroundTasks", "-framework Foundation"),
    ("CoreSpotlight", "-framework Foundation"),
    ("MultipeerConnectivity", "-framework Foundation -framework UIKit"),
    # issue #235: symbol effects from Objective-C; Symbols.framework also links UIKit's overlay, which plays them
    ("Symbols", f"-framework Foundation -L{SDK}/usr/lib/swift -lswiftUIKit", "Symbols", "UIKit"),   # (re-exports, built after)
    # issue #232: location and personal data from Objective-C
    ("CoreLocation", "-framework Foundation"),
    ("MapKit", "-framework Foundation -framework UIKit -framework CoreLocation"),
    ("Contacts", "-framework Foundation"),
    ("ContactsUI", "-framework Foundation -framework UIKit -framework Contacts"),
    ("EventKit", "-framework Foundation"),
    ("EventKitUI", "-framework Foundation -framework UIKit -framework EventKit"),
    ("AuthenticationServices", "-framework Foundation -framework UIKit"),   # issue #305: sign-in SDKs are Objective-C
    ("LocalAuthentication", "-framework Foundation -framework Security"),   # issue #307
    ("ReplayKit", "-framework Foundation -framework UIKit -framework AVFoundation -framework CoreMedia"),   # issue #385
    ("PHASE", "-framework Foundation -framework AVFoundation"),   # issue #386
    ("GameSave", "-framework Foundation -framework UIKit"),   # issue #393
    ("HomeKit", "-framework Foundation -framework UIKit -framework CoreLocation"),   # issue #416: simulated homes
    ("NetworkExtension", "-framework Foundation -framework UIKit"),   # issue #424: VPN, hotspot and app push managers
    ("Speech", "-framework Foundation -framework UIKit -framework AVFAudio -framework CoreMedia"),   # issue #700: recognizers, requests, tasks
    ("NaturalLanguage", "-framework Foundation"),   # issue #701: tokenizer, tagger, recognizer, gazetteers, embeddings
    ("Spatial", ""),   # issue #692: the SP* types and functions, header-only over <simd/simd.h>
]

GUEST_CFLAGS = ["-target", f"x86_64-apple-ios{MINOS}-simulator", "-nostdlibinc", "-isystem", f"{SDK}/usr/include",
                "-iframework", FW, "-O1", "-g", f"-fobjc-runtime=ios-{MINOS}", "-Wall", "-Wno-unused-parameter",
                "-Wno-objc-designated-initializers", "-Wno-missing-noescape", "-Wno-mismatched-parameter-types",
                "-fno-stack-protector", *C_WERROR]


def link_deps(args):
    """the SDK files a link line reads (-framework X, -lX)"""
    deps, prev = [], None
    for a in args:
        if prev in ("-framework", "-reexport_framework"):
            deps.append(f"{FW}/{a}.framework/{a}")
        elif a.startswith("-l"):
            name = a[2:]
            deps.append(f"{SDK}/usr/lib/swift/lib{name}.dylib" if name.startswith("swift") else
                        f"{SDK}/usr/lib/libc++.1.dylib" if name == "c++" else f"{SDK}/usr/lib/lib{name}.tbd")
        elif a.startswith("-reexport-l"):
            name = a[11:]
            deps.append(f"{SDK}/usr/lib/swift/lib{name}.dylib" if name.startswith("swift") else f"{SDK}/usr/lib/lib{name}.tbd")
        prev = a
    return deps


def framework_objs(c, name):
    """the objects of frameworks/<name>/*.m|*.c (*.mrc.m without ARC)"""
    objs = []
    for s in c.glob(f"frameworks/{name}/*.m") + c.glob(f"frameworks/{name}/*.c"):
        arc = ["-fno-objc-arc"] if s.endswith(".mrc.m") else ["-fobjc-arc"] if s.endswith(".m") else []
        objs.append(c.compile(s, f"{OUT}/obj/{name}/{os.path.basename(s)}.o", [c.cc, *GUEST_CFLAGS, *arc, f"-Iframeworks/{name}"],
                              order_only=c.header_stamps))
    return objs


def swift_framework(c, name, link, overlay_name=None):
    """<name>.framework for a Swift overlay with an Objective-C interface (SWIFT_FRAMEWORKS): re-exports libswift<name>
    (or the overlay named third in the entry: MobileCoreServices re-exports UniformTypeIdentifiers)"""
    link = link.split() if isinstance(link, str) else link
    link = [a.replace("@SWIFT@", f"{SDK}/usr/lib/swift") for a in link]   # @SWIFT@: the overlays' directory
    lib, overlay = f"{FW}/{name}.framework/{name}", f"{SDK}/usr/lib/swift/libswift{overlay_name or name}.dylib"
    objs = framework_objs(c, name)
    return c.n.build(lib, [c.ld, "-arch", "x86_64", "-platform_version", "ios-simulator", "17.0", "0", "-dylib",   # like the overlays
                           "-install_name", f"/System/Library/Frameworks/{name}.framework/{name}", "-o", lib, *objs,
                           "-syslibroot", SDK,   # finds what a linked framework re-exports (CoreMedia: libswiftCoreMedia)
                           f"-L{SDK}/usr/lib", f"-F{FW}", "-lSystem", "-lobjc", *link, "-reexport_library", overlay],
                     inputs=objs, implicit=[overlay, *link_deps(["-lSystem", "-lobjc", *link]), *[a for a in link if a.endswith(".dylib")]],
                     desc=f"LINK {name}.framework")


def frameworks(c):
    n, dylibs = c.n, []
    for name, *_ in FRAMEWORKS + SWIFT_FRAMEWORKS:
        fw = f"{FW}/{name}.framework"
        stamp = c.sync(f"{OUT}/stamps/headers-{name}", ["--tree", f"sdk-src/Frameworks/{name}", f"{fw}/Headers"], f"headers {name}")
        c.fw_header_stamp[name] = stamp
        c.header_stamps.append(stamp)
        headers = f'umbrella header "{name}.h"\n  module * {{ export * }}'
        if name == "OpenGLES":
            # The ES1/2/3 C headers are mutually exclusive and must not import Objective-C.
            headers = 'header "OpenGLES.h"\n  header "EAGL.h"\n  header "EAGLDrawable.h"'
        act.write_if_changed(os.path.join(c.root, fw, "Modules", "module.modulemap"),
                             f'framework module {name} [system] [extern_c] {{\n  {headers}\n  export *\n}}\n')
    for name, link in FRAMEWORKS:
        link = link.split() if isinstance(link, str) else link
        objs = framework_objs(c, name)
        if not objs and name != "CoreFoundation":
            continue
        lib = f"{FW}/{name}.framework/{name}"
        dylibs += n.build(lib, [c.ld, "-arch", "x86_64", "-platform_version", "ios-simulator", MINOS, "0", "-dylib",
                                "-install_name", f"/System/Library/Frameworks/{name}.framework/{name}", "-o", lib, *objs,
                                f"-L{SDK}/usr/lib", f"-F{FW}", "-lSystem", "-lobjc", *link],
                          inputs=objs, implicit=link_deps(["-lSystem", "-lobjc", *link]), desc=f"LINK {name}.framework")
    n.phony("frameworks", dylibs)


TOOLS = [("isim", True), ("isim-build.py", True), ("isim-services.py", True), ("xcodeproj.py", False), ("momc.py", True),
         ("ibtool.py", True), ("isim-test.py", True), ("isim-preview.py", True), ("isim-crashlog.py", True),
         ("isim-privacy.py", True), ("isim-adattribution.py", True), ("isim-devicecheck.py", True), ("isim-new.py", True),
         ("mslc.py", True), ("homekit-types.py", False)]


def tools(c):
    outs = []
    for t, _ in TOOLS:
        outs += c.n.build(f"{OUT}/bin/{t}", c.act("copy", f"tools/{t}", f"{OUT}/bin/{t}"), inputs=[f"tools/{t}"], desc=f"INSTALL {t}")
    outs += c.n.build(f"{OUT}/bin/VERSION", c.act("copy", "VERSION", f"{OUT}/bin/VERSION"), inputs=["VERSION"], desc="INSTALL VERSION")
    # the iOS frameworks and their coverage areas: isim build names the ones isim lacks (isim-build.py: ios_frameworks)
    outs += c.n.build(f"{OUT}/bin/frameworks.json", c.act("copy", "data/frameworks.json", f"{OUT}/bin/frameworks.json"),
                      inputs=["data/frameworks.json"], desc="INSTALL frameworks.json")
    # SceneKit's shaders (issue #330), compiled for Metal on the CPU; the SceneKit overlay loads them from $ISIM_ROOT
    scn = f"{SDK}/usr/lib/isim/scenekit/SceneKit.metallib.dylib"
    outs += c.n.build(scn, ["env", f"ISIM_SDK={SDK}", "python3", "tools/mslc.py", "-o", scn, "frameworks/SceneKit/SceneKit.metal"],
                      inputs=["frameworks/SceneKit/SceneKit.metal"],
                      implicit=[f"{OUT}/bin/isim", "tbds", "tools/mslc.py", "sdk-src/metal/include/__isim_metal.h",
                                "sdk-src/usr/include/isim_metal_abi.h"],
                      order_only=c.header_stamps, desc="MSLC SceneKit")
    # xctest: the runner for test bundles (isim test)
    xc = f"{SDK}/usr/bin/xctest"
    outs += c.n.build(xc, [*c.act("reldeps", f"{xc}.d", "--"), f"{OUT}/bin/isim", "cc", "-O1", "-g", "-MD", "-MF", f"{xc}.d",
                           "frameworks/XCTest/runner/xctest.m", "-o", xc, "-framework", "Foundation", "-framework", "XCTest"],
                      inputs=["frameworks/XCTest/runner/xctest.m"],
                      implicit=[f"{OUT}/bin/isim", "tbds", *link_deps(["-framework", "Foundation", "-framework", "XCTest"])],
                      order_only=c.header_stamps, desc="CC xctest", rule="cc")
    c.n.phony("tools", outs)


def generate(root, with_swift=True):
    c = Ctx(root)
    os.makedirs(os.path.join(root, OUT, "stamps"), exist_ok=True)
    host_runtime(c)
    sdk_headers(c)
    frameworks(c)
    tools(c)
    c.n.phony("sdk-c", ["runtime", "tbds", "frameworks", "tools"])
    have_swift = with_swift and swift.generate(c)
    apps.generate(c, have_swift)
    c.n.phony("all", ["sdk-c"] + (["swift"] if have_swift else []) + ["apps"])
    c.n.default(["all"])
    c.n.write(os.path.join(root, OUT, "build.ninja"))
    return c
