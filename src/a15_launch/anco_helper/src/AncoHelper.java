package com.anco.helper;

import android.app.ActivityThread;
import android.app.usage.StorageStats;
import android.app.usage.StorageStatsManager;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.hardware.input.InputManager;
import android.net.ConnectivityManager;
import android.net.IpPrefix;
import android.net.LinkAddress;
import android.net.LinkProperties;
import android.net.LocalServerSocket;
import android.net.LocalSocket;
import android.net.Network;
import android.net.NetworkAgent;
import android.net.NetworkAgentConfig;
import android.net.NetworkCapabilities;
import android.net.NetworkProvider;
import android.net.NetworkScore;
import android.net.RouteInfo;
import android.os.Build;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Looper;
import android.os.Process;
import android.os.SystemClock;
import android.os.storage.StorageManager;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.NetworkInterface;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Enumeration;
import java.util.List;
import java.util.concurrent.CopyOnWriteArrayList;

public final class AncoHelper {
    private static final String CTRL_SOCKET = "anco_ctrl";
    private static final String EVENTS_SOCKET = "anco_events";
    private static final String ICON_DIR = "/data/local/tmp/anco_icons";

    private static Context sContext;
    private static PackageManager sPm;
    private static final CopyOnWriteArrayList<LocalSocket> sEventClients = new CopyOnWriteArrayList<>();

    public static void main(String[] args) {
        System.out.println("[AncoHelper] starting...");
        System.out.flush();
        try {
            Looper.prepareMainLooper();
            ActivityThread at = ActivityThread.systemMain();
            System.out.println("[AncoHelper] systemMain ok");
            System.out.flush();
            sContext = at.getSystemContext();
            sPm = sContext.getPackageManager();
            new File(ICON_DIR).mkdirs();

            // Start event broadcast socket (@anco_events) and RPC socket (@anco_ctrl) first.
            new Thread(AncoHelper::runEventsServer, "AncoEvents").start();
            new Thread(AncoHelper::runCtrlServer, "AncoCtrl").start();

            // Register Wi-Fi NetworkAgent so GmsCore / Play Store see validated Wi-Fi.
            HandlerThread netThread = new HandlerThread("AncoWifiNet");
            netThread.start();
            new Handler(netThread.getLooper()).post(AncoHelper::startWifiNetwork);

            // Listen for PACKAGE_ADDED / PACKAGE_REMOVED to notify HarmonyOS launcher.
            try {
                registerPackageReceiver();
            } catch (Throwable t) {
                System.err.println("[AncoHelper] registerPackageReceiver err: " + t);
                t.printStackTrace();
            }

            System.out.println("[AncoHelper] ready.");
            System.out.flush();
            Looper.loop();
        } catch (Throwable t) {
            System.err.println("[AncoHelper] FATAL: " + t);
            t.printStackTrace();
            System.err.flush();
        }
    }

    private static Inet4Address findActiveIpv4() {
        String[] preferred = {"wlan0", "eth0", "rmnet_data0", "rmnet_data1"};
        for (String name : preferred) {
            try {
                NetworkInterface nif = NetworkInterface.getByName(name);
                if (nif == null || !nif.isUp()) continue;
                Enumeration<InetAddress> addrs = nif.getInetAddresses();
                while (addrs.hasMoreElements()) {
                    InetAddress a = addrs.nextElement();
                    if (a instanceof Inet4Address && !a.isLoopbackAddress()) {
                        return (Inet4Address) a;
                    }
                }
            } catch (Throwable ignored) {}
        }
        try {
            Enumeration<NetworkInterface> all = NetworkInterface.getNetworkInterfaces();
            while (all != null && all.hasMoreElements()) {
                NetworkInterface nif = all.nextElement();
                if (!nif.isUp() || nif.isLoopback()) continue;
                Enumeration<InetAddress> addrs = nif.getInetAddresses();
                while (addrs.hasMoreElements()) {
                    InetAddress a = addrs.nextElement();
                    if (a instanceof Inet4Address && !a.isLoopbackAddress()) {
                        return (Inet4Address) a;
                    }
                }
            }
        } catch (Throwable ignored) {}
        return null;
    }

