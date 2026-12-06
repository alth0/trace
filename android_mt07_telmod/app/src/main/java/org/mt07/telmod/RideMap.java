package org.mt07.telmod;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.RectF;
import android.net.http.HttpResponseCache;
import android.os.SystemClock;
import android.util.LruCache;
import android.view.MotionEvent;
import android.view.View;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Objects;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** Follow GPS from the board on a Web Mercator map with an in-memory ride trail. */
final class RideMap extends View {
    private static final String TILE_SERVER = "https://tile.openstreetmap.org/";
    private static final String USER_AGENT =
            "MT07-Telemetry/1.5 (+https://github.com/alth0/mt07-esp32s3-telmod)";
    private static final int TRAIL_LIMIT = 4_096;
    private static final int MAX_TILE_BYTES = 512 * 1024;
    private static final int TRAIL = 0xff25c8af;
    private static final int GRID = 0xff294050;

    private record Point(double x, double y) {
        static Point from(Telemetry.Position fix) {
            double latitude = Math.max(-85.05112878, Math.min(85.05112878, fix.latitude() / 1e7));
            double sin = Math.sin(Math.toRadians(latitude));
            return new Point((fix.longitude() / 1e7 + 180) / 360,
                    0.5 - Math.log((1 + sin) / (1 - sin)) / (4 * Math.PI));
        }
    }

    private record Tile(int zoom, int x, int y) {}

    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Path trailPath = new Path();
    private final Rect visible = new Rect();
    private final RectF destination = new RectF();
    private final ArrayDeque<Point> trail = new ArrayDeque<>();
    private List<Point> replayRoute;
    private final LruCache<Tile, Bitmap> tiles = new LruCache<>(32);
    private final LruCache<Tile, Long> failed = new LruCache<>(32);
    private final Set<Tile> pending = new HashSet<>();
    private final ExecutorService download = Executors.newSingleThreadExecutor();
    private final File cacheDirectory;
    private final float density;
    private final int tileSize;
    private boolean tilesEnabled;
    private boolean active;
    private boolean following = true;
    private boolean valid;
    private Point current;
    private Point center;
    private int zoom = 16;
    private float dragX;
    private float dragY;

    RideMap(Context context) {
        super(context);
        density = getResources().getDisplayMetrics().density;
        tileSize = Math.round(220 * density);
        cacheDirectory = new File(context.getCacheDir(), "map-tiles");
        setContentDescription("Live GPS position and route");
    }

    void show(Telemetry.Position sample) {
        boolean previous = valid;
        valid = sample != null && sample.valid();
        if (!valid) {
            if (previous) {
                invalidate();
            }
            return;
        }
        Point next = Point.from(sample);
        if (next.equals(current) && previous) {
            return;
        }
        Point last = trail.peekLast();
        // Keep roughly one point per two meters so long stationary periods use no trail space.
        if (last == null || Math.hypot(wrap(next.x - last.x), next.y - last.y) >= 5e-8) {
            if (trail.size() == TRAIL_LIMIT) {
                trail.removeFirst();
            }
            trail.addLast(next);
        }
        current = next;
        if (following || center == null) {
            center = current;
        }
        invalidate();
    }

    void clear() {
        trail.clear();
        replayRoute = null;
        current = null;
        center = null;
        valid = false;
        following = true;
        invalidate();
    }

    void setReplayRoute(List<Telemetry.Position> positions) {
        var points = new ArrayList<Point>(positions.size());
        for (Telemetry.Position position : positions) {
            points.add(position == null ? null : Point.from(position));
        }
        replayRoute = points;
        if (center == null && !points.isEmpty()) {
            center = points.get(0);
        }
        setContentDescription("Recorded GPS position and route");
        invalidate();
    }

    void showReplayPosition(Telemetry.Position position) {
        Point next = position == null || !position.valid() ? null : Point.from(position);
        if (Objects.equals(current, next)) {
            return;
        }
        current = next;
        valid = current != null;
        if (current != null && (following || center == null)) {
            center = current;
        }
        invalidate();
    }

    void zoomBy(int step) {
        zoom = Math.max(3, Math.min(19, zoom + step));
        invalidate();
    }

    void follow() {
        following = true;
        if (current != null) {
            center = current;
        }
        invalidate();
    }

    boolean toggleTiles() {
        tilesEnabled = !tilesEnabled;
        invalidate();
        return tilesEnabled;
    }

    void setActive(boolean active) {
        this.active = active;
        invalidate();
    }

    void close() {
        active = false;
        download.shutdownNow();
    }

