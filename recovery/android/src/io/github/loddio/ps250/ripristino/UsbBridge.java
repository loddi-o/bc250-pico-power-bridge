package io.github.loddio.ps250.ripristino;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.hardware.usb.UsbConstants;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbDeviceConnection;
import android.hardware.usb.UsbEndpoint;
import android.hardware.usb.UsbInterface;
import android.hardware.usb.UsbManager;
import android.os.Build;
import android.util.Base64;
import android.webkit.JavascriptInterface;
import android.webkit.WebView;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * USB for the recovery page (window.AndroidUsb). The page wraps it into the navigator.usb API
 * (Core.androidUsb in recovery/ui/index.html). Every method is synchronous and takes and returns
 * strings: JSON for structures, base64 for data. Devices are identified by their device name.
 */
final class UsbBridge {
    private static final String ACTION_PERMISSION = "io.github.loddio.ps250.ripristino.USB_PERMISSION";

    private static final class Opened {
        final UsbDevice device;
        final UsbDeviceConnection connection;
        final Map<Integer, UsbEndpoint> endpoints = new HashMap<>();
        final List<UsbInterface> claimed = new ArrayList<>();

        Opened(UsbDevice device, UsbDeviceConnection connection) {
            this.device = device;
            this.connection = connection;
        }
    }

    private final Activity activity;
    private final WebView web;
    private final UsbManager manager;
    private final Map<String, Opened> opened = new HashMap<>();

