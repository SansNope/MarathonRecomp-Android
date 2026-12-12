package io.github.sansnope.marathonrecomp;

import android.app.ActivityManager;
import android.content.Context;
import android.content.SharedPreferences;
import android.opengl.EGL14;
import android.opengl.EGLConfig;
import android.opengl.EGLContext;
import android.opengl.EGLDisplay;
import android.opengl.EGLSurface;
import android.opengl.GLES20;
import android.os.Build;
import android.view.Display;
import android.view.WindowManager;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStreamReader;
import java.lang.reflect.Method;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * Probes device hardware (SoC, GPU, CPU big/little topology, RAM, display refresh rate)
 * without loading Vulkan or SDL, and derives hardware-matched launcher recommendations.
 */
public final class DeviceHardwareProfile {
    public enum GpuFamily {
        ADRENO,
        MALI,
        XCLIPSE,
        POWERVR,
        UNKNOWN
    }

    public enum Tier {
        HIGH,
        MID,
        LOW
    }

    public static final String KEY_LOW_GRAPHICS = "low_graphics";
    public static final String KEY_REDUCED_OUTPUT = "reduced_output";
    public static final String KEY_LIMIT_OBJECT_SHADOWS = "limit_object_shadows";
    public static final String KEY_SHORT_SHADOW_DISTANCE = "short_shadow_distance";
    public static final String KEY_DISABLE_BLOOM = "disable_bloom";
    public static final String KEY_OVERLAY = "overlay";
    public static final String KEY_PERF_LOG = "perf_log";
    public static final String KEY_PROFILER = "profiler";
    public static final String KEY_PIPELINE_CACHE = "pipeline_cache";
    public static final String KEY_AFFINITY = "affinity";
    public static final String KEY_PERFORMANCE_HINT = "performance_hint";
    public static final String KEY_RENDER_PASS = "render_pass";
    public static final String KEY_STRONGEST_CORES = "strongest_cores";
    public static final String KEY_BIG_CRITICAL_CORES = "big_critical_cores";
    public static final String KEY_TRIPLE_BUFFERING = "triple_buffering";
    public static final String KEY_TEXTURE_CACHE = "texture_cache";
    public static final String KEY_PRECISE_LIMITER = "precise_limiter";
    public static final String KEY_DEPTH_COPY_CLEAR_MERGE = "depth_copy_clear_merge";
    public static final String KEY_DEPTH_D24S8 = "depth_d24s8";
    public static final String KEY_COLOR_COPY_TRANSFER = "color_copy_transfer";

    private static final String PREF_GL_FINGERPRINT = "hw_gl_fingerprint";
    private static final String PREF_GL_VENDOR = "hw_gl_vendor";
    private static final String PREF_GL_RENDERER = "hw_gl_renderer";
    private static final int LITTLE_CAPACITY_PERCENT = 50;
    private static final int MIN_WORKER_CPUS = 3;
    private static final Pattern NUMBER_3_PATTERN = Pattern.compile("([0-9]{3})");

    public final String socModel;
    public final String vulkanHardware;
    public final String glVendor;
    public final String glRenderer;
    public final GpuFamily gpuFamily;
    public final int adrenoNumber;
    public final int totalCores;
    public final int nonLittleCores;
    public final boolean isFewBigCoresTopology;
    public final String cpuTopologySummary;
    public final long ramMb;
    public final int maxRefreshHz;
    public final Tier tier;
    public final String recommendedDriver;
    public final String recommendedShadowResolution;
    public final Map<String, Boolean> recommendedSwitches;

