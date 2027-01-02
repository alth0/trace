package org.mt07.telmod;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.AlertDialog;
import android.bluetooth.*;
import android.content.Intent;
import android.net.Uri;
import android.view.WindowManager;
import org.json.JSONObject;
import java.io.*;
import java.net.*;
import java.nio.*;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.UUID;
import java.util.concurrent.*;

@SuppressLint("MissingPermission")
@SuppressWarnings("deprecation")
final class Firmware {
    static final UUID SERVICE = UUID.fromString("54524345-4112-49a3-8142-dead00000001");
    static final UUID PIPE = UUID.fromString("54524345-4112-49a3-8142-dead00000002");
    static final UUID FAST = UUID.fromString("54524345-4112-49a3-8142-dead00000003");
    private static final UUID CCC = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb");
    private final BluetoothGattCharacteristic fast;
    private final BlockingQueue<byte[]> acks = new ArrayBlockingQueue<>(8);
    static final int PICK = 8271;
    private static final String SITE = "https://trace.theiakos.com/ota/";
    private final BluetoothGatt gatt;
    private final BluetoothGattCharacteristic pipe;
    private final int chunk;
    private final Activity host;
    private final BlockingQueue<byte[]> replies = new ArrayBlockingQueue<>(2);
    private volatile boolean cancelled;
    private volatile boolean finished;
    boolean active() { return !cancelled && !finished; }
    private AlertDialog progress;
    private int current;

    Firmware(Activity a, BluetoothGatt g, int mtu) {
        host = a;
        gatt = g;
        chunk = Math.min(239, mtu - 8);
        BluetoothGattService svc = g.getService(SERVICE);
        fast = svc == null || chunk < 160 ? null : svc.getCharacteristic(FAST);
        pipe = svc == null ? null : svc.getCharacteristic(PIPE);
    }

    boolean reply(BluetoothGatt g, UUID id, byte[] value, int status) {
        if (g != gatt || (!id.equals(PIPE) && !id.equals(FAST))) return false;
        replies.offer(status == 0 && value != null ? value.clone() : new byte[0]);
        return true;
    }

    private byte[] exchange(byte[] data) throws Exception {
        if (cancelled) throw new IOException("Cancelled.");
        if (data != null) {
            pipe.setWriteType(BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT);
            pipe.setValue(data);
        }
        if (!(data == null ? gatt.readCharacteristic(pipe) : gatt.writeCharacteristic(pipe)))
            throw new IOException("Bluetooth busy.");
        return response();
    }

    private byte[] response() throws Exception {
        byte[] response = replies.poll(10, TimeUnit.SECONDS);
        if (response == null || response.length == 0) throw new IOException("Core did not acknowledge. Reconnect and check the build.");
        return response;
    }

    private int[] read() throws Exception {
        ByteBuffer b = ByteBuffer.wrap(exchange(null)).order(ByteOrder.LITTLE_ENDIAN);
        if (b.remaining() != 16 || b.getInt() != 1) throw new IOException("Unknown OTA protocol.");
        return new int[]{b.getInt(), b.getInt(), b.getInt()};
    }

    private void await(int phase, int offset) throws Exception {
        for (int i = 0; i < 80; ++i) {
            int[] s = read();
            if (s[1] == phase && s[2] == offset) return;
            if (s[1] == 5 || s[2] > offset) throw new IOException("Core rejected the image.");
            Thread.sleep(100);
        }
        throw new IOException("Core status timeout.");
    }

    private AlertDialog.Builder dialog(String message) {
        return new AlertDialog.Builder(host).setTitle("TRACE Core firmware").setMessage(message);
    }

    interface Job { void run() throws Exception; }

    private void run(String message, Job job) {
        progress = dialog(message).setCancelable(false)
            .setNegativeButton("Cancel", (d, i) -> cancel()).show();
        progress.getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        new Thread(() -> {
            try { job.run(); }
            catch (Exception e) { finish("Update stopped. " + e.getMessage()); }
        }, "CoreFirmware").start();
    }