    private static LinkProperties buildLinkProperties(Inet4Address addr) throws Exception {
        LinkProperties lp = new LinkProperties();
        lp.setInterfaceName("wlan0");
        lp.addLinkAddress(new LinkAddress(addr, 24));
        lp.addRoute(new RouteInfo(new IpPrefix(InetAddress.getByName("0.0.0.0"), 0),
                InetAddress.getByName("0.0.0.0"), "wlan0", RouteInfo.RTN_UNICAST));
        lp.addDnsServer(InetAddress.getByName("8.8.8.8"));
        lp.addDnsServer(InetAddress.getByName("8.8.4.4"));
        return lp;
    }

    private static NetworkCapabilities buildWifiCaps() {
        return new NetworkCapabilities.Builder()
                .addTransportType(NetworkCapabilities.TRANSPORT_WIFI)
                .addCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
                .addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_METERED)
                .addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_RESTRICTED)
                .addCapability(NetworkCapabilities.NET_CAPABILITY_TRUSTED)
                .addCapability(NetworkCapabilities.NET_CAPABILITY_NOT_VPN)
                .addCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED)
                .setLinkUpstreamBandwidthKbps(100000)
                .setLinkDownstreamBandwidthKbps(100000)
                .build();
    }

    private static void startWifiNetwork() {
        try {
            ConnectivityManager cm = (ConnectivityManager) sContext.getSystemService(Context.CONNECTIVITY_SERVICE);
            Looper looper = Looper.myLooper();
            NetworkProvider provider = new NetworkProvider(sContext, looper, "AncoWifiProvider");
            cm.registerNetworkProvider(provider);

            Inet4Address addr = findActiveIpv4();
            if (addr == null) {
                addr = (Inet4Address) InetAddress.getByName("192.168.1.100");
            }
            LinkProperties lp = buildLinkProperties(addr);
            NetworkCapabilities nc = buildWifiCaps();
            NetworkScore score = new NetworkScore.Builder()
                    .setLegacyInt(90)
                    .setTransportPrimary(true)
                    .build();
            NetworkAgentConfig cfg = new NetworkAgentConfig.Builder()
                    .setLegacyType(ConnectivityManager.TYPE_WIFI)
                    .setLegacyTypeName("WIFI")
                    .build();

            NetworkAgent agent = new NetworkAgent(sContext, looper, "AncoWifiAgent", nc, lp, score, cfg, provider) {};
            Network net = agent.register();
            agent.markConnected();
            System.out.println("[AncoHelper] NetworkAgent registered: " + net + " ip=" + addr.getHostAddress());

            final Inet4Address[] lastAddr = {addr};
            Handler h = new Handler(looper);
            Runnable watcher = new Runnable() {
                @Override
                public void run() {
                    try {
                        Inet4Address cur = findActiveIpv4();
                        if (cur != null && !cur.equals(lastAddr[0])) {
                            lastAddr[0] = cur;
                            agent.sendLinkProperties(buildLinkProperties(cur));
                            System.out.println("[AncoHelper] Updated LinkProperties ip=" + cur.getHostAddress());
                        }
                    } catch (Throwable t) {
                        System.err.println("[AncoHelper] IP watch error: " + t);
                    }
                    h.postDelayed(this, 3000);
                }
            };
            h.postDelayed(watcher, 3000);
        } catch (Throwable t) {
            System.err.println("[AncoHelper] startWifiNetwork failed: " + t);
            t.printStackTrace();
        }
    }

    private static void registerPackageReceiver() {
        IntentFilter filter = new IntentFilter();
        filter.addAction(Intent.ACTION_PACKAGE_ADDED);
        filter.addAction(Intent.ACTION_PACKAGE_REMOVED);
        filter.addDataScheme("package");
        sContext.registerReceiver(new BroadcastReceiver() {
            @Override
            public void onReceive(Context context, Intent intent) {
                if (intent == null || intent.getData() == null) return;
                String pkg = intent.getData().getSchemeSpecificPart();
                if (pkg == null) return;
                String action = intent.getAction();
                if (Intent.ACTION_PACKAGE_ADDED.equals(action) && !intent.getBooleanExtra(Intent.EXTRA_REPLACING, false)) {
                    String label = pkg;
                    String iconPath = "";
                    boolean isSys = false;
                    try {
                        ApplicationInfo ai = sPm.getApplicationInfo(pkg, 0);
                        isSys = (ai.flags & ApplicationInfo.FLAG_SYSTEM) != 0;
                        CharSequence cs = sPm.getApplicationLabel(ai);
                        if (cs != null) label = cs.toString();
                        iconPath = ensureIconCached(pkg, ai);
                    } catch (Throwable ignored) {}
                    broadcastEvent("{\"event\":\"package_added\",\"package\":" + jsonStr(pkg)
                            + ",\"label\":" + jsonStr(label)
                            + ",\"isSystem\":" + isSys
                            + ",\"iconPath\":" + jsonStr(iconPath) + "}");
                } else if (Intent.ACTION_PACKAGE_REMOVED.equals(action) && !intent.getBooleanExtra(Intent.EXTRA_REPLACING, false)) {
                    broadcastEvent("{\"event\":\"package_removed\",\"package\":" + jsonStr(pkg) + "}");
                }
            }
        }, filter);
    }

    private static void broadcastEvent(String jsonLine) {
        byte[] data = (jsonLine + "\n").getBytes(StandardCharsets.UTF_8);
        for (LocalSocket sock : sEventClients) {
            try {
                OutputStream os = sock.getOutputStream();
                os.write(data);
                os.flush();
            } catch (Throwable t) {
                sEventClients.remove(sock);
                try { sock.close(); } catch (Throwable ignored) {}
            }
        }
    }

    private static void runEventsServer() {
        try (LocalServerSocket srv = new LocalServerSocket(EVENTS_SOCKET)) {
            while (true) {
                LocalSocket client = srv.accept();
                sEventClients.add(client);
            }
        } catch (Throwable t) {
            System.err.println("[AncoHelper] EventsServer error: " + t);
        }
    }

    private static void runCtrlServer() {
        try (LocalServerSocket srv = new LocalServerSocket(CTRL_SOCKET)) {
            while (true) {
                final LocalSocket client = srv.accept();
                new Thread(() -> handleCtrlClient(client), "AncoCtrlClient").start();
            }
        } catch (Throwable t) {
            System.err.println("[AncoHelper] CtrlServer error: " + t);
        }
    }

    private static void handleCtrlClient(LocalSocket client) {
        try (LocalSocket c = client;
             BufferedReader br = new BufferedReader(new InputStreamReader(c.getInputStream(), StandardCharsets.UTF_8));
             OutputStream os = c.getOutputStream()) {
            String line;
            while ((line = br.readLine()) != null) {
                String resp = dispatchCmd(line.trim());
                os.write((resp + "\n").getBytes(StandardCharsets.UTF_8));
                os.flush();
            }
        } catch (Throwable ignored) {}
    }

    private static String extractJsonField(String json, String key) {
        String pat = "\"" + key + "\":";
        int idx = json.indexOf(pat);
        if (idx < 0) return "";
        int p = idx + pat.length();
        while (p < json.length() && Character.isWhitespace(json.charAt(p))) p++;
        if (p >= json.length()) return "";
        if (json.charAt(p) == '"') {
            p++;
            StringBuilder sb = new StringBuilder();
            while (p < json.length()) {
                char ch = json.charAt(p++);
                if (ch == '\\' && p < json.length()) {
                    sb.append(json.charAt(p++));
                } else if (ch == '"') {
                    break;
                } else {
                    sb.append(ch);
                }
            }
            return sb.toString();
        }
        int end = p;
        while (end < json.length() && json.charAt(end) != ',' && json.charAt(end) != '}') end++;
        return json.substring(p, end).trim();
    }

    private static String dispatchCmd(String json) {
        try {
            String cmd = extractJsonField(json, "cmd");
            System.out.println("[AncoHelper] cmd=" + cmd);
            System.out.flush();
            switch (cmd) {
                case "ping":
                    return "{\"ok\":true}";
                case "get_info":
                    return handleGetInfo();
                case "list_apps":
                    boolean incSys = "true".equals(extractJsonField(json, "include_system"));
                    return handleListApps(incSys);
                case "launch":
                    return handleLaunch(extractJsonField(json, "package"));
                case "back":
                    return handleBack();
                case "touch":
                    return handleTouch(
                            Integer.parseInt(extractJsonField(json, "action")),
                            Float.parseFloat(extractJsonField(json, "x")),
                            Float.parseFloat(extractJsonField(json, "y")));
                case "clear_cache":
                    return runShellOk(new String[]{"pm", "clear", "--cache-only", extractJsonField(json, "package")});
                case "clear_data":
                    return runShellOk(new String[]{"pm", "clear", extractJsonField(json, "package")});
                case "uninstall":
                    return runShellOk(new String[]{"pm", "uninstall", extractJsonField(json, "package")});
                case "install_apk":
                    return runShellOk(new String[]{"pm", "install", "-r", extractJsonField(json, "path")});
                default:
                    return "{\"ok\":false,\"error\":\"unknown_cmd\"}";
            }
        } catch (Throwable t) {
            return "{\"ok\":false,\"error\":" + jsonStr(t.toString()) + "}";
        }
    }

    private static String handleGetInfo() {
        return "{\"ok\":true,\"androidVersion\":" + jsonStr(Build.VERSION.RELEASE)
                + ",\"buildNumber\":" + jsonStr(Build.DISPLAY)
                + ",\"securityPatch\":" + jsonStr(Build.VERSION.SECURITY_PATCH) + "}";
    }

    private static long sTouchDownTime = 0;

    private static String handleTouch(int action, float x, float y) {
        try {
            long now = SystemClock.uptimeMillis();
            if (action == MotionEvent.ACTION_DOWN || sTouchDownTime == 0) {
                sTouchDownTime = now;
            }
            MotionEvent ev = MotionEvent.obtain(sTouchDownTime, now, action, x, y, 0);
            ev.setSource(InputDevice.SOURCE_TOUCHSCREEN);
            InputManager.getInstance().injectInputEvent(ev, 0);
            ev.recycle();
            if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) {
                sTouchDownTime = 0;
            }
            return "{\"ok\":true}";
        } catch (Throwable t) {
            return "{\"ok\":false,\"error\":" + jsonStr(t.toString()) + "}";
        }
    }

    private static String handleBack() {
        try {
            long now = SystemClock.uptimeMillis();
            KeyEvent down = new KeyEvent(now, now, KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_BACK, 0);
            KeyEvent up = new KeyEvent(now, now, KeyEvent.ACTION_UP, KeyEvent.KEYCODE_BACK, 0);
            InputManager im = InputManager.getInstance();
            im.injectInputEvent(down, 0);
            im.injectInputEvent(up, 0);
            return "{\"ok\":true}";
        } catch (Throwable t) {
            return runShellOk(new String[]{"input", "keyevent", "4"});
        }
    }

    private static String handleLaunch(String pkg) {
        try {
            if ("__HOME__".equals(pkg)) {
                return runShellOk(new String[]{"cmd", "activity", "start-activity", "-a", "android.intent.action.MAIN", "-c", "android.intent.category.HOME", "-f", "0x10000000"});
            }
            if ("com.android.vending".equals(pkg)) {
                return runShellOk(new String[]{"cmd", "activity", "start-activity", "-W", "-f", "0x10008000", "-n", "com.android.vending/.AssetBrowserActivity"});
            }
            Intent launch = sPm.getLaunchIntentForPackage(pkg);
            if (launch != null) {
                launch.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_RESET_TASK_IF_NEEDED);
                sContext.startActivity(launch);
                return "{\"ok\":true}";
            }
            return runShellOk(new String[]{"monkey", "-p", pkg, "-c", "android.intent.category.LAUNCHER", "1"});
        } catch (Throwable t) {
            System.err.println("[AncoHelper] handleLaunch err: " + t);
            return runShellOk(new String[]{"monkey", "-p", pkg, "-c", "android.intent.category.LAUNCHER", "1"});
        }
    }

    private static String handleListApps(boolean includeSystem) {
        List<ApplicationInfo> apps = sPm.getInstalledApplications(PackageManager.GET_META_DATA);
        StorageStatsManager ssm = null;
        try {
            ssm = (StorageStatsManager) sContext.getSystemService(Context.STORAGE_STATS_SERVICE);
        } catch (Throwable ignored) {}

        StringBuilder sb = new StringBuilder();
        sb.append("{\"ok\":true,\"apps\":[");
        boolean first = true;
        for (ApplicationInfo ai : apps) {
            boolean isSys = (ai.flags & ApplicationInfo.FLAG_SYSTEM) != 0;
            if (!includeSystem && isSys) continue;

            boolean hasLauncher = sPm.getLaunchIntentForPackage(ai.packageName) != null;
            String label = ai.packageName;
            try {
                CharSequence cs = sPm.getApplicationLabel(ai);
                if (cs != null) label = cs.toString();
            } catch (Throwable ignored) {}

            long apkSize = 0;
            try {
                if (ai.sourceDir != null) apkSize = new File(ai.sourceDir).length();
            } catch (Throwable ignored) {}

            long dataSize = 0;
            long cacheSize = 0;
            if (ssm != null) {
                try {
                    StorageStats st = ssm.queryStatsForPackage(StorageManager.UUID_DEFAULT, ai.packageName, Process.myUserHandle());
                    dataSize = st.getDataBytes();
                    cacheSize = st.getCacheBytes();
                } catch (Throwable ignored) {}
            }

            String versionName = "";
            List<String> perms = Collections.emptyList();
            try {
                PackageInfo pi = sPm.getPackageInfo(ai.packageName, PackageManager.GET_PERMISSIONS);
                if (pi.versionName != null) versionName = pi.versionName;
                if (pi.requestedPermissions != null) {
                    perms = new ArrayList<>();
                    for (String p : pi.requestedPermissions) {
                        if (p != null) perms.add(p);
                    }
                }
            } catch (Throwable ignored) {}

            String iconPath = ensureIconCached(ai.packageName, ai);

            if (!first) sb.append(',');
            first = false;
            sb.append("{\"package\":").append(jsonStr(ai.packageName))
              .append(",\"label\":").append(jsonStr(label))
              .append(",\"versionName\":").append(jsonStr(versionName))
              .append(",\"isSystem\":").append(isSys)
              .append(",\"hasLauncher\":").append(hasLauncher)
              .append(",\"apkSize\":").append(apkSize)
              .append(",\"dataSize\":").append(dataSize)
              .append(",\"cacheSize\":").append(cacheSize)
              .append(",\"apkPath\":").append(jsonStr(ai.sourceDir != null ? ai.sourceDir : ""))
              .append(",\"dataDir\":").append(jsonStr(ai.dataDir != null ? ai.dataDir : ""))
              .append(",\"iconPath\":").append(jsonStr(iconPath))
              .append(",\"permissions\":[");
            for (int i = 0; i < perms.size(); i++) {
                if (i > 0) sb.append(',');
                sb.append(jsonStr(perms.get(i)));
            }
            sb.append("]}");
        }
        sb.append("]}");
        return sb.toString();
    }

    private static String ensureIconCached(String pkg, ApplicationInfo ai) {
        File out = new File(ICON_DIR, pkg + ".png");
        if (out.exists() && out.length() > 0) return out.getAbsolutePath();
        try {
            Drawable d = sPm.getApplicationIcon(ai);
            Bitmap bmp;
            if (d instanceof BitmapDrawable && ((BitmapDrawable) d).getBitmap() != null) {
                bmp = Bitmap.createScaledBitmap(((BitmapDrawable) d).getBitmap(), 96, 96, true);
            } else {
                bmp = Bitmap.createBitmap(96, 96, Bitmap.Config.ARGB_8888);
                Canvas canvas = new Canvas(bmp);
                d.setBounds(0, 0, 96, 96);
                d.draw(canvas);
            }
            try (FileOutputStream fos = new FileOutputStream(out)) {
                bmp.compress(Bitmap.CompressFormat.PNG, 90, fos);
            }
            return out.getAbsolutePath();
        } catch (Throwable ignored) {
            return "";
        }
    }

    private static String runShellOk(String[] argv) {
        try {
            java.lang.Process p = new ProcessBuilder(argv).redirectErrorStream(true).start();
            BufferedReader br = new BufferedReader(new InputStreamReader(p.getInputStream(), StandardCharsets.UTF_8));
            StringBuilder out = new StringBuilder();
            String l;
            while ((l = br.readLine()) != null) out.append(l).append('\n');
            int rc = p.waitFor();
            return "{\"ok\":" + (rc == 0) + ",\"rc\":" + rc + ",\"output\":" + jsonStr(out.toString().trim()) + "}";
        } catch (Throwable t) {
            return "{\"ok\":false,\"error\":" + jsonStr(t.toString()) + "}";
        }
    }

    private static String jsonStr(String s) {
        if (s == null) return "\"\"";
        StringBuilder sb = new StringBuilder(s.length() + 4);
        sb.append('"');
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            switch (c) {
                case '"': sb.append("\\\""); break;
                case '\\': sb.append("\\\\"); break;
                case '\n': sb.append("\\n"); break;
                case '\r': sb.append("\\r"); break;
                case '\t': sb.append("\\t"); break;
                default:
                    if (c < 0x20) sb.append(String.format("\\u%04x", (int) c));
                    else sb.append(c);
            }
        }
        sb.append('"');
        return sb.toString();
    }
}