    private DeviceHardwareProfile(
            String socModel,
            String vulkanHardware,
            String glVendor,
            String glRenderer,
            GpuFamily gpuFamily,
            int adrenoNumber,
            int totalCores,
            int nonLittleCores,
            boolean isFewBigCoresTopology,
            String cpuTopologySummary,
            long ramMb,
            int maxRefreshHz,
            Tier tier,
            String recommendedDriver,
            String recommendedShadowResolution,
            Map<String, Boolean> recommendedSwitches) {
        this.socModel = socModel;
        this.vulkanHardware = vulkanHardware;
        this.glVendor = glVendor;
        this.glRenderer = glRenderer;
        this.gpuFamily = gpuFamily;
        this.adrenoNumber = adrenoNumber;
        this.totalCores = totalCores;
        this.nonLittleCores = nonLittleCores;
        this.isFewBigCoresTopology = isFewBigCoresTopology;
        this.cpuTopologySummary = cpuTopologySummary;
        this.ramMb = ramMb;
        this.maxRefreshHz = maxRefreshHz;
        this.tier = tier;
        this.recommendedDriver = recommendedDriver;
        this.recommendedShadowResolution = recommendedShadowResolution;
        this.recommendedSwitches = Collections.unmodifiableMap(recommendedSwitches);
    }

    public static DeviceHardwareProfile detect(Context context, SharedPreferences prefs) {
        String socModel = detectSocModel();
        String vulkanHardware = firstNonEmpty(
            readSystemProperty("ro.hardware.vulkan"),
            readSystemProperty("ro.hardware.egl"),
            Build.HARDWARE);
        String[] gl = probeGlVendorAndRenderer(prefs);
        String glVendor = gl[0];
        String glRenderer = gl[1];

        CpuTopology cpu = detectCpuTopology();
        long ramMb = detectRamMb(context);
        int maxRefreshHz = detectMaxRefreshHz(context);

        GpuFamily gpuFamily = classifyGpuFamily(glVendor, glRenderer, vulkanHardware, socModel);
        int adrenoNumber = gpuFamily == GpuFamily.ADRENO
            ? parseAdrenoNumber(glRenderer, socModel)
            : 0;

        Tier tier = classifyTier(gpuFamily, adrenoNumber, glRenderer, socModel, ramMb, cpu);
        String driver = recommendDriver(gpuFamily, adrenoNumber);
        String shadowRes = recommendShadowResolution(tier);
        Map<String, Boolean> switches = buildRecommendedSwitches(tier, cpu.isFewBigCoresTopology);

        return new DeviceHardwareProfile(
            socModel,
            vulkanHardware,
            glVendor,
            glRenderer,
            gpuFamily,
            adrenoNumber,
            cpu.totalCores,
            cpu.nonLittleCores,
            cpu.isFewBigCoresTopology,
            cpu.summary,
            ramMb,
            maxRefreshHz,
            tier,
            driver,
            shadowRes,
            switches
        );
    }

    public boolean isTurnipOnlyDriver(String driverMode) {
        if (driverMode == null) return false;
        return "Bundled".equalsIgnoreCase(driverMode)
            || "Vauzi710".equalsIgnoreCase(driverMode)
            || "ExperimentalA725".equalsIgnoreCase(driverMode)
            || "Adreno8xx".equalsIgnoreCase(driverMode);
    }

    public boolean isDriverIncompatibleWithGpu(String driverMode) {
        return gpuFamily != GpuFamily.ADRENO
            && gpuFamily != GpuFamily.UNKNOWN
            && isTurnipOnlyDriver(driverMode);
    }

    public String displayGpuName() {
        if (!glRenderer.isEmpty()) return glRenderer;
        if (!glVendor.isEmpty()) return glVendor + " (" + gpuFamily.name() + ")";
        return vulkanHardware.isEmpty() ? gpuFamily.name() : vulkanHardware;
    }

    public String displaySocName() {
        return socModel.isEmpty() ? Build.BOARD : socModel;
    }

    public String formatRamGb() {
        if (ramMb <= 0) return "?";
        long gb = Math.max(1L, Math.round(ramMb / 1024.0));
        return gb + " GB";
    }

    private static String recommendDriver(GpuFamily family, int adrenoNumber) {
        if (family == GpuFamily.ADRENO) {
            // Native Auto owns the SM8750 allowlist and honors an imported driver.
            // A GPU number alone cannot validate a specific Turnip build.
            if (adrenoNumber == 710) return "Vauzi710";
            return "Auto";
        }
        return "System";
    }

    private static String recommendShadowResolution(Tier tier) {
        switch (tier) {
            case HIGH:
                return "";
            case MID:
                return "512";
            case LOW:
            default:
                return "256";
        }
    }

