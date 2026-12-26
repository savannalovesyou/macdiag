#include <AudioToolbox/AudioToolbox.h>
#include <CoreGraphics/CoreGraphics.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/IOKitLib.h>
#include <glob.h>
#include <mach/mach.h>
#include <notify.h>
#include <objc/message.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/sysctl.h>
#define UUID(...) CFUUIDGetConstantUUIDWithBytes(0, __VA_ARGS__)
#define BOTH(name) (num(d, CFSTR(name " (Read)")) + num(d, CFSTR(name " (Write)")))
#define MB (1l << 20)
#define STEP 0x9E3779B97F4A7C15ul
#define ANSWER 0x44E56670E5929699ul
typedef struct { IUNKNOWN_C_GUTS; UInt16 version, revision; IOReturn (*read)(void *, void *); } Smart;
void fill(void *p, size_t bytes, size_t seed, size_t step);
long verify(void *p, size_t bytes, size_t seed, size_t step);
size_t crunch(size_t seed, size_t rounds, size_t mul);
void tone(void *p, size_t frames, double turn, double first, double left, double right);
static int problems;

static void check(int bad, const char *why) { if (bad) problems++, printf("! %s\n", why); }
static double now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9; }
static size_t ctl(const char *key) { size_t v = 0, n = sizeof v; sysctlbyname(key, &v, &n, 0, 0); return v; }

static long num(CFDictionaryRef d, CFStringRef key) {
    long v = 0;
    CFNumberRef n = d ? CFDictionaryGetValue(d, key) : 0;
    return n && CFNumberGetValue(n, kCFNumberLongType, &v) ? v : 0;
}

static int no(const char *what) {
    char s[16] = "";
    do printf("%s ok? y/n ", what), fflush(stdout); while (fgets(s, sizeof s, stdin) && *s != 'y' && *s != 'n');
    return *s == 'n';
}

static void battery(void) {
    CFMutableDictionaryRef d = 0;
    io_service_t s = IOServiceGetMatchingService(0, IOServiceMatching("AppleSmartBattery"));
    if (!s || IORegistryEntryCreateCFProperties(s, &d, 0, 0)) return (void)puts("no battery");
    CFDictionaryRef b = CFDictionaryGetValue(d, CFSTR("BatteryData"));
    long full = num(b, CFSTR("NominalChargeCapacity")), design = num(b, CFSTR("DesignCapacity"));
    if (!full || !design) return (void)puts("cant read battery");
    printf("%ld%% health, %ld cycle\n", full * 100 / design, num(d, CFSTR("CycleCount")));
    check(full * 100 / design < 80, "battery worn out");
}

static void smart(io_service_t dev) {
    IOCFPlugInInterface **plug = 0;
    Smart **s = 0;
    SInt32 score;
    union { unsigned char b[512]; size_t q[64]; } l = {0};
    CFUUIDRef client = UUID(0xAA, 0x0F, 0xA6, 0xF9, 0xC2, 0xD6, 0x45, 0x7F, 0xB1, 0x0B, 0x59, 0xA1, 0x32, 0x53, 0x29, 0x2F);
    CFUUIDRef reader = UUID(0xCC, 0xD1, 0xDB, 0x19, 0xFD, 0x9A, 0x4D, 0xAF, 0xBF, 0x95, 0x12, 0x45, 0x4B, 0x23, 0x0A, 0xB6);
    if (IOCreatePlugInInterfaceForService(dev, client, kIOCFPlugInInterfaceID, &plug, &score) || !plug) return;
    if ((*plug)->QueryInterface(plug, CFUUIDGetUUIDBytes(reader), (void **)&s) || !s || (*s)->read(s, &l)) return;
    printf("%d%% wore, %d%% spare, %d c, %lu bad shutdown\n", l.b[5], l.b[3], (l.b[1] | l.b[2] << 8) - 273, l.q[18]);
    check(l.b[0], "smart says its bad");
    check(l.b[5] >= 90, "disk almost dead");
    check(l.q[20] > 0, "has media errors");
}

