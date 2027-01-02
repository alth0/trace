package org.mt07.telmod;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.text.DateFormat;
import java.util.Arrays;
import java.util.Comparator;
import java.util.HashMap;
import java.util.Map;
import java.util.concurrent.ExecutorService;
import java.util.function.Consumer;

/** Lazy metadata index. Keep only summaries between visits, never a full ride. */
final class RecordingLibrary {
    private record Entry(long modified, long bytes, String detail) {}
    private final Map<File, Entry> cache = new HashMap<>();
    private final Activity host;
    private final LinearLayout list;
    private final ExecutorService disk;
    private final Consumer<File> export;
    private volatile int generation;
    private boolean busy;

    RecordingLibrary(Activity host, LinearLayout list, ExecutorService disk, Consumer<File> export) {
        this.host = host;
        this.list = list;
        this.disk = disk;
        this.export = export;
    }

    private int dp(int size) { return Math.round(size * host.getResources().getDisplayMetrics().density); }

    private TextView label(String text) {
        TextView label = new TextView(host);
        label.setText(text);
        label.setTextColor(0xffc1d2db);
        label.setPadding(0, dp(6), 0, dp(8));
        return label;
    }

    void refresh(boolean blocked) {
        busy = blocked;
        int id = ++generation;
        list.removeAllViews();
        if (blocked) {
            list.addView(label("Finish recording or exporting to manage saved files."));
            return;
        }
        list.addView(label("Reading recordings…"));
        disk.execute(() -> {
            File[] files = CaptureService.savedCaptures(host);
            if (files == null) files = new File[0];
            Arrays.sort(files, Comparator.comparingLong(File::lastModified).reversed());
            int count = files.length;
            host.runOnUiThread(() -> {
                if (id != generation || host.isDestroyed()) return;
                list.removeAllViews();
                list.addView(label(count == 0 ? "Your saved rides will appear here." : count + " saved files"));
            });
            for (File file : files) {
                if (generation != id || Thread.interrupted()) return;
                Entry entry = cache.get(file);
                if (entry == null || entry.modified != file.lastModified() || entry.bytes != file.length()) {
                    String detail = "CSV data";
                    if (file.getName().endsWith(".mlog")) {
                        try (var input = Files.newInputStream(file.toPath())) {
                            detail = ReplayLog.read(input).summary();
                        } catch (IOException | RuntimeException error) {
                            detail = "Unable to review this recording.";
                        }
                    }
                    entry = new Entry(file.lastModified(), file.length(), detail);
                    cache.put(file, entry);
                }
                Entry item = entry;
                host.runOnUiThread(() -> {
                    if (id == generation && !host.isDestroyed()) add(file, item);
                });
            }
        });
    }

    private void add(File file, Entry item) {
        var card = new LinearLayout(host);
        card.setOrientation(LinearLayout.VERTICAL);
        var bg = new GradientDrawable();
        bg.setColor(0xff161f25);
        bg.setCornerRadius(dp(12));
        card.setBackground(bg);
        card.setPadding(dp(14), dp(10), dp(14), dp(10));
        var name = label(file.getName());
        name.setTextColor(0xff77e9d1);
        name.setTextSize(16);
        card.addView(name);
        card.addView(label(DateFormat.getDateTimeInstance().format(new java.util.Date(item.modified))
                + "   ·   " + android.text.format.Formatter.formatFileSize(host, item.bytes) + "\n" + item.detail));
        var actions = new LinearLayout(host);
        if (file.getName().endsWith(".mlog")) action(actions, "Review", () ->
                host.startActivity(new Intent(host, ReplayActivity.class).putExtra(ReplayActivity.EXTRA_SAVED_FILE, file.getName())));
        action(actions, "Export", () -> export.accept(file));
        action(actions, "More", () -> new AlertDialog.Builder(host).setTitle(file.getName())
                .setItems(new String[]{"Rename", "Delete"}, (dialog, index) -> {
                    if (index == 0) rename(file);
                    else new AlertDialog.Builder(host).setMessage("Permanently delete " + file.getName() + "?")
                            .setNegativeButton("Cancel", null)
                            .setPositiveButton("Delete", (d, i) -> change(() -> Files.delete(file.toPath()))).show();
                }).show());
        card.addView(actions);
        var params = new LinearLayout.LayoutParams(-1, -2);
        params.bottomMargin = dp(12);
        list.addView(card, params);
    }

    private void action(LinearLayout row, String name, Runnable click) {
        var button = new Button(host);
        button.setAllCaps(false);
        button.setText(name);
        button.setOnClickListener(v -> { if (!busy) click.run(); });
        row.addView(button, new LinearLayout.LayoutParams(0, -2, 1));
    }

    private void rename(File file) {
        String suffix = file.getName().substring(file.getName().lastIndexOf('.'));
        var input = new EditText(host);
        input.setSingleLine(true);
        input.setText(file.getName().substring(6, file.getName().length() - suffix.length()));
        new AlertDialog.Builder(host).setTitle("Rename recording").setView(input)
                .setNegativeButton("Cancel", null).setPositiveButton("Save", (dialog, i) -> change(() -> {
                    String stem = input.getText().toString().trim();
                    if (stem.isEmpty() || stem.contains("/") || stem.contains("\\"))
                        throw new IOException("Enter a valid file name.");
                    Files.move(file.toPath(), file.toPath().resolveSibling("trace-" + stem + suffix));
                })).show();
    }

    void importLog(Uri uri) {
        change(() -> {
            File dir = new File(host.getFilesDir(), "recordings");
            Files.createDirectories(dir.toPath());
            var draft = Files.createTempFile(dir.toPath(), "import-", ".tmp");
            try {
                try (var source = host.getContentResolver().openInputStream(uri)) {
                    if (source == null) throw new IOException("Cannot read document.");
                    Files.copy(source, draft, java.nio.file.StandardCopyOption.REPLACE_EXISTING);
                }
                try (var input = Files.newInputStream(draft)) { ReplayLog.read(input); }
                Files.move(draft, draft.resolveSibling("trace-import-" + System.currentTimeMillis() + ".mlog"));
            } finally { Files.deleteIfExists(draft); }
        });
    }

    private interface Change { void run() throws IOException; }
    private void change(Change operation) {
        if (busy) return;
        disk.execute(() -> {
            try { operation.run(); }
            catch (IOException | RuntimeException error) {
                host.runOnUiThread(() -> Toast.makeText(host, error.getMessage(), Toast.LENGTH_LONG).show());
            }
            host.runOnUiThread(() -> { if (!host.isDestroyed()) refresh(busy); });
        });
    }
}