    private static Map<String, Boolean> buildRecommendedSwitches(Tier tier, boolean fewBigCores) {
        LinkedHashMap<String, Boolean> map = new LinkedHashMap<>();
        boolean lowGraphics = tier == Tier.LOW;
        boolean reducedOutput = false;
        boolean limitObjShadows = tier != Tier.HIGH;
        boolean shortShadowDist = tier != Tier.HIGH;
        boolean disableBloom = tier == Tier.LOW;

        map.put(KEY_LOW_GRAPHICS, lowGraphics);
        map.put(KEY_REDUCED_OUTPUT, reducedOutput);
        map.put(KEY_LIMIT_OBJECT_SHADOWS, limitObjShadows);
        map.put(KEY_SHORT_SHADOW_DISTANCE, shortShadowDist);
        map.put(KEY_DISABLE_BLOOM, disableBloom);

        map.put(KEY_OVERLAY, false);
        map.put(KEY_PERF_LOG, false);
        map.put(KEY_PROFILER, false);
        map.put(KEY_PIPELINE_CACHE, true);
        map.put(KEY_AFFINITY, true);
        map.put(KEY_PERFORMANCE_HINT, true);
        map.put(KEY_RENDER_PASS, true);
        map.put(KEY_STRONGEST_CORES, false);
        map.put(KEY_BIG_CRITICAL_CORES, fewBigCores);
        map.put(KEY_TRIPLE_BUFFERING, false);
        map.put(KEY_TEXTURE_CACHE, true);
        map.put(KEY_PRECISE_LIMITER, false);
        map.put(KEY_DEPTH_COPY_CLEAR_MERGE, false);
        map.put(KEY_DEPTH_D24S8, false);
        map.put(KEY_COLOR_COPY_TRANSFER, false);
        return map;
    }

    private static Tier classifyTier(
            GpuFamily family,
            int adrenoNumber,
            String glRenderer,
            String socModel,
            long ramMb,
            CpuTopology cpu) {
        if (ramMb > 0 && ramMb < 5500) {
            return Tier.LOW;
        }
        String r = glRenderer.toLowerCase(Locale.ROOT);
        String soc = socModel.toLowerCase(Locale.ROOT);

        if (family == GpuFamily.ADRENO) {
            if (adrenoNumber >= 725 || adrenoNumber == 650 || adrenoNumber == 660) {
                return Tier.HIGH;
            }
            if (adrenoNumber >= 619) {
                return Tier.MID;
            }
            if (adrenoNumber > 0) {
                return Tier.LOW;
            }
        } else if (family == GpuFamily.XCLIPSE) {
            int num = parseFirst3DigitNumber(r);
            return (num >= 940) ? Tier.HIGH : Tier.MID;
        } else if (family == GpuFamily.MALI) {
            if (r.contains("immortalis") || r.contains("g715") || r.contains("g720") || r.contains("g925")) {
                return Tier.HIGH;
            }
            if (r.contains("g710") && ramMb >= 7500) {
                return Tier.HIGH;
            }
            if (r.contains("g710") || r.contains("g615") || r.contains("g610") || r.contains("g78") || r.contains("g77")) {
                return Tier.MID;
            }
            if (r.contains("g52") || r.contains("g57") || r.contains("g68") || r.contains("g31") || r.contains("mali-t")) {
                return Tier.LOW;
            }
        } else if (family == GpuFamily.POWERVR) {
            return Tier.LOW;
        }

        if (soc.contains("sm87") || soc.contains("sm86") || soc.contains("sm85") || soc.contains("sm84")
                || soc.contains("sm7475") || soc.contains("mt6985") || soc.contains("mt6989") || soc.contains("mt6991")) {
            return Tier.HIGH;
        }
        if (!cpu.isFewBigCoresTopology && cpu.nonLittleCores >= 4 && ramMb >= 7500) {
            return Tier.HIGH;
        }
        if (ramMb >= 5800) {
            return Tier.MID;
        }
        return Tier.LOW;
    }