static double copy(int fd, void *buf, int wr, long *bad) {
    double t = 0;
    for (size_t i = 0; i < 256; i++) {
        if (wr) fill(buf, MB, i << 40, STEP);
        double s = now();
        if ((wr ? pwrite(fd, buf, MB, i * MB) : pread(fd, buf, MB, i * MB)) != MB) ++*bad;
        t += now() - s;
        if (!wr) *bad += verify(buf, MB, i << 40, STEP);
    }
    return 256 * MB / t / 1e6;
}

static void disk(void) {
    io_iterator_t it = 0;
    io_service_t s, dev;
    struct statfs v;
    char path[1024];
    void *buf = valloc(MB);
    long bad = 0;
    snprintf(path, sizeof path, "%s/macdiag.XXXXXX", getenv("TMPDIR") ?: "/tmp");
    int fd = mkstemp(path);
    if (fd < 0 || fstatfs(fd, &v)) return check(1, "cant write to disk");
    unlink(path);
    double avail = (double)v.f_bavail * v.f_bsize, total = (double)v.f_blocks * v.f_bsize;
    printf("%.1f of %.1f gb free\n", avail / 1e9, total / 1e9);
    check(avail < total / 10, "disk almost full");
    IOServiceGetMatchingServices(0, IOServiceMatching("IOBlockStorageDriver"), &it);
    while ((s = IOIteratorNext(it))) {
        CFDictionaryRef d = IORegistryEntryCreateCFProperty(s, CFSTR("Statistics"), 0, 0);
        if (!BOTH("Operations") || IORegistryEntryGetParentEntry(s, kIOServicePlane, &dev)) continue;
        printf("%ld error, %ld retry\n", BOTH("Errors"), BOTH("Retries"));
        check(BOTH("Errors") > 0, "has io errors");
        smart(dev);
    }
    if (avail < 1e9) return;
    fcntl(fd, F_NOCACHE, 1);
    double w = copy(fd, buf, 1, &bad), r = copy(fd, buf, 0, &bad);
    printf("write %.0f mb/s, read %.0f mb/s\n", w, r);
    check(bad > 0, "disk gave back wrong data");
    close(fd);
}

static void ram(void) {
    static const size_t pattern[][2] = {{0, 0}, {~0ul, 0}, {~0ul / 3, 0}, {~0ul / 3 * 2, 0}, {STEP, STEP}};
    size_t total = ctl("hw.memsize"), size = total / 400 * ctl("kern.memorystatus_level") & -16384l;
    long bad = 0;
    void *p = mmap(0, size, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (p == MAP_FAILED || mlock(p, size)) return (void)puts("skipped, not enough free ram");
    for (int i = 0; i < 5; i++) {
        fill(p, size, pattern[i][0], pattern[i][1]);
        bad += verify(p, size, pattern[i][0], pattern[i][1]);
    }
    munmap(p, size);
    printf("tested %.1f of %.0f gb, %ld bad\n", size / 1073741824.0, total / 1073741824.0, bad);
    check(bad > 0, "bad ram");
}

static void cpu(void) {
    unsigned t[2][CPU_STATE_MAX], n = HOST_CPU_LOAD_INFO_COUNT, all = 0;
    int token;
    uint64_t heat = 0;
    glob_t g;
    __block _Atomic long bad = 0;
    for (int i = 0; i < 2; i++, sleep(i == 1)) host_statistics(mach_host_self(), HOST_CPU_LOAD_INFO, (host_info_t)t[i], &n);
    for (int i = 0; i < CPU_STATE_MAX; i++) all += t[1][i] - t[0][i];
    printf("%u%% busy\n", 100 - 100 * (t[1][CPU_STATE_IDLE] - t[0][CPU_STATE_IDLE]) / (all ?: 1));
    for (double end = now() + 10; now() < end;)
        dispatch_apply(ctl("hw.ncpu") * 4, DISPATCH_APPLY_AUTO, ^(size_t i) { (void)i, bad += crunch(STEP, 10000000, STEP) != ANSWER; });
    notify_register_check("com.apple.system.thermalpressurelevel", &token);
    notify_get_state(token, &heat);
    printf("10 sec stress, %ld wrong, heat %llu of 4\n", bad, heat);
    check(bad > 0, "cpu does wrong math");
    check(heat > 1, "mac too hot");
    check(!glob("/Library/Logs/DiagnosticReports/*.panic", 0, 0, &g), "mac crashed lately");
}

static id get(void *o, const char *name) { return ((id (*)(void *, SEL))objc_msgSend)(o, sel_registerName(name)); }
static void set(id o, const char *name, void *v) { ((void (*)(id, SEL, void *))objc_msgSend)(o, sel_registerName(name), v); }

static void screen(void) {
    const char *colors[] = {"redColor", "greenColor", "blueColor", "whiteColor", "blackColor"};
    CGRect r = CGDisplayBounds(CGMainDisplayID());
    puts("look for dots, lines or stains");
    sleep(2);
    get(objc_getClass("NSApplication"), "sharedApplication");
    id w = ((id (*)(id, SEL, CGRect, size_t, size_t, bool))objc_msgSend)(get(objc_getClass("NSWindow"), "alloc"), sel_registerName("initWithContentRect:styleMask:backing:defer:"), r, 0, 2, 0);
    set(w, "setLevel:", (void *)1000);
    for (int i = 0; i < 5; i++) {
        set(w, "setBackgroundColor:", get(objc_getClass("NSColor"), colors[i]));
        get(w, "orderFrontRegardless");
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 3, 0);
    }
    set(w, "orderOut:", 0);
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.1, 0);
    check(no("screen"), "screen has bad spots");
}

