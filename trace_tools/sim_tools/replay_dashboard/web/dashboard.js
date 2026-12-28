"use strict";

const $ = id => document.getElementById(id);
const colors = {ink: "#e5edf8", dim: "#9eacc2", grid: "#344158",
                mint: "#58e3c2", amber: "#ffbb74", violet: "#b4a2ff", blue: "#75aaff"};
const modeNames = ["Initializing", "Gyro only", "Gravity aided", "GPS aided"];
const maxRpm = 12000, redlineRpm = 10500;
const video = $("video");
let ride, position = 0, playing = false, previousFrame = 0;
let currentFile, currentSample = true, videoURL, videoStarting = false;
let chartView, routePoints = [], mapView = {zoom: 1, x: 0, y: 0}, mapPixels;
let loading = false;

const clamp = (x, min, max) => Math.max(min, Math.min(max, x));
const radians = degrees => degrees * Math.PI / 180;
const number = (v, digits = 1) => Number.isFinite(v) ? v.toFixed(digits) : "—";
const formatted = (v, suffix = "", digits = 1) => Number.isFinite(v) ? number(v, digits) + suffix : "—";

function timeText(seconds) {
    const tenths = Math.floor(Math.max(0, seconds) * 10 + 0.0001);
    return String(Math.floor(tenths / 600)).padStart(2, "0") + ":" +
        String((tenths % 600) / 10 | 0).padStart(2, "0") + "." + tenths % 10;
}

