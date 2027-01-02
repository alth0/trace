package org.mt07.telmod;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.provider.OpenableColumns;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.TextView;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.file.Files;
import java.util.Collections;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** Displays the recorded onboard estimate independent of the live BLE connection. */
public final class ReplayActivity extends Activity {
    static final String EXTRA_SAVED_FILE = "org.mt07.telmod.REPLAY_FILE";
    private static final int PANEL = 0xff161f25;
    private static final int PRIMARY = 0xffebf3f9;
    private static final int MUTED = 0xffa8bccd;
    private static final int MARKER = 0xffffc578;
    private static final int FRAME_INTERVAL_MS = 33;
    private static final int SKIP_MS = 5_000;

    private final Handler main = new Handler(Looper.getMainLooper());
    private final ExecutorService disk = Executors.newSingleThreadExecutor();
    private TextView title;
    private TextView message;
    private TextView clock;
    private SeekBar slider;
    private MarkerTrack markers;
    private LinearLayout eventControls;
    private Button previousMarker;
    private Button nextMarker;
    private Button play;
    private Button backward;
    private Button forward;
    private RideGauges gauges;
    private VehicleGauges vehicleGauges;
    private RideHistory history;
    private TextView stats;
    private Button rate;
    private double speed = 1;
    private LinearLayout vehicleCard;
    private RideMap map;
    private ReplayLog log;
    private int cursorMs;
    private int displayedTime = -1;
    private long playbackStarted;
    private int playbackOffsetMs;
    private boolean playing;
    private boolean resumeAfterDrag;