    @Override protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        canvas.drawColor(0xff142330);
        if (!getLocalVisibleRect(visible)) {
            return;
        }
        if (center == null) {
            message(canvas, replayRoute == null ? "Waiting for a GPS fix" : "No recorded GPS fix");
            return;
        }
        drawTiles(canvas);
        drawTrail(canvas);
    }

    private void drawTiles(Canvas canvas) {
        int side = 1 << zoom;
        double originX = center.x * side - getWidth() / (2.0 * tileSize);
        double originY = center.y * side - getHeight() / (2.0 * tileSize);
        int firstX = (int) Math.floor(originX + visible.left / (double) tileSize);
        int firstY = Math.max(0, (int) Math.floor(originY + visible.top / (double) tileSize));
        int lastX = (int) Math.ceil(originX + visible.right / (double) tileSize);
        int lastY = Math.min(side, (int) Math.ceil(originY + visible.bottom / (double) tileSize));
        for (int y = firstY; y < lastY; y++) {
            for (int x = firstX; x < lastX; x++) {
                float left = (float) ((x - originX) * tileSize);
                float top = (float) ((y - originY) * tileSize);
                destination.set(left, top, left + tileSize, top + tileSize);
                Tile key = new Tile(zoom, Math.floorMod(x, side), y);
                Bitmap bitmap = tilesEnabled ? tiles.get(key) : null;
                if (bitmap == null) {
                    paint.setColor(GRID);
                    paint.setStyle(Paint.Style.STROKE);
                    paint.setStrokeWidth(density);
                    canvas.drawRect(destination, paint);
                    if (tilesEnabled && active) {
                        request(key);
                    }
                } else {
                    paint.setStyle(Paint.Style.FILL);
                    canvas.drawBitmap(bitmap, null, destination, paint);
                }
            }
        }
    }

    private void drawTrail(Canvas canvas) {
        double scale = (double) tileSize * (1 << zoom);
        trailPath.rewind();
        boolean first = true;
        Iterable<Point> route = replayRoute == null ? trail : replayRoute;
        for (Point point : route) {
            if (point == null) {
                first = true;
                continue;
            }
            float x = screenX(point, scale);
            float y = screenY(point, scale);
            if (first) {
                trailPath.moveTo(x, y);
                first = false;
            } else {
                trailPath.lineTo(x, y);
            }
        }
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeCap(Paint.Cap.ROUND);
        paint.setStrokeJoin(Paint.Join.ROUND);
        paint.setColor(0xff122836);
        paint.setStrokeWidth(6 * density);
        canvas.drawPath(trailPath, paint);
        paint.setColor(TRAIL);
        paint.setStrokeWidth(3 * density);
        canvas.drawPath(trailPath, paint);
        if (current == null) {
            return;
        }
        paint.setStyle(Paint.Style.FILL);
        float x = screenX(current, scale);
        float y = screenY(current, scale);
        paint.setColor(0xfff3fcff);
        canvas.drawCircle(x, y, 7 * density, paint);
        paint.setColor(valid ? 0xff007e72 : 0xff708490);
        canvas.drawCircle(x, y, 5 * density, paint);
    }

    private float screenX(Point point, double scale) {
        return (float) (getWidth() * 0.5 + wrap(point.x - center.x) * scale);
    }

    private float screenY(Point point, double scale) {
        return (float) (getHeight() * 0.5 + (point.y - center.y) * scale);
    }

    private static double wrap(double difference) {
        return difference - Math.rint(difference);
    }

    private void message(Canvas canvas, String text) {
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(0xffb7ccda);
        paint.setTextSize(15 * density);
        paint.setTextAlign(Paint.Align.CENTER);
        canvas.drawText(text, getWidth() / 2f, getHeight() / 2f, paint);
    }

    private void request(Tile tile) {
        Long retryAt = failed.get(tile);
        if (!pending.isEmpty() || (retryAt != null && retryAt > SystemClock.elapsedRealtime())
                || !pending.add(tile)) {
            return;
        }
        download.execute(() -> {
            Bitmap bitmap = load(tile);
            post(() -> {
                pending.remove(tile);
                if (bitmap == null) {
                    failed.put(tile, SystemClock.elapsedRealtime() + 60_000);
                } else {
                    failed.remove(tile);
                    tiles.put(tile, bitmap);
                }
                invalidate();
            });
        });
    }

    private Bitmap load(Tile tile) {
        HttpURLConnection connection = null;
        try {
            if (HttpResponseCache.getInstalled() == null) {
                HttpResponseCache.install(cacheDirectory, 32L * 1024 * 1024);
            }
            URL url = new URL(TILE_SERVER + tile.zoom + "/" + tile.x + "/" + tile.y + ".png");
            connection = (HttpURLConnection) url.openConnection();
            connection.setRequestProperty("User-Agent", USER_AGENT);
            connection.setConnectTimeout(5_000);
            connection.setReadTimeout(5_000);
            try (InputStream stream = connection.getInputStream()) {
                var bytes = new ByteArrayOutputStream();
                byte[] buffer = new byte[8_192];
                int count;
                while ((count = stream.read(buffer)) != -1) {
                    if (bytes.size() + count > MAX_TILE_BYTES) {
                        return null;
                    }
                    bytes.write(buffer, 0, count);
                }
                byte[] png = bytes.toByteArray();
                return BitmapFactory.decodeByteArray(png, 0, png.length);
            }
        } catch (IOException error) {
            return null;
        } finally {
            if (connection != null) {
                connection.disconnect();
            }
        }
    }

    @Override public boolean onTouchEvent(MotionEvent event) {
        if (center == null) {
            return false;
        }
        switch (event.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                getParent().requestDisallowInterceptTouchEvent(true);
                dragX = event.getX();
                dragY = event.getY();
                return true;
            case MotionEvent.ACTION_MOVE:
                double scale = (double) tileSize * (1 << zoom);
                center = new Point(center.x + (dragX - event.getX()) / scale,
                        Math.max(0, Math.min(1, center.y + (dragY - event.getY()) / scale)));
                dragX = event.getX();
                dragY = event.getY();
                following = false;
                invalidate();
                return true;
            case MotionEvent.ACTION_UP:
                performClick();
                return true;
            case MotionEvent.ACTION_CANCEL:
                return true;
            default:
                return false;
        }
    }

    @Override public boolean performClick() {
        return super.performClick();
    }
}