function indexAfter(rows, t) {
    let lo = 0, hi = rows.length;
    while (lo < hi) {
        const mid = (lo + hi) >>> 1;
        if (rows[mid][0] <= t) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

function at(rows, t, columns, gap = 0.5) {
    const i = indexAfter(rows, t), left = rows[i - 1], right = rows[i];
    if (!left || t - left[0] > gap) return columns.map(() => null);
    if (!right || right[0] - left[0] > gap) return columns.map(c => left[c]);
    const scale = (t - left[0]) / (right[0] - left[0]);
    return columns.map(c => Number.isFinite(left[c]) && Number.isFinite(right[c])
        ? left[c] + (right[c] - left[c]) * scale : null);
}

function drawSurface(canvas) {
    const {width: w, height: h} = canvas.getBoundingClientRect();
    const ratio = Math.min(window.devicePixelRatio || 1, 2);
    const width = Math.max(1, Math.round(w * ratio)), height = Math.max(1, Math.round(h * ratio));
    if (canvas.width !== width || canvas.height !== height) {
        canvas.width = width;
        canvas.height = height;
    }
    const ctx = canvas.getContext("2d");
    ctx.setTransform(ratio, 0, 0, ratio, 0, 0);
    ctx.clearRect(0, 0, w, h);
    ctx.font = "11px Segoe UI, sans-serif";
    return {ctx, w, h};
}

function line(ctx, x1, y1, x2, y2, color, width = 1) {
    ctx.strokeStyle = color;
    ctx.lineWidth = width;
    ctx.beginPath();
    ctx.moveTo(x1, y1);
    ctx.lineTo(x2, y2);
    ctx.stroke();
}

function circle(ctx, x, y, radius, stroke) {
    ctx.beginPath();
    ctx.arc(x, y, radius, 0, Math.PI * 2);
    ctx.strokeStyle = stroke;
    ctx.lineWidth = 1;
    ctx.stroke();
}

function drawHorizon(roll, pitch) {
    const {ctx, w, h} = drawSurface($("horizon"));
    const r = Math.min(h * 0.42, w * 0.36), x = w / 2, y = h / 2 + 3;
    ctx.save();
    ctx.beginPath();
    ctx.arc(x, y, r, 0, Math.PI * 2);
    ctx.clip();
    ctx.fillStyle = "#294665";
    ctx.fillRect(x - r, y - r, r * 2, r * 2);
    if (roll !== null && pitch !== null) {
        ctx.translate(x, y);
        ctx.rotate(-radians(roll));
        const offset = clamp(pitch, -35, 35) * 1.65;
        ctx.fillStyle = "#784e36";
        ctx.fillRect(-3 * r, offset, 6 * r, 4 * r);
        line(ctx, -2 * r, offset, 2 * r, offset, "#e4ecea", 2);
        for (const step of [-28, -14, 14, 28]) {
            const len = Math.abs(step) === 14 ? 13 : 7;
            line(ctx, -len, offset + step, len, offset + step, "#ecf4eb9c");
        }
    }
    ctx.restore();
    circle(ctx, x, y, r, colors.mint);
    for (const deg of [-60, -45, -30, -15, 0, 15, 30, 45, 60]) {
        const theta = radians(deg), s = Math.sin(theta), c = Math.cos(theta);
        const inset = deg % 30 ? 4 : 7;
        line(ctx, x + r * s, y - r * c, x + (r - inset) * s, y - (r - inset) * c, colors.ink);
    }
    line(ctx, x - 25, y, x - 7, y, colors.mint, 2);
    line(ctx, x + 7, y, x + 25, y, colors.mint, 2);
    circle(ctx, x, y, 3, colors.mint);
    if (roll === null) {
        ctx.fillStyle = colors.ink;
        ctx.textAlign = "center";
        ctx.fillText("No attitude", x, y + 23);
    }
}

function drawFriction(long, lat) {
    const {ctx, w, h} = drawSurface($("gg"));
    const r = Math.min(h * 0.40, w * 0.39), x = w / 2, y = h / 2 + 2;
    const gScale = Math.max(1.25, Math.ceil(Math.hypot(long ?? 0, lat ?? 0) * 2) / 2);
    const unit = r / gScale;
    line(ctx, x - r - 10, y, x + r + 10, y, colors.grid);
    line(ctx, x, y - r - 7, x, y + r + 7, colors.grid);
    circle(ctx, x, y, unit / 2, "#344157");
    circle(ctx, x, y, unit, "#67819c");
    ctx.fillStyle = colors.dim;
    ctx.textAlign = "center";
    ctx.fillText("Accel", x, 12);
    ctx.fillText("Brake", x, h - 2);
    ctx.fillText("L", x - r - 15, y + 4);
    ctx.fillText("R", x + r + 15, y + 4);
    ctx.textAlign = "left";
    ctx.fillText("1 g", x + unit * 0.72, y - unit * 0.75);
    if (long !== null && lat !== null) {
        const end = indexAfter(ride.force, position);
        for (let i = indexAfter(ride.force, position - 2.5); i < end; i += 2) {
            const [t, forward, right] = ride.force[i];
            if (forward === null || right === null || Math.hypot(forward, right) > gScale * 1.12) continue;
            ctx.globalAlpha = clamp((t - position + 2.5) / 2.5, 0.06, 0.9);
            ctx.fillStyle = forward < 0 ? colors.amber : colors.mint;
            ctx.beginPath();
            ctx.arc(x + right * unit, y - forward * unit, 2, 0, Math.PI * 2);
            ctx.fill();
        }
        ctx.globalAlpha = 1;
        ctx.fillStyle = colors.ink;
        ctx.beginPath();
        ctx.arc(x + lat * unit, y - long * unit, 4, 0, Math.PI * 2);
        ctx.fill();
    } else {
        ctx.textAlign = "center";
        ctx.fillText("No acceleration", x, y - 10);
    }
}

function prepareRoute() {
    mapView = {zoom: 1, x: 0, y: 0};
    if (!ride.route.length) {
        routePoints = [];
        return;
    }
    const [, lat0, lon0] = ride.route[0];
    routePoints = ride.route.map(([t, lat, lon, kmh]) => [t,
        ((lon - lon0 + 540) % 360 - 180) * 111195 * Math.cos(radians(lat0)),
        (lat - lat0) * 111195, kmh]);
}

function routeColor(point) {
    const speed = $("map-color").value === "speed";
    const value = speed ? point[3] : at(ride.attitude, point[0], [1])[0];
    if (!Number.isFinite(value)) return "#71829b";
    if (speed) return `hsl(${190 - 155 * clamp(value / Math.max(ride.maxima[2] || 1, 1), 0, 1)} 85% 64%)`;
    const magnitude = clamp(Math.abs(value) / 45, 0, 1);
    return `hsl(${value < 0 ? 164 + magnitude * 95 : 164 - magnitude * 130} 78% 66%)`;
}

function drawMap() {
    const {ctx, w, h} = drawSurface($("map"));
    for (let x = w / 2 % 30; x < w; x += 30) line(ctx, x, 0, x, h, "#1c2a3e");
    for (let y = h / 2 % 30; y < h; y += 30) line(ctx, 0, y, w, y, "#1c2a3e");
    if (!routePoints.length) {
        mapPixels = null;
        ctx.fillStyle = colors.dim;
        ctx.textAlign = "center";
        ctx.fillText("No GPS positions in this capture", w / 2, h / 2);
        $("map-legend").textContent = "";
        return;
    }
    const bounds = routePoints.reduce(([x0, x1, y0, y1], [, x, y]) =>
        [Math.min(x, x0), Math.max(x, x1), Math.min(y, y0), Math.max(y, y1)],
        [Infinity, -Infinity, Infinity, -Infinity]);
    const [x0, x1, y0, y1] = bounds;
    const scale = Math.min((w - 48) / Math.max(10, x1 - x0), (h - 40) / Math.max(10, y1 - y0)) * mapView.zoom;
    const project = (x, y) => [w / 2 + mapView.x + (x - (x0 + x1) / 2) * scale,
                               h / 2 + mapView.y - (y - (y0 + y1) / 2) * scale];
    const points = routePoints.map(([t, x, y]) => [t, ...project(x, y)]);
    mapPixels = {points, project};
    ctx.lineCap = "round";
    for (let i = 1; i < points.length; i++) {
        const [t, x, y] = points[i];
        const [prev, px, py] = points[i - 1];
        if (t - prev <= 2) line(ctx, px, py, x, y, routeColor(routePoints[i]), 3.5);
    }
    ctx.fillStyle = colors.dim;
    ctx.fillText("N ↑", 12, 17);
    const meters = 10 ** Math.floor(Math.log10(75 / Math.max(scale, 0.000001)));
    line(ctx, 12, h - 12, 12 + meters * scale, h - 12, colors.dim, 2);
    ctx.fillText(`${meters} m`, 12, h - 19);
    $("map-legend").textContent = $("map-color").value === "speed" ? "Blue → amber · faster" : "Violet · left   Amber · right";
}

const tracks = [
    {id: "chart-attitude", data: "attitude", columns: [1, 2], colors: [colors.mint, colors.amber],
     bounds: [-50, 50], gap: 0.5, label: "No attitude samples"},
    {id: "chart-speed", data: "speed", columns: [1], colors: [colors.blue],
     bounds: [0, 40], gap: 2, label: "No speed samples"},
    {id: "chart-force", data: "force", columns: [1], colors: [colors.violet],
     bounds: [-0.5, 0.5], gap: 0.5, label: "No acceleration samples"},
    {id: "chart-mode", data: "attitude", columns: [3], colors: [colors.mint],
     bounds: [0, 4], gap: 0.5, label: "No EKF status samples", steps: true},
];
const chartMargin = {left: 42, right: 12, top: 8, bottom: 21};

function chartPlots() {
    for (const track of tracks) {
        const {ctx, w, h} = drawSurface($(track.id));
        const m = chartMargin, x = t => m.left + (t - chartView[0]) * (w - m.left - m.right) / (chartView[1] - chartView[0]);
        const rows = ride[track.data];
        const lo = Math.max(0, indexAfter(rows, chartView[0]) - 1);
        const hi = Math.min(rows.length, indexAfter(rows, chartView[1]) + 1);
        const visible = rows.slice(lo, hi);
        const compare = track.id === "chart-attitude" ? ride.compare.slice(
            Math.max(0, indexAfter(ride.compare, chartView[0]) - 1), indexAfter(ride.compare, chartView[1]) + 1) : [];
        let [min, max] = track.bounds;
        for (const row of [...visible, ...compare]) for (const c of track.columns) {
            if (Number.isFinite(row[c])) {
                min = Math.min(min, row[c]);
                max = Math.max(max, row[c]);
            }
        }
        const y = v => h - m.bottom - (v - min) * (h - m.top - m.bottom) / (max - min);
        ctx.fillStyle = colors.dim;
        ctx.textAlign = "center";
        for (let tick = 0; tick <= 4; tick++) {
            const t = chartView[0] + (chartView[1] - chartView[0]) * tick / 4;
            line(ctx, x(t), m.top, x(t), h - m.bottom, colors.grid);
            ctx.fillText(timeText(t).split(".")[0], x(t), h - 5);
        }
        ctx.textAlign = "right";
        const ticks = track.steps ? [[1, "Gyro"], [2, "Grav"], [3, "GPS"]] :
            [min, (min + max) / 2, max].map(v => [v, number(v, track.id === "chart-force" ? 1 : 0)]);
        for (const [v, label] of ticks) {
            line(ctx, m.left, y(v), w - m.right, y(v), colors.grid);
            ctx.fillText(label, m.left - 5, y(v) + 3);
        }
        ctx.save();
        ctx.beginPath(); ctx.rect(m.left, m.top, w - m.left - m.right, h - m.top - m.bottom); ctx.clip();
        if (track.steps) {
            ctx.fillStyle = "#ffbb7470";
            for (let i = 1; i < visible.length; i++) {
                const prev = visible[i - 1], current = visible[i];
                if (prev[4] && current[0] - prev[0] < track.gap) {
                    ctx.fillRect(x(prev[0]), m.top, Math.max(1, x(current[0]) - x(prev[0])), 5);
                }
            }
        }
        const paint = (samples, dashed) => track.columns.forEach((column, i) => {
            ctx.setLineDash(dashed ? [3, 3] : []);
            ctx.lineWidth = dashed ? 1.05 : 1.55;
            ctx.strokeStyle = track.colors[i];
            ctx.globalAlpha = dashed ? 0.60 : 1;
            ctx.beginPath();
            let previous = null;
            for (const row of samples) {
                if (!Number.isFinite(row[column])) {
                    previous = null;
                    continue;
                }
                if (!previous || row[0] - previous[0] > track.gap) ctx.moveTo(x(row[0]), y(row[column]));
                else {
                    if (track.steps) ctx.lineTo(x(row[0]), y(previous[column]));
                    ctx.lineTo(x(row[0]), y(row[column]));
                }
                previous = row;
            }
            ctx.stroke();
        });
        paint(visible, false);
        if (compare.length) paint(compare, true);
        ctx.restore();
        if (!rows.length) {
            ctx.textAlign = "center";
            ctx.fillText(track.label, w / 2, h / 2);
        }
    }
}

function syncVideo(force = false) {
    if (!videoURL || !Number.isFinite(video.duration)) return;
    const target = position + Number($("offset").value);
    const inside = target >= 0 && target < video.duration;
    if (force || Math.abs(video.currentTime - target) > 0.18) {
        video.currentTime = clamp(target, 0, video.duration);
    }
    if (playing && inside && video.paused && !videoStarting) {
        videoStarting = true;
        video.play().catch(() => {
            setStatus("The browser could not play this MP4. Check its video codec.");
            setPlaying(false);
        }).finally(() => { videoStarting = false; });
    } else if (!playing || !inside) {
        video.pause();
    }
}

function renderStreet(gpsSpeed) {
    const engineTrack = ride.engine || [];
    const vehicleTrack = ride.vehicle || [];
    $("street-card").hidden = !engineTrack.length && !vehicleTrack.length;
    if ($("street-card").hidden) return;
    const engine = engineTrack[indexAfter(engineTrack, position) - 1];
    const fresh = engine && position - engine[0] <= 0.5;
    const rpm = fresh ? engine[1] : null;
    const gear = fresh ? engine[2] : null;
    const sample = vehicleTrack[indexAfter(vehicleTrack, position) - 1];
    const vehicle = sample && position - sample[0] <= 1 ? sample[1] : {};
    const speed = vehicle.front ?? vehicle.rear ?? gpsSpeed;
    const source = vehicle.front != null ? "FRONT WHEEL" : vehicle.rear != null ? "REAR WHEEL"
        : gpsSpeed != null ? "GPS SPEED" : "WHEEL SPEED";
    $("street-rpm").textContent = number(rpm, 0) + " RPM";
    $("street-rpm").classList.toggle("redline", rpm >= redlineRpm);
    $("street-speed").textContent = number(speed, 0);
    $("street-speed-source").textContent = source;
    $("street-gear").textContent = gear === 0 ? "N" : gear >= 1 && gear <= 6 ? gear : "—";
    $("street-gear").classList.toggle("neutral", gear === 0);
    $("street-neutral").classList.toggle("neutral", gear === 0);
    $("street-gear-state").textContent = gear === 0 ? "NEUTRAL" : gear === 7 ? "SHIFTING"
        : gear >= 1 && gear <= 6 ? "ENGAGED" : "UNAVAILABLE";
    $("street-coolant").textContent = number(vehicle.water, 0) + " °C";
    $("street-air").textContent = number(vehicle.air, 0) + " °C";
    $("street-power").textContent = number(vehicle.pwr_dash ?? vehicle.pwr, 0);
    $("street-tcs").textContent = number(vehicle.tcs, 0);
    $("street-decel-label").textContent = vehicle.brake ? "BRAKE" : "DECEL";
    $("street-decel").textContent = number(vehicle.decel, 1);
    const tach = $("street-tach");
    const sweep = clamp(rpm ?? 0, 0, maxRpm);
    tach.setAttribute("aria-valuenow", sweep);
    tach.setAttribute("aria-valuetext", rpm == null ? "No engine data" : number(rpm, 0) + " RPM");
    for (let i = 0; i < tach.children.length; i++) {
        tach.children[i].style.setProperty("--fill", clamp((sweep - i * 250) / 250, 0, 1) * 100 + "%");
    }
    const bars = $("street-decel-bars").children;
    for (let i = 0; i < bars.length; i++) bars[i].classList.toggle("lit", vehicle.decel != null && vehicle.decel >= 11.5 - i);
}

function initStreet() {
    for (let i = 0; i < 48; i++) {
        const segment = document.createElement("i");
        segment.style.setProperty("--segment-height", 66 + Math.min(i / 12, 1) * 34 + "%");
        segment.classList.toggle("redline", i >= 42);
        $("street-tach").append(segment);
    }
    for (let i = 0; i <= 12; i++) {
        const label = document.createElement("span");
        label.textContent = i;
        label.classList.toggle("redline", i >= 11);
        $("street-scale").append(label);
    }
    for (let i = 0; i < 12; i++) $("street-decel-bars").append(document.createElement("i"));
}
initStreet();


function renderEngine() {
    const track = ride.engine;
    const sample = track[indexAfter(track, position) - 1];
    const fresh = sample && position - sample[0] <= 0.5;
    const rpm = fresh ? sample[1] : null;
    const gear = fresh ? sample[2] : null;
    const reading = $("engine-rpm");
    const indicator = $("engine-gear");
    const meter = $("rpm-meter");
    const sweep = clamp(rpm ?? 0, 0, maxRpm);
    reading.textContent = number(rpm ?? 0, 0);
    reading.classList.toggle("redline", rpm >= redlineRpm);
    indicator.textContent = gear === 0 ? "N" : gear === 7 ? "↔" : gear ?? "–";
    indicator.classList.toggle("neutral", gear === 0);
    indicator.classList.toggle("unavailable", gear === null);
    meter.style.setProperty("--rpm-fill", `${100 * sweep / maxRpm}%`);
    meter.setAttribute("aria-valuenow", sweep);
    meter.setAttribute("aria-valuetext", rpm === null ? "No engine data" : `${number(rpm, 0)} RPM`);
}

function renderVehicle() {
    const track = ride.vehicle || [];
    $("vehicle-card").hidden = !track.length;
    if (!track.length) return;
    const sample = track[indexAfter(track, position) - 1];
    const v = sample && position - sample[0] <= 1 ? sample[1] : {};
    const show = (id, value, digits = 0) => $(id).textContent = value == null ? "—" : number(value, digits);
    show("can-front", v.front, 1);
    show("can-rear", v.rear, 1);
    $("can-ecu").textContent = v.ecu_gear === 0 ? "N" : v.ecu_gear === 7 ? "↔" : v.ecu_gear ?? "—";
    show("can-tcs", v.tcs);
    show("can-pwr", v.pwr ?? v.pwr_dash);
    show("can-decel", v.decel, 1);
    $("can-decel-bar").value = clamp(v.decel ?? 0, 0, 12);
    show("can-water", v.water, 1);
    show("can-air", v.air, 1);
    show("can-pulses", v.pulses);
    for (const key of ["aps", "tps", "command"]) {
        $("can-" + key).textContent = v[key] == null ? "—" : number(v[key], 1) + "%";
        $("can-" + key + "-bar").value = clamp(v[key] ?? 0, 0, 100);
    }
    const onOff = value => value == null ? "—" : value ? "active" : "idle";
    const yesNo = value => value == null ? "—" : value ? "yes" : "no";
    $("can-start").textContent = "Starter " + onOff(v.starter) + " · First start " + yesNo(v.first_start) + " / Virtual brake " + onOff(v.brake);
    const engine = ride.engine[indexAfter(ride.engine, position) - 1];
    const neutral = engine && position - engine[0] <= 0.5 && engine[1] === 0 && v.neutral != null
        ? v.neutral ? "N" : "in gear" : "—";
    $("can-neutral").textContent = "Neutral switch " + neutral + " · PWR dash " + (v.pwr_dash ?? "—");
}

function render() {
    if (!ride) return;
    $("seek").value = position;
    $("clock").firstChild.textContent = timeText(position) + " ";
    const [roll, pitch] = at(ride.attitude, position, [1, 2]);
    const [speed] = at(ride.speed, position, [1], 1.5);
    const [forward, right] = at(ride.force, position, [1, 2]);
    const current = ride.attitude[indexAfter(ride.attitude, position) - 1];
    const upToDate = current && position - current[0] <= 0.5;
    const wheelie = upToDate && current[4];
    $("mode").textContent = wheelie ? "Wheelie" : upToDate ? (modeNames[current[3]] || "—") : "—";
    $("mode").classList.toggle("wheelie", Boolean(wheelie));
    $("roll").textContent = formatted(roll, "°");
    $("pitch").textContent = formatted(pitch, "°");
    $("speed").textContent = number(speed, 0);
    $("lat-g").textContent = formatted(right, " g", 2);
    $("long-g").textContent = formatted(forward, " g", 2);
    drawHorizon(roll, pitch);
    drawFriction(forward, right);
    renderEngine();
    renderVehicle();
    renderStreet(speed);

    const [east, north] = at(routePoints, position, [1, 2], 2);
    $("bike").hidden = !mapPixels || east === null || north === null;
    if (!$("bike").hidden) {
        const [x, y] = mapPixels.project(east, north);
        $("bike").style.left = `${x}px`;
        $("bike").style.top = `${y}px`;
    }
    for (const track of tracks) {
        const chart = $(track.id).parentElement;
        const cursor = chart.querySelector("i");
        cursor.hidden = position < chartView[0] || position > chartView[1];
        cursor.style.left = `${chartMargin.left + (position - chartView[0]) /
            (chartView[1] - chartView[0]) * (chart.clientWidth - chartMargin.left - chartMargin.right)}px`;
    }
}

function seek(t, reveal = false) {
    if (!ride) return;
    position = clamp(t, 0, ride.duration);
    if (reveal && (position < chartView[0] || position > chartView[1])) resetCharts();
    render();
    syncVideo(true);
}

function setPlaying(value) {
    playing = Boolean(value && ride && ride.duration);
    previousFrame = 0;
    $("play").textContent = playing ? "Ⅱ Pause" : "▶ Play";
    syncVideo(true);
}

function frame(timestamp) {
    if (playing) {
        if (previousFrame) {
            position = Math.min(ride.duration, position + (timestamp - previousFrame) / 1000 * parseFloat($("rate").value));
        }
        previousFrame = timestamp;
        render();
        syncVideo();
        if (position >= ride.duration) setPlaying(false);
    }
    requestAnimationFrame(frame);
}

function resetCharts() {
    chartView = [0, Math.max(ride.duration, 0.01)];
    chartPlots();
}

function renderMarker(marker) {
    const tip = `${marker.label} · ${timeText(marker.t)}${marker.detail ? " · " + marker.detail : ""}`;
    const button = document.createElement("button");
    const tick = document.createElement("button");
    button.className = `highlight ${marker.kind}`;
    tick.className = `tick ${marker.kind}`;
    tick.style.left = `${marker.t / (ride.duration || 1) * 100}%`;
    tick.setAttribute("aria-label", tip);
    button.textContent = marker.label;
    if (marker.detail) {
        const detail = document.createElement("b");
        detail.textContent = marker.detail;
        button.append(detail);
    }
    for (const element of [tick, button]) {
        element.type = "button";
        element.title = tip;
        element.addEventListener("click", () => seek(marker.t, true));
    }
    $("highlights").append(button);
    $("timeline-marks").append(tick);
}

function setStatus(text) {
    $("status").textContent = text;
    $("status").hidden = !text;
}

function setRide(data, keepTime) {
    setPlaying(false);
    ride = data;
    $("ride-name").textContent = data.name;
    $("provenance").textContent = data.details;
    $("seek").max = data.duration || 1;
    $("clock").querySelector("span").textContent = "/ " + timeText(data.duration);
    $("max-l").textContent = formatted(data.maxima[0], "°");
    $("max-r").textContent = formatted(data.maxima[1], "°");
    $("compare-key").hidden = !data.compare.length;
    for (const key of ["highlights", "timeline-marks"]) $(key).replaceChildren();
    for (const marker of data.markers) renderMarker(marker);
    $("play").disabled = !ride.duration;
    $("run-ekf").hidden = !data.native;
    $("view-raw").disabled = !currentFile && !currentSample && !data.startup;
    prepareRoute();
    drawMap();
    resetCharts();
    seek(keepTime ? position : 0);
}

async function load(url, options, file, sample, keepTime) {
    if (loading) return;
    loading = true;
    setPlaying(false);
    $("run-ekf").disabled = true;
    setStatus(options?.method ? "Processing capture…" : "Loading capture…");
    try {
        const response = await fetch(url, options);
        const data = await response.json();
        if (!response.ok) throw new Error(data.error);
        currentFile = file;
        currentSample = sample || (url === "/api/initial" && data.name === "Sample ride · Rhine loop");
        setRide(data, keepTime);
        setStatus("");
    } catch (error) {
        setStatus(String(error.message));
    } finally {
        loading = false;
        $("run-ekf").disabled = !ride?.native || !ride.raw || (!currentFile && !currentSample && !ride.startup);
    }
}

function requestCapture(file, sample, ekf, keepTime) {
    const angles = ["mount-roll", "mount-pitch", "mount-yaw"].map(id => $(id).value || "0");
    const query = new URLSearchParams({name: file?.name || "sample.mlog", sample: sample ? "1" : "0",
                                      startup: !file && !sample && ride?.startup ? "1" : "0",
                                      ekf: ekf ? "1" : "0", mount: angles.join(","),
                                      range: $("accel-range").value});
    return load("/api/load?" + query, {method: "POST", body: file || new Uint8Array()},
                file, sample, keepTime);
}

$("capture").addEventListener("change", event => {
    const file = event.target.files[0];
    if (file) requestCapture(file, false, false, false);
    event.target.value = "";
});
$("sample").addEventListener("click", () => load("/api/sample", null, null, true, false));
$("ekf-form").addEventListener("submit", event => {
    event.preventDefault();
    requestCapture(currentFile, currentSample, true, true);
});
$("view-raw").addEventListener("click", () => requestCapture(currentFile, currentSample, false, true));
$("play").addEventListener("click", () => {
    if (!ride) return;
    if (position >= ride.duration) seek(0);
    setPlaying(!playing);
});
$("seek").addEventListener("input", event => seek(Number(event.target.value)));
$("rate").addEventListener("change", () => { video.playbackRate = parseFloat($("rate").value); });
document.addEventListener("keydown", event => {
    if (!ride || event.target.matches("input, select, button, summary, a") ||
        !["ArrowLeft", "ArrowRight"].includes(event.key)) return;
    event.preventDefault();
    seek(position + (event.key === "ArrowRight" ? 1 : -1) * (event.shiftKey ? 5 : 1), true);
});

$("video-input").addEventListener("change", event => {
    const file = event.target.files[0];
    if (!file) return;
    video.pause();
    if (videoURL) URL.revokeObjectURL(videoURL);
    videoURL = URL.createObjectURL(file);
    video.src = videoURL;
    video.playbackRate = parseFloat($("rate").value);
    video.hidden = false;
    $("video-empty").hidden = true;
});
video.addEventListener("loadedmetadata", () => {
    $("offset").disabled = false;
    syncVideo(true);
});
video.addEventListener("error", () => setStatus("The browser could not read this MP4."));
$("offset").addEventListener("input", () => {
    const offset = Number($("offset").value);
    $("offset-value").textContent = (offset >= 0 ? "+" : "") + offset.toFixed(1) + " s";
    syncVideo(true);
});

function pan(canvas, move, click) {
    let press = null;
    canvas.addEventListener("pointerdown", event => {
        if (event.button !== 0) return;
        press = {x: event.clientX, y: event.clientY, moved: false};
        canvas.setPointerCapture(event.pointerId);
    });
    canvas.addEventListener("pointermove", event => {
        if (!press) return;
        const dx = event.clientX - press.x, dy = event.clientY - press.y;
        if (!press.moved && Math.hypot(dx, dy) < 3) return;
        move(dx, dy);
        press = {x: event.clientX, y: event.clientY, moved: true};
    });
    canvas.addEventListener("pointerup", event => {
        if (press && !press.moved) {
            const rect = canvas.getBoundingClientRect();
            click(event.clientX - rect.left, event.clientY - rect.top);
        }
        press = null;
    });
    canvas.addEventListener("pointercancel", () => { press = null; });
}

function nearestRoute(x, y) {
    let distance = 18 * 18, time = null;
    if (!mapPixels) return null;
    const points = mapPixels.points;
    for (let i = 1; i < points.length; i++) {
        const [t, xx, yy] = points[i], [before, ax, ay] = points[i - 1];
        if (t - before > 2) continue;
        const dx = xx - ax, dy = yy - ay;
        const u = clamp(((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy || 1), 0, 1);
        const d = (x - ax - u * dx) ** 2 + (y - ay - u * dy) ** 2;
        if (d < distance) {
            distance = d;
            time = before + u * (t - before);
        }
    }
    return time;
}

const map = $("map");
$("map-fit").addEventListener("click", () => { if (ride) { prepareRoute(); drawMap(); render(); } });
$("map-color").addEventListener("change", () => { if (ride) drawMap(); });
map.addEventListener("wheel", event => {
    if (!routePoints.length) return;
    event.preventDefault();
    const rect = map.getBoundingClientRect(), zoom = clamp(mapView.zoom * Math.exp(-event.deltaY * 0.002), 0.6, 12);
    const x = event.clientX - rect.left - rect.width / 2, y = event.clientY - rect.top - rect.height / 2;
    mapView.x = x + (mapView.x - x) * zoom / mapView.zoom;
    mapView.y = y + (mapView.y - y) * zoom / mapView.zoom;
    mapView.zoom = zoom;
    drawMap();
    render();
}, {passive: false});
pan(map, (x, y) => {
    if (!ride) return;
    mapView.x += x;
    mapView.y += y;
    drawMap();
    render();
}, (x, y) => {
    const t = nearestRoute(x, y);
    if (t !== null) seek(t, true);
});

function chartWindow(start, span) {
    const limit = Math.max(ride.duration, 0.01);
    const left = clamp(start, 0, Math.max(0, limit - span));
    chartView = [left, left + span];
    chartPlots();
    render();
}

for (const track of tracks) {
    const canvas = $(track.id);
    const fraction = x => clamp((x - chartMargin.left) /
        (canvas.clientWidth - chartMargin.left - chartMargin.right), 0, 1);
    canvas.addEventListener("wheel", event => {
        if (!ride?.duration) return;
        event.preventDefault();
        const point = fraction(event.clientX - canvas.getBoundingClientRect().left);
        const span = chartView[1] - chartView[0];
        const next = clamp(span * Math.exp(event.deltaY * 0.002), Math.min(2, ride.duration), ride.duration);
        chartWindow(chartView[0] + point * (span - next), next);
    }, {passive: false});
    pan(canvas, dx => {
        if (!ride) return;
        const span = chartView[1] - chartView[0];
        chartWindow(chartView[0] - dx * span / canvas.clientWidth, span);
    }, x => { if (ride) seek(chartView[0] + fraction(x) * (chartView[1] - chartView[0])); });
}
$("chart-fit").addEventListener("click", () => { if (ride) { resetCharts(); render(); } });

new ResizeObserver(() => {
    if (ride) { drawMap(); chartPlots(); render(); }
}).observe(document.querySelector("main"));
requestAnimationFrame(frame);
load("/api/initial", null, null, false, false);