    private static GpuFamily classifyGpuFamily(
            String glVendor, String glRenderer, String vulkanHardware, String socModel) {
        String combined = (glVendor + " " + glRenderer + " " + vulkanHardware + " " + socModel)
            .toLowerCase(Locale.ROOT);
        if (combined.contains("adreno") || combined.contains("qualcomm") || combined.contains("qcom")) {
            return GpuFamily.ADRENO;
        }
        if (combined.contains("xclipse")) {
            return GpuFamily.XCLIPSE;
        }
        if (combined.contains("mali") || combined.contains("immortalis") || combined.contains("arm ")) {
            return GpuFamily.MALI;
        }
        if (combined.contains("powervr") || combined.contains("imagination") || combined.contains("rogue")) {
            return GpuFamily.POWERVR;
        }
        String soc = socModel.toLowerCase(Locale.ROOT);
        if (soc.startsWith("sm") || soc.startsWith("sdm") || soc.startsWith("qcm") || soc.startsWith("qcs")) {
            return GpuFamily.ADRENO;
        }
        return GpuFamily.UNKNOWN;
    }

    private static int parseAdrenoNumber(String glRenderer, String socModel) {
        int num = parseFirst3DigitNumber(glRenderer.toLowerCase(Locale.ROOT));
        if (num >= 300) return num;
        String soc = socModel.toLowerCase(Locale.ROOT);
        if (soc.contains("sm8750") || soc.contains("sm8735")) return 830;
        if (soc.contains("sm8650")) return 750;
        if (soc.contains("sm8550")) return 740;
        if (soc.contains("sm8635")) return 735;
        if (soc.contains("sm8450") || soc.contains("sm8475")) return 730;
        if (soc.contains("sm7475") || soc.contains("sm7550")) return 725;
        if (soc.contains("sm7435") || soc.contains("sm6450")) return 710;
        if (soc.contains("sm8350")) return 660;
        if (soc.contains("sm8250") || soc.contains("sm7325")) return 650;
        if (soc.contains("sm6375")) return 619;
        return 0;
    }

    private static int parseFirst3DigitNumber(String text) {
        if (text == null || text.isEmpty()) return 0;
        Matcher m = NUMBER_3_PATTERN.matcher(text);
        while (m.find()) {
            try {
                int v = Integer.parseInt(m.group(1));
                if (v >= 200) return v;
            } catch (NumberFormatException ignored) {}
        }
        return 0;
    }

    private static String detectSocModel() {
        String soc = "";
        if (Build.VERSION.SDK_INT >= 31) {
            soc = cleanSocString(Build.SOC_MODEL);
        }
        if (soc.isEmpty()) soc = cleanSocString(readSystemProperty("ro.soc.model"));
        if (soc.isEmpty()) soc = cleanSocString(readSystemProperty("ro.hardware.chipname"));
        if (soc.isEmpty()) soc = cleanSocString(readSystemProperty("ro.board.platform"));
        if (soc.isEmpty()) soc = cleanSocString(Build.HARDWARE);
        return soc;
    }

    private static String cleanSocString(String value) {
        if (value == null) return "";
        String trimmed = value.trim();
        if (trimmed.isEmpty() || "unknown".equalsIgnoreCase(trimmed)) return "";
        return trimmed;
    }

    private static String firstNonEmpty(String... values) {
        for (String v : values) {
            if (v != null && !v.trim().isEmpty()) return v.trim();
        }
        return "";
    }

    private static String readSystemProperty(String key) {
        try {
            Class<?> sysProps = Class.forName("android.os.SystemProperties");
            Method get = sysProps.getMethod("get", String.class, String.class);
            Object value = get.invoke(null, key, "");
            if (value instanceof String) {
                return ((String) value).trim();
            }
        } catch (Throwable ignored) {}
        return "";
    }