    private final Runnable frame = new Runnable() {
        @Override public void run() {
            long elapsed = SystemClock.elapsedRealtime() - playbackStarted;
            seek(playbackOffsetMs + (long)(elapsed * speed));
            if (cursorMs == log.durationMs) {
                pause();
            } else {
                main.postDelayed(this, FRAME_INTERVAL_MS);
            }
        }
    };

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        int restoredTime = state == null ? 0 : state.getInt("replay_time_ms");
        buildScreen();
        disk.execute(() -> load(restoredTime));
    }

    private void buildScreen() {
        var root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(0xff101419);
        ScrollView scroll = new ScrollView(this);
        root.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1));
        scroll.setFillViewport(true);
        scroll.setBackgroundColor(0xff101419);
        root.setOnApplyWindowInsetsListener((view, insets) -> {
            view.setPadding(insets.getSystemWindowInsetLeft(), insets.getSystemWindowInsetTop(),
                    insets.getSystemWindowInsetRight(), insets.getSystemWindowInsetBottom());
            return insets;
        });
        var content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(dp(20), dp(12), dp(20), dp(24));
        scroll.addView(content);
        var header = new LinearLayout(this);
        header.setGravity(Gravity.CENTER_VERTICAL);
        TextView heading = label("Ride replay", 28, PRIMARY);
        heading.setTypeface(Typeface.DEFAULT_BOLD);
        header.addView(heading, new LinearLayout.LayoutParams(0,
                LinearLayout.LayoutParams.WRAP_CONTENT, 1));
        header.addView(button("Back", this::finish));
        content.addView(header);
        title = label("", 13, MUTED);
        title.setMaxLines(1);
        title.setEllipsize(TextUtils.TruncateAt.MIDDLE);
        content.addView(title);
        message = label("Reading recording…", 15, MUTED);
        content.addView(message);

        LinearLayout dashboard = card(content);
        gauges = new RideGauges(this);
        dashboard.addView(gauges, LinearLayout.LayoutParams.MATCH_PARENT, dp(RideGauges.HEIGHT_DP));
        stats = label("", 13, MUTED);
        dashboard.addView(stats);

        LinearLayout timeline = card(root);
        timeline.setPadding(dp(12), dp(4), dp(12), dp(2));
        clock = label("0:00.0 / 0:00.0", 18, PRIMARY);
        clock.setTypeface(Typeface.MONOSPACE);
        timeline.addView(clock);
        history = new RideHistory(this);
        dashboard.addView(history, LinearLayout.LayoutParams.MATCH_PARENT, dp(68));
        slider = new SeekBar(this);
        slider.setEnabled(false);
        slider.setContentDescription("Recording timeline");
        timeline.addView(slider, LinearLayout.LayoutParams.MATCH_PARENT, dp(40));
        markers = new MarkerTrack();
        markers.setVisibility(View.GONE);
        timeline.addView(markers, LinearLayout.LayoutParams.MATCH_PARENT, dp(9));
        slider.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onStartTrackingTouch(SeekBar bar) {
                resumeAfterDrag = playing;
                pause();
                map.setActive(false);
            }

            @Override public void onProgressChanged(SeekBar bar, int progress, boolean fromUser) {
                if (fromUser && log != null) {
                    jump(progress);
                }
            }

            @Override public void onStopTrackingTouch(SeekBar bar) {
                map.setActive(true);
                if (resumeAfterDrag && cursorMs < log.durationMs) {
                    startPlayback();
                }
                resumeAfterDrag = false;
            }
        });
        var transport = new LinearLayout(this);
        backward = control(transport, "−5 s", () -> jump((long) cursorMs - SKIP_MS));
        backward.setContentDescription("Back five seconds");
        play = control(transport, "Play", this::togglePlayback);
        forward = control(transport, "+5 s", () -> jump((long) cursorMs + SKIP_MS));
        forward.setContentDescription("Forward five seconds");
        rate = control(transport, "1×", () -> {
            speed = speed == 4 ? .5 : speed * 2;
            rate.setText(speed == .5 ? "0.5×" : (int)speed + "×");
            if (log != null) jump(cursorMs);
        });
        timeline.addView(transport);
        eventControls = new LinearLayout(this);
        previousMarker = control(eventControls, "Previous mark", () -> jumpToMarker(-1));
        nextMarker = control(eventControls, "Next mark", () -> jumpToMarker(1));
        eventControls.setVisibility(View.GONE);
        timeline.addView(eventControls);
        updateButtons();

        LinearLayout navigation = card(content);
        navigation.addView(label("GPS route", 18, PRIMARY));
        map = new RideMap(this);
        navigation.addView(map, LinearLayout.LayoutParams.MATCH_PARENT, dp(250));
        scroll.setOnScrollChangeListener((view, x, y, oldX, oldY) -> map.invalidate());
        var mapControls = new LinearLayout(this);
        control(mapControls, "−", () -> map.zoomBy(-1)).setContentDescription("Zoom out");
        control(mapControls, "+", () -> map.zoomBy(1)).setContentDescription("Zoom in");
        control(mapControls, "Follow", map::follow);
        navigation.addView(mapControls);
        var tiles = new Button(this);
        tiles.setAllCaps(false);
        tiles.setText("Load OpenStreetMap");
        tiles.setOnClickListener(view -> tiles.setText(map.toggleTiles()
                ? "Hide OpenStreetMap tiles" : "Load OpenStreetMap"));
        navigation.addView(tiles);
        TextView attribution = label("© OpenStreetMap contributors", 12, MUTED);
        attribution.setOnClickListener(view -> {
            try {
                startActivity(new Intent(Intent.ACTION_VIEW,
                        Uri.parse("https://www.openstreetmap.org/copyright")));
            } catch (ActivityNotFoundException ignored) {
                // Attribution remains visible without a browser.
            }
        });
        navigation.addView(attribution);
        vehicleCard = card(content);
        vehicleCard.addView(label("Motorcycle CAN", 18, PRIMARY));
        vehicleGauges = new VehicleGauges(this);
        vehicleCard.addView(vehicleGauges, LinearLayout.LayoutParams.MATCH_PARENT, dp(VehicleGauges.HEIGHT_DP));
        vehicleCard.setVisibility(View.GONE);


        setContentView(root);
    }

    private LinearLayout card(LinearLayout parent) {
        var panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        var shape = new GradientDrawable();
        shape.setColor(PANEL);
        shape.setCornerRadius(dp(14));
        panel.setBackground(shape);
        panel.setPadding(dp(12), dp(10), dp(12), dp(10));
        var layout = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        layout.topMargin = dp(12);
        parent.addView(panel, layout);
        return panel;
    }

    private TextView label(String text, int size, int color) {
        var view = new TextView(this);
        view.setText(text);
        view.setTextSize(size);
        view.setTextColor(color);
        view.setPadding(dp(4), dp(3), dp(4), dp(4));
        return view;
    }

    private Button button(String text, Runnable action) {
        var button = new Button(this);
        button.setAllCaps(false);
        button.setText(text);
        button.setTextColor(PRIMARY);
        button.setBackgroundTintList(android.content.res.ColorStateList.valueOf(0xff26363e));
        button.setPadding(dp(4), 0, dp(4), 0);
        button.setMinHeight(dp(48));
        button.setOnClickListener(view -> action.run());
        return button;
    }

    private Button control(LinearLayout row, String text, Runnable action) {
        Button button = button(text, action);
        row.addView(button, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1));
        return button;
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    private void load(int restoredTime) {
        String saved = getIntent().getStringExtra(EXTRA_SAVED_FILE);
        Uri document = getIntent().getData();
        String name = saved == null ? documentName(document) : saved;
        try (InputStream input = openRecording(saved, document)) {
            ReplayLog loaded = ReplayLog.read(input);
            main.post(() -> {
                if (!isDestroyed() && !isFinishing()) {
                    showRecording(name, loaded, restoredTime);
                }
            });
        } catch (IOException | SecurityException error) {
            main.post(() -> {
                if (!isDestroyed() && !isFinishing()) {
                    String detail = error.getLocalizedMessage();
                    message.setText(detail == null ? "Could not read the recording." : detail);
                }
            });
        }
    }

    private InputStream openRecording(String saved, Uri document) throws IOException {
        if (saved != null && saved.equals(new File(saved).getName())) {
            File source = new File(new File(getFilesDir(), "recordings"), saved);
            return Files.newInputStream(source.toPath());
        }
        if (document != null) {
            InputStream stream = getContentResolver().openInputStream(document);
            if (stream != null) {
                return stream;
            }
        }
        throw new IOException("Could not open the recording.");
    }

    private String documentName(Uri document) {
        if (document != null) {
            try (var result = getContentResolver().query(document,
                    new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
                if (result != null && result.moveToFirst() && !result.isNull(0)) {
                    return result.getString(0);
                }
            } catch (RuntimeException ignored) {
                // A provider can allow reading the document without providing its display name.
            }
        }
        return "MotoLog recording";
    }

    private void showRecording(String name, ReplayLog loaded, int restoredTime) {
        log = loaded;
        title.setText(name);
        message.setVisibility(loaded.partial ? View.VISIBLE : View.GONE);
        message.setText("Recovered through the last complete packet.");
        slider.setMax(Math.max(1, log.durationMs));
        slider.setEnabled(log.durationMs > 0);
        slider.setKeyProgressIncrement(1_000);
        gauges.setLeanAvailable(log.hasLean());
        stats.setText(log.summary());
        history.load(log);
        vehicleCard.setVisibility(log.hasVehicle() ? View.VISIBLE : View.GONE);
        map.setReplayRoute(log.route);
        boolean hasMarks = !log.markerTimes.isEmpty();
        markers.setVisibility(hasMarks ? View.VISIBLE : View.GONE);
        eventControls.setVisibility(hasMarks ? View.VISIBLE : View.GONE);
        seek(restoredTime);
    }

    private void togglePlayback() {
        if (playing) {
            pause();
        } else if (log != null && log.durationMs != 0) {
            if (cursorMs == log.durationMs) {
                seek(0);
            }
            startPlayback();
        }
    }

    private void startPlayback() {
        playing = true;
        playbackStarted = SystemClock.elapsedRealtime();
        playbackOffsetMs = cursorMs;
        play.setText("Pause");
        main.removeCallbacks(frame);
        main.post(frame);
    }

    private void pause() {
        main.removeCallbacks(frame);
        playing = false;
        play.setText("Play");
    }

    private void jump(long timeMs) {
        if (log == null) {
            return;
        }
        seek(timeMs);
        if (playing && cursorMs == log.durationMs) {
            pause();
        } else if (playing) {
            playbackStarted = SystemClock.elapsedRealtime();
            playbackOffsetMs = cursorMs;
        }
    }

    private void seek(long timeMs) {
        cursorMs = (int) Math.max(0, Math.min(log.durationMs, timeMs));
        slider.setProgress(cursorMs);
        if (displayedTime != cursorMs / 100 || cursorMs == log.durationMs) {
            displayedTime = cursorMs / 100;
            clock.setText(String.format(Locale.ROOT, "%s / %s", timeText(cursorMs), timeText(log.durationMs)));
        }
        Telemetry.Frame sample = log.at(cursorMs);
        gauges.show(sample.position(), sample.lean(), sample.engine(), sample.vehicle());
        vehicleGauges.show(sample.vehicle(), sample.engine());
        history.seek(cursorMs);
        map.showReplayPosition(sample.position());
        updateButtons();
    }

    private static String timeText(int timeMs) {
        int seconds = timeMs / 1_000;
        return String.format(Locale.ROOT, "%d:%02d.%d", seconds / 60, seconds % 60, timeMs / 100 % 10);
    }

    private int markerIndex(int direction) {
        if (log == null) {
            return -1;
        }
        int found = Collections.binarySearch(log.markerTimes, cursorMs);
        int index = found >= 0 ? found + direction : -found - (direction > 0 ? 1 : 2);
        return index >= 0 && index < log.markerTimes.size() ? index : -1;
    }

    private void jumpToMarker(int direction) {
        int index = markerIndex(direction);
        if (index >= 0) {
            jump(log.markerTimes.get(index));
        }
    }

    private void updateButtons() {
        play.setEnabled(log != null && log.durationMs != 0);
        backward.setEnabled(cursorMs > 0);
        forward.setEnabled(log != null && cursorMs < log.durationMs);
        previousMarker.setEnabled(markerIndex(-1) >= 0);
        nextMarker.setEnabled(markerIndex(1) >= 0);
    }

    @Override protected void onStart() {
        super.onStart();
        map.setActive(true);
    }

    @Override protected void onStop() {
        pause();
        resumeAfterDrag = false;
        map.setActive(false);
        super.onStop();
    }

    @Override protected void onSaveInstanceState(Bundle state) {
        super.onSaveInstanceState(state);
        state.putInt("replay_time_ms", cursorMs);
    }

    @Override protected void onDestroy() {
        main.removeCallbacksAndMessages(null);
        disk.shutdownNow();
        map.close();
        super.onDestroy();
    }

    private final class MarkerTrack extends View {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);

        MarkerTrack() {
            super(ReplayActivity.this);
            setContentDescription("Recorded event marks");
            paint.setColor(MARKER);
        }

        @Override protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            if (log == null) {
                return;
            }
            int left = slider.getPaddingLeft();
            int span = getWidth() - left - slider.getPaddingRight();
            float radius = dp(2);
            List<Integer> times = log.markerTimes;
            // Draw one mark per visible column when events are close together.
            float previous = -Float.MAX_VALUE;
            for (int time : times) {
                float x = left + span * (time / (float) Math.max(1, log.durationMs));
                if (x - previous >= radius) {
                    canvas.drawCircle(x, getHeight() / 2f, radius, paint);
                    previous = x;
                }
            }
        }
    }
}