    private final BroadcastReceiver plug = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            UsbDevice device = intent.getParcelableExtra(UsbManager.EXTRA_DEVICE);
            if (device == null) return;
            final String name = device.getDeviceName();
            boolean attached = UsbManager.ACTION_USB_DEVICE_ATTACHED.equals(intent.getAction());
            // off the main thread: a transfer may still hold the lock until it fails
            if (!attached) new Thread(new Runnable() {
                @Override
                public void run() {
                    closeDevice(name);
                }
            }).start();
            final String js = "window.__ps250UsbEvent && window.__ps250UsbEvent("
                    + JSONObject.quote(attached ? "connect" : "disconnect") + ","
                    + JSONObject.quote(name) + ")";
            web.post(new Runnable() {
                @Override
                public void run() {
                    web.evaluateJavascript(js, null);
                }
            });
        }
    };

    UsbBridge(Activity activity, WebView web) {
        this.activity = activity;
        this.web = web;
        this.manager = (UsbManager) activity.getSystemService(Context.USB_SERVICE);
        IntentFilter filter = new IntentFilter();
        filter.addAction(UsbManager.ACTION_USB_DEVICE_ATTACHED);
        filter.addAction(UsbManager.ACTION_USB_DEVICE_DETACHED);
        if (Build.VERSION.SDK_INT >= 33) activity.registerReceiver(plug, filter, Context.RECEIVER_NOT_EXPORTED);
        else activity.registerReceiver(plug, filter);
    }

    synchronized void shutdown() {
        try {
            activity.unregisterReceiver(plug);
        } catch (IllegalArgumentException ignored) {
            // not registered
        }
        for (String id : new ArrayList<>(opened.keySet())) closeDevice(id);
    }

    // ---- page API ------------------------------------------------------------------------------

    @JavascriptInterface
    public synchronized String list() {
        JSONArray out = new JSONArray();
        try {
            for (UsbDevice d : manager.getDeviceList().values()) {
                JSONObject o = new JSONObject();
                o.put("id", d.getDeviceName());
                o.put("vendorId", d.getVendorId());
                o.put("productId", d.getProductId());
                o.put("productName", d.getProductName() == null ? "" : d.getProductName());
                o.put("permitted", manager.hasPermission(d));
                o.put("interfaces", interfaces(d));
                out.put(o);
            }
        } catch (JSONException e) {
            return "[]";
        }
        return out.toString();
    }

    @JavascriptInterface
    public synchronized String requestPermission(String id) {
        UsbDevice d = find(id);
        if (d == null) return error("not found");
        if (manager.hasPermission(d)) return ok();
        Intent intent = new Intent(ACTION_PERMISSION).setPackage(activity.getPackageName());
        int flags = Build.VERSION.SDK_INT >= 31 ? PendingIntent.FLAG_MUTABLE : 0;
        manager.requestPermission(d, PendingIntent.getBroadcast(activity, 0, intent, flags));
        return ok(); // the page polls list() until "permitted"
    }

    @JavascriptInterface
    public synchronized String open(String id) {
        if (opened.containsKey(id)) return ok();
        UsbDevice d = find(id);
        if (d == null) return error("not found");
        if (!manager.hasPermission(d)) return error("no permission");
        UsbDeviceConnection c = manager.openDevice(d);
        if (c == null) return error("cannot open");
        opened.put(id, new Opened(d, c));
        return ok();
    }

    @JavascriptInterface
    public synchronized String close(String id) {
        closeDevice(id);
        return ok();
    }

    @JavascriptInterface
    public synchronized String claim(String id, int number) {
        Opened o = opened.get(id);
        if (o == null) return error("not open");
        for (int i = 0; i < o.device.getInterfaceCount(); i++) {
            UsbInterface itf = o.device.getInterface(i);
            if (itf.getId() != number || itf.getAlternateSetting() != 0) continue;
            if (!o.claimed.contains(itf)) {
                if (!o.connection.claimInterface(itf, true)) return error("cannot claim");
                o.claimed.add(itf);
            }
            for (int e = 0; e < itf.getEndpointCount(); e++) {
                UsbEndpoint ep = itf.getEndpoint(e);
                o.endpoints.put(ep.getAddress(), ep);
            }
            return ok();
        }
        return error("no interface");
    }

    @JavascriptInterface
    public synchronized String clearHalt(String id, int address) {
        Opened o = opened.get(id);
        if (o == null) return error("not open");
        // CLEAR_FEATURE(ENDPOINT_HALT) to the endpoint
        o.connection.controlTransfer(0x02, 0x01, 0, address, null, 0, 1000);
        return ok();
    }

    @JavascriptInterface
    public synchronized String control(String id, int requestType, int request, int value, int index,
                                       String data, int length, int timeout) {
        Opened o = opened.get(id);
        if (o == null) return status("error", null, 0);
        boolean in = (requestType & 0x80) != 0;
        byte[] buf = in ? new byte[length] : decode(data);
        int n = o.connection.controlTransfer(requestType, request, value, index, buf, buf.length, timeout);
        if (n < 0) return status("stall", null, 0);
        return in ? status("ok", Base64.encodeToString(buf, 0, n, Base64.NO_WRAP), n) : status("ok", null, n);
    }

    @JavascriptInterface
    public synchronized String bulkOut(String id, int address, String data, int timeout) {
        Opened o = opened.get(id);
        UsbEndpoint ep = o == null ? null : o.endpoints.get(address);
        if (ep == null) return status("error", null, 0);
        byte[] buf = decode(data);
        int n = o.connection.bulkTransfer(ep, buf, buf.length, timeout);
        return n < 0 ? status("error", null, 0) : status("ok", null, n);
    }

    @JavascriptInterface
    public synchronized String bulkIn(String id, int address, int length, int timeout) {
        Opened o = opened.get(id);
        UsbEndpoint ep = o == null ? null : o.endpoints.get(address);
        if (ep == null) return status("error", null, 0);
        byte[] buf = new byte[Math.max(length, ep.getMaxPacketSize())];
        int n = o.connection.bulkTransfer(ep, buf, buf.length, timeout);
        if (n < 0) return status("error", null, 0);
        return status("ok", Base64.encodeToString(buf, 0, Math.min(n, length), Base64.NO_WRAP), n);
    }

    // ---- helpers -------------------------------------------------------------------------------

    private synchronized void closeDevice(String id) {
        Opened o = opened.remove(id);
        if (o == null) return;
        for (UsbInterface itf : o.claimed) o.connection.releaseInterface(itf);
        o.connection.close();
    }

    private UsbDevice find(String id) {
        return manager.getDeviceList().get(id);
    }

    /** WebUSB-like configuration: interfaces grouped by number, each with its alternate settings. */
    private static JSONArray interfaces(UsbDevice d) throws JSONException {
        Map<Integer, JSONArray> alternates = new LinkedHashMap<>();
        for (int i = 0; i < d.getInterfaceCount(); i++) {
            UsbInterface itf = d.getInterface(i);
            JSONArray eps = new JSONArray();
            for (int e = 0; e < itf.getEndpointCount(); e++) {
                UsbEndpoint ep = itf.getEndpoint(e);
                eps.put(new JSONObject()
                        .put("endpointNumber", ep.getEndpointNumber())
                        .put("direction", ep.getDirection() == UsbConstants.USB_DIR_IN ? "in" : "out")
                        .put("type", type(ep.getType()))
                        .put("packetSize", ep.getMaxPacketSize()));
            }
            JSONArray alts = alternates.get(itf.getId());
            if (alts == null) alternates.put(itf.getId(), alts = new JSONArray());
            alts.put(new JSONObject()
                    .put("alternateSetting", itf.getAlternateSetting())
                    .put("interfaceClass", itf.getInterfaceClass())
                    .put("interfaceSubclass", itf.getInterfaceSubclass())
                    .put("interfaceProtocol", itf.getInterfaceProtocol())
                    .put("endpoints", eps));
        }
        JSONArray out = new JSONArray();
        for (Map.Entry<Integer, JSONArray> e : alternates.entrySet()) {
            out.put(new JSONObject().put("interfaceNumber", e.getKey()).put("alternates", e.getValue()));
        }
        return out;
    }

    private static String type(int t) {
        switch (t) {
            case UsbConstants.USB_ENDPOINT_XFER_BULK: return "bulk";
            case UsbConstants.USB_ENDPOINT_XFER_INT: return "interrupt";
            case UsbConstants.USB_ENDPOINT_XFER_ISOC: return "isochronous";
            default: return "control";
        }
    }

    private static byte[] decode(String data) {
        return data == null || data.isEmpty() ? new byte[0] : Base64.decode(data, Base64.DEFAULT);
    }

    private static String ok() {
        return "{\"ok\":true}";
    }

    private static String error(String why) {
        try {
            return new JSONObject().put("ok", false).put("error", why).toString();
        } catch (JSONException e) {
            return "{\"ok\":false}";
        }
    }

    private static String status(String status, String data, int length) {
        try {
            JSONObject o = new JSONObject().put("status", status).put("length", length);
            if (data != null) o.put("data", data);
            return o.toString();
        } catch (JSONException e) {
            return "{\"status\":\"error\"}";
        }
    }
}