    private static String[] probeGlVendorAndRenderer(SharedPreferences prefs) {
        String fp = Build.FINGERPRINT != null ? Build.FINGERPRINT : "";
        if (prefs != null && fp.equals(prefs.getString(PREF_GL_FINGERPRINT, ""))) {
            String cachedVendor = prefs.getString(PREF_GL_VENDOR, "");
            String cachedRenderer = prefs.getString(PREF_GL_RENDERER, "");
            if (!cachedRenderer.isEmpty()) {
                return new String[] { cachedVendor, cachedRenderer };
            }
        }

        String vendor = "";
        String renderer = "";
        EGLDisplay display = EGL14.EGL_NO_DISPLAY;
        EGLSurface surface = EGL14.EGL_NO_SURFACE;
        EGLContext context = EGL14.EGL_NO_CONTEXT;
        EGLDisplay prevDisplay = EGL14.eglGetCurrentDisplay();
        EGLSurface prevDraw = EGL14.eglGetCurrentSurface(EGL14.EGL_DRAW);
        EGLSurface prevRead = EGL14.eglGetCurrentSurface(EGL14.EGL_READ);
        EGLContext prevContext = EGL14.eglGetCurrentContext();
        try {
            display = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY);
            if (display != EGL14.EGL_NO_DISPLAY) {
                int[] version = new int[2];
                if (EGL14.eglInitialize(display, version, 0, version, 1)) {
                    int[] configAttribs = {
                        EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT,
                        EGL14.EGL_SURFACE_TYPE, EGL14.EGL_PBUFFER_BIT,
                        EGL14.EGL_RED_SIZE, 8,
                        EGL14.EGL_GREEN_SIZE, 8,
                        EGL14.EGL_BLUE_SIZE, 8,
                        EGL14.EGL_ALPHA_SIZE, 8,
                        EGL14.EGL_NONE
                    };
                    EGLConfig[] configs = new EGLConfig[1];
                    int[] numConfigs = new int[1];
                    if (EGL14.eglChooseConfig(display, configAttribs, 0, configs, 0, 1, numConfigs, 0)
                            && numConfigs[0] > 0 && configs[0] != null) {
                        int[] ctxAttribs = { EGL14.EGL_CONTEXT_CLIENT_VERSION, 2, EGL14.EGL_NONE };
                        context = EGL14.eglCreateContext(display, configs[0], EGL14.EGL_NO_CONTEXT, ctxAttribs, 0);
                        int[] surfAttribs = { EGL14.EGL_WIDTH, 1, EGL14.EGL_HEIGHT, 1, EGL14.EGL_NONE };
                        surface = EGL14.eglCreatePbufferSurface(display, configs[0], surfAttribs, 0);
                        if (context != EGL14.EGL_NO_CONTEXT && surface != EGL14.EGL_NO_SURFACE
                                && EGL14.eglMakeCurrent(display, surface, surface, context)) {
                            String v = GLES20.glGetString(GLES20.GL_VENDOR);
                            String r = GLES20.glGetString(GLES20.GL_RENDERER);
                            vendor = v != null ? v.trim() : "";
                            renderer = r != null ? r.trim() : "";
                        }
                    }
                }
            }
        } catch (Throwable ignored) {
        } finally {
            try {
                if (display != EGL14.EGL_NO_DISPLAY) {
                    if (prevDisplay != EGL14.EGL_NO_DISPLAY && prevContext != EGL14.EGL_NO_CONTEXT) {
                        EGL14.eglMakeCurrent(prevDisplay, prevDraw, prevRead, prevContext);
                    } else {
                        EGL14.eglMakeCurrent(display, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT);
                    }
                    if (surface != EGL14.EGL_NO_SURFACE) EGL14.eglDestroySurface(display, surface);
                    if (context != EGL14.EGL_NO_CONTEXT) EGL14.eglDestroyContext(display, context);
                    EGL14.eglTerminate(display);
                }
            } catch (Throwable ignored) {}
        }