static void done(void *u, AudioQueueRef q, AudioQueueBufferRef b) { (void)u, (void)q, (void)b; }

static void sound(void) {
    static const struct { const char *name; double hz, left, right; } t[] = {{"left", 440, 1, 0}, {"right", 440, 0, 1}, {"low", 120, 1, 1}, {"high", 6000, 1, 1}};
    AudioStreamBasicDescription f = {44100, kAudioFormatLinearPCM, kAudioFormatFlagsNativeFloatPacked, 8, 1, 8, 2, 32, 0};
    AudioObjectPropertyAddress a = {kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal, 0};
    AudioDeviceID dev = 0;
    UInt32 n = sizeof dev, m = sizeof(CFStringRef);
    CFStringRef name = 0;
    char s[128] = "unknown", why[64];
    AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, 0, &n, &dev);
    a.mSelector = kAudioObjectPropertyName;
    if (!dev || AudioObjectGetPropertyData(dev, &a, 0, 0, &m, &name)) return check(1, "no sound output");
    CFStringGetCString(name, s, sizeof s, kCFStringEncodingUTF8);
    printf("playing on %s, turn volume up\n", s);
    for (int i = 0; i < 4; i++) {
        AudioQueueRef q;
        AudioQueueBufferRef b;
        double w = 2 * M_PI * t[i].hz / f.mSampleRate;
        if (AudioQueueNewOutput(&f, done, 0, 0, 0, 0, &q) || AudioQueueAllocateBuffer(q, 44100 * 8, &b)) return check(1, "sound wont start");
        tone(b->mAudioData, 44100, 2 * cos(w), 0.3 * sin(w), t[i].left, t[i].right);
        b->mAudioDataByteSize = 44100 * 8;
        if (AudioQueueEnqueueBuffer(q, b, 0, 0) || AudioQueueStart(q, 0)) return check(1, "sound wont start");
        usleep(1300000);
        AudioQueueDispose(q, 1);
        snprintf(why, sizeof why, "%s sound is bad", t[i].name);
        check(no(t[i].name), why);
    }
}

int main(int argc, char **argv) {
    static const struct { const char *name; void (*run)(void); } t[] = {{"battery", battery}, {"disk", disk}, {"ram", ram}, {"cpu", cpu}, {"screen", screen}, {"sound", sound}};
    int ran = 0;
    for (int i = 0; i < 6; i++)
        if (argc > 1 ? !strcmp(argv[1], t[i].name) || !strcmp(argv[1], "all") : i < 4) printf("\n%s\n", t[i].name), t[i].run(), ran++;
    if (!ran) return puts("use: macdiag battery|disk|ram|cpu|screen|sound|all"), 2;
    printf("\n%d problem\n", problems);
    return problems > 0;
}