    void cancel() {
        cancelled = true;
        replies.offer(new byte[0]);
        if (progress != null) progress.dismiss();
    }

    private void show(Runnable next) {
        host.runOnUiThread(() -> {
            progress.dismiss();
            if (!cancelled && !host.isFinishing() && !host.isDestroyed()) next.run();
        });
    }

    private void finish(String message) {
        finished = true;
        show(() -> dialog(message).setPositiveButton("OK", null).show());
    }

    void open() {
        run("Checking Core…", () -> {
            if (pipe == null) throw new IOException("No OTA service. USB migration required.");
            int[] s = read();
            current = s[0];
            if (s[1] != 1) {
                finish("Build " + current + (s[1] == 0 ? " in normal operation. Hold the FUNC button at power-up for two seconds and release when the STAT LED is solid to update."
                    : " is busy or checking first boot. Check again in 15 seconds."));
                return;
            }
            show(() -> new AlertDialog.Builder(host).setTitle("Update build " + current).setOnCancelListener(d -> cancel())
                .setItems(new String[]{"Stable", "Development", "Local signed image"}, (d, i) -> {
                    if (i == 2) host.startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT)
                        .addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), PICK);
                    else load(null, i == 0 ? "stable" : "development");
                }).show());
        });
    }

    private static byte[] bytes(InputStream input) throws IOException {
        try (InputStream in = input; ByteArrayOutputStream out = new ByteArrayOutputStream()) {
            byte[] buf = new byte[8192];
            int n;
            while ((n = in.read(buf)) != -1) {
                if (out.size() + n > 4194304) throw new IOException("Image too large.");
                out.write(buf, 0, n);
            }
            return out.toByteArray();
        }
    }

    private static byte[] download(String path) throws IOException {
        HttpURLConnection c = (HttpURLConnection)new URL(SITE + path).openConnection();
        c.setConnectTimeout(10000);
        c.setReadTimeout(15000);
        c.setInstanceFollowRedirects(false);
        try {
            if (c.getResponseCode() != 200) throw new IOException("Could not retrieve " + path);
            return bytes(c.getInputStream());
        } finally { c.disconnect(); }
    }

    void load(Uri uri, String channel) {
        run("Checking image…", () -> {
            final byte[] image;
            int build = 0;
            if (uri == null) {
                JSONObject m = new JSONObject(new String(download(channel + ".json"), StandardCharsets.UTF_8));
                if (!m.getBoolean("available")) throw new IOException("No release available on this channel.");
                build = m.getInt("build");
                image = download(build + ".bin");
                StringBuilder hash = new StringBuilder();
                for (byte b : MessageDigest.getInstance("SHA-256").digest(image)) hash.append(String.format("%02x", b));
                if (!hash.toString().equalsIgnoreCase(m.getString("sha256"))) throw new IOException("Digest mismatch.");
            } else image = bytes(host.getContentResolver().openInputStream(uri));
            if (image.length < 8192 || image.length % 4096 != 0 || image[0] != (byte)0xe9 ||
                image[12] != 9 || image[13] != 0 || image[image.length-4096] != (byte)0xe7 ||
                !new String(image, 80, 32, StandardCharsets.US_ASCII).trim().equals("trace_core"))
                throw new IOException("Expected a signed TRACE Core image.");
            int target = Integer.parseInt(new String(image, 48, 32, StandardCharsets.US_ASCII).trim());
            if (uri == null && build != target) throw new IOException("Manifest mismatch.");
            if (target < current) throw new IOException("Downgrades are blocked. Installed build " + current + ".");
            boolean reinstall = target == current;
            if (reinstall && current < 5) {
                finish("Build " + current + " is already installed. Reinstall requires Core build 5 or later.");
                return;
            }
            String prompt = reinstall ? "Build " + current + " is already installed. Reinstall anyway?"
                : "Install " + channel + " build " + target + " over " + current + "?";
            show(() -> dialog(prompt + " Confirm stable power and engine off. Keep Connect open.")
                .setOnCancelListener(d -> cancel()).setNegativeButton("Cancel", (d, i) -> cancel()).setPositiveButton(reinstall ? "Reinstall" : "Install", (d, i) ->
                    run("Starting…", () -> install(image, target))).show());
        });
    }

    private static ByteBuffer packet(int length) {
        return ByteBuffer.allocate(length).order(ByteOrder.LITTLE_ENDIAN);
    }

    void ack(BluetoothGatt source, byte[] value) {
        if (gatt == source && value.length == 8) acks.offer(value);
    }

    private void enableBlocks() throws Exception {
        BluetoothGattDescriptor descriptor = fast.getDescriptor(CCC);
        if (descriptor == null || !gatt.setCharacteristicNotification(fast, true))
            throw new IOException("Cannot subscribe to block acknowledgements.");
        descriptor.setValue(BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE);
        if (!gatt.writeDescriptor(descriptor)) throw new IOException("Bluetooth busy.");
        response();
    }

    private void sendFast(byte[] value) throws Exception {
        if (cancelled) throw new IOException("Cancelled.");
        fast.setWriteType(BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE);
        fast.setValue(value);
        if (!gatt.writeCharacteristic(fast)) throw new IOException("Bluetooth busy.");
        response(); // Local Android write completion. The board acknowledges the whole block.
    }

    private void blocks(byte[] image) throws Exception {
        long start = System.nanoTime();
        for (int base = 0; base < image.length; base += 4096) {
            java.util.zip.CRC32 crc = new java.util.zip.CRC32();
            crc.update(image, base, 4096);
            int end = base + 4096;
            for (int attempt = 0; ; attempt++) {
                if (attempt == 4) throw new IOException("Block retry limit reached.");
                for (int pos = base; pos < end; pos += chunk) {
                    int n = Math.min(chunk, end-pos);
                    sendFast(packet(5+n).put((byte)6).putInt(pos).put(image,pos,n).array());
                }
                sendFast(packet(9).put((byte)7).putInt(base).putInt((int)crc.getValue()).array());
                int next;
                long deadline = System.nanoTime() + 2000000000L;
                while (true) {
                    byte[] value = acks.poll(deadline-System.nanoTime(), TimeUnit.NANOSECONDS);
                    if (value == null) { next = read()[2]; break; }
                    ByteBuffer ack = ByteBuffer.wrap(value).order(ByteOrder.LITTLE_ENDIAN);
                    if (ack.getInt() == base) { next = ack.getInt(); break; }
                }
                if (next == end) break;
                if (next != base) throw new IOException("Unexpected block offset.");
            }
            double speed = end * 1e9 / (System.nanoTime()-start);
            String message = String.format(java.util.Locale.US, "%.1f%% · %.1f kB/s · %.0f s remaining",
                    end*100.0/image.length, speed/1000, (image.length-end)/speed);
            host.runOnUiThread(() -> progress.setMessage(message));
        }
    }

    private void install(byte[] image, int target) throws Exception {
        boolean committed = false;
        try {
            if (fast != null) enableBlocks();
            int begin = target == current ? (fast == null ? 8 : 9) : (fast == null ? 1 : 5);
            exchange(packet(9).put((byte)begin).putInt(image.length).putInt(target).array());
            await(2, 0);
            if (fast != null) blocks(image);
            else for (int pos = 0, n = 0; pos < image.length;) {
                int count = Math.min(chunk, image.length - pos);
                exchange(packet(count+5).put((byte)2).putInt(pos).put(image, pos, count).array());
                pos += count;
                if (++n % 8 == 0 || pos == image.length) {
                    await(2, pos);
                    int percent = 100 * pos / image.length;
                    host.runOnUiThread(() -> progress.setMessage(percent == 100 ?
                        "Verifying signature on Core…" : "Sending build " + target + " · " + percent + "%"));
                }
            }
            exchange(new byte[]{3});
            committed = true;
            await(4, image.length);
            finish("Rebooting. Reconnect in 15 seconds and confirm build " + target + " in normal operation.");
        } finally {
            if (!committed) {
                pipe.setValue(new byte[]{4});
                gatt.writeCharacteristic(pipe);
            }
        }
    }
}