        if (prefs != null && !renderer.isEmpty()) {
            prefs.edit()
                .putString(PREF_GL_FINGERPRINT, fp)
                .putString(PREF_GL_VENDOR, vendor)
                .putString(PREF_GL_RENDERER, renderer)
                .apply();
        }
        return new String[] { vendor, renderer };
    }

    private static final class CpuTopology {
        final int totalCores;
        final int nonLittleCores;
        final boolean isFewBigCoresTopology;
        final String summary;

        CpuTopology(int totalCores, int nonLittleCores, boolean isFewBigCoresTopology, String summary) {
            this.totalCores = totalCores;
            this.nonLittleCores = nonLittleCores;
            this.isFewBigCoresTopology = isFewBigCoresTopology;
            this.summary = summary;
        }
    }

    private static CpuTopology detectCpuTopology() {
        List<Long> capacities = new ArrayList<>();
        boolean usingFreqFallback = false;

        for (int cpu = 0; cpu < 24; cpu++) {
            File cpuDir = new File("/sys/devices/system/cpu/cpu" + cpu);
            if (!cpuDir.isDirectory()) break;
            long cap = readLongFile(new File(cpuDir, "cpu_capacity"));
            capacities.add(cap);
        }

        boolean allCapacitiesValid = !capacities.isEmpty();
        for (long c : capacities) {
            if (c <= 0) {
                allCapacitiesValid = false;
                break;
            }
        }

        if (!allCapacitiesValid) {
            capacities.clear();
            usingFreqFallback = true;
            for (int cpu = 0; cpu < 24; cpu++) {
                File cpuDir = new File("/sys/devices/system/cpu/cpu" + cpu);
                if (!cpuDir.isDirectory()) break;
                long freq = readLongFile(new File(cpuDir, "cpufreq/cpuinfo_max_freq"));
                if (freq > 0) capacities.add(freq);
            }
        }

        int fallbackCores = Math.max(1, Runtime.getRuntime().availableProcessors());
        if (capacities.isEmpty()) {
            return new CpuTopology(fallbackCores, -1, false, fallbackCores + " cores (sysfs restricted)");
        }

        long minCap = Long.MAX_VALUE;
        long maxCap = 0;
        for (long c : capacities) {
            if (c < minCap) minCap = c;
            if (c > maxCap) maxCap = c;
        }
        if (maxCap <= 0) {
            return new CpuTopology(capacities.size(), -1, false, capacities.size() + " cores");
        }

        int nonLittle = 0;
        long threshold = usingFreqFallback ? (maxCap * 75L) / 100L : (maxCap * LITTLE_CAPACITY_PERCENT) / 100L;
        for (long c : capacities) {
            if (c >= threshold) nonLittle++;
        }

        boolean fewBig = (maxCap > minCap) && nonLittle > 0 && nonLittle < MIN_WORKER_CPUS;
        StringBuilder capText = new StringBuilder();
        capText.append(nonLittle).append('/').append(capacities.size()).append(" non-little [");
        for (int i = 0; i < capacities.size(); i++) {
            if (i > 0) capText.append(',');
            capText.append(capacities.get(i));
        }
        capText.append(']');
        if (fewBig) capText.append(" (2+6-style)");
        return new CpuTopology(capacities.size(), nonLittle, fewBig, capText.toString());
    }

    private static long readLongFile(File file) {
        if (!file.isFile()) return -1;
        try (BufferedReader reader = new BufferedReader(
                new InputStreamReader(new FileInputStream(file), StandardCharsets.UTF_8))) {
            String line = reader.readLine();
            if (line == null) return -1;
            return Long.parseLong(line.trim());
        } catch (IOException | NumberFormatException ignored) {
            return -1;
        }
    }

    private static long detectRamMb(Context context) {
        try {
            ActivityManager am = (ActivityManager) context.getSystemService(Context.ACTIVITY_SERVICE);
            if (am != null) {
                ActivityManager.MemoryInfo mi = new ActivityManager.MemoryInfo();
                am.getMemoryInfo(mi);
                if (mi.totalMem > 0) {
                    return mi.totalMem / (1024L * 1024L);
                }
            }
        } catch (Throwable ignored) {}
        return 0;
    }

    private static int detectMaxRefreshHz(Context context) {
        try {
            Display display = null;
            if (Build.VERSION.SDK_INT >= 30) {
                display = context.getDisplay();
            }
            if (display == null) {
                WindowManager wm = (WindowManager) context.getSystemService(Context.WINDOW_SERVICE);
                if (wm != null) display = wm.getDefaultDisplay();
            }
            if (display != null) {
                float maxHz = display.getRefreshRate();
                Display.Mode[] modes = display.getSupportedModes();
                if (modes != null) {
                    for (Display.Mode m : modes) {
                        if (m.getRefreshRate() > maxHz) maxHz = m.getRefreshRate();
                    }
                }
                return Math.max(60, Math.round(maxHz));
            }
        } catch (Throwable ignored) {}
        return 60;
    }
}
