"use strict";

let channels, selected, distanceRows, measuring = false, interval;
const plotLeft = () => $("charts").clientWidth < 600 ? 94 : 162;
const plotWidth = () => $("charts").clientWidth - plotLeft() - 12;
const byDistance = () => $("axis").selectedIndex === 1;
const span = () => chartView[1] - chartView[0];
const distanceAt = t => at(distanceRows, t, [1], Infinity)[0] ?? 0;
const axisAt = t => byDistance() ? distanceAt(t) : t;
const axisEnd = () => Math.max(.01, axisAt(ride.duration));
const plotX = t => plotLeft() + (axisAt(t) - chartView[0]) * plotWidth() / span();

function timeAt(x) {
    const value = clamp(chartView[0] + (x - plotLeft()) * span() / plotWidth(), 0, axisEnd());
    if (!byDistance()) return value;
    if (value <= 0) return 0;
    if (value >= axisEnd()) return ride.duration;
    // Invert the cumulative distance curve, skipping any stationary plateaus.
    let lo = 0, hi = distanceRows.length - 1;
    while (lo + 1 < hi) {
        const mid = (lo + hi) >>> 1;
        if (distanceRows[mid][1] <= value) lo = mid;
        else hi = mid;
    }
    const [a, d] = distanceRows[lo], [b, e] = distanceRows[hi];
    return a + (b - a) * (value - d) / (e - d);
}

function prepareChannels() {
    channels = {};
    function add(id, name, unit, color, rows, key, digits = 1, step = false, gap = .5) {
        const get = typeof key === "function" ? key : row => row[key];
        if (!rows?.some(row => Number.isFinite(get(row)))) return;
        const read = t => {
            const i = indexAfter(rows, t), a = rows[i - 1], b = rows[i];
            if (!a || t - a[0] > gap || !Number.isFinite(get(a))) return null;
            if (step || !b || t === a[0] || b[0] - a[0] > gap) return get(a);
            return Number.isFinite(get(b)) ? get(a) + (get(b) - get(a)) * (t - a[0]) / (b[0] - a[0]) : null;
        };
        channels[id] = {id, name, unit, color, rows, get, digits, step, gap, read};
    }
    const {mint, amber, violet, blue} = colors;
    const can = (key, name, unit, color, digits) =>
        add(key, name, unit, color, ride.vehicle, row => row[1][key], digits, false, 1);
    add("speed", "GNSS speed", "km/h", "#64cfff", ride.speed, 1, 1, false, 1.5);
    add("lean", "Lean", "°", mint, ride.attitude, 1);
    add("pitch", "Pitch", "°", amber, ride.attitude, 2);
    can("tps", "Throttle", "%", "#a4e686");
    can("decel", "Decel", "m/s²", "#ff8e86");
    add("rpm", "Engine", "rpm", violet, ride.engine, 1, 0);
    add("gear", "Gear", "", colors.ink, ride.engine, 2, 0, true);
    can("aps", "Grip", "%", "#f0d275");
    can("command", "Command", "%", mint);
    can("front", "Front wheel", "km/h", blue);
    can("rear", "Rear wheel", "km/h", violet);
    can("air", "Intake", "°C", blue);
    can("water", "Coolant", "°C", amber);
    add("long", "Longitudinal", "g", amber, ride.force, 1, 2);
    add("lat", "Lateral", "g", blue, ride.force, 2, 2);
    ["X", "Y", "Z"].forEach((axis, i) => add("gyro"+axis, "Gyro "+axis, "°/s",
        [blue, violet, mint][i], ride.gyro, row => row[i+1] * 1000 / 32768));
    add("alt", "Altitude", "m", mint, ride.fixes, 1, 1, false, 1.5);
    add("sv", "Satellites", "", violet, ride.fixes, 2, 0, true, 1.5);
    add("accuracy", "Speed accuracy", "m/s", blue, ride.accuracy, 1, 2, false, 1.5);
    add("wheelie", "Wheelie", "", amber, ride.attitude, row => Number(row[4]), 0, true);
    add("aiding", "EKF mode", "", mint, ride.attitude, 3, 0, true);
    add("rawLean", "Logged lean", "°", colors.dim, ride.compare, 1);
    add("rawPitch", "Logged pitch", "°", colors.dim, ride.compare, 2);

    const speed = channels.speed || channels.front || channels.rear;
    distanceRows = [[0, 0]];
    let distance = 0, previous;
    for (const row of speed?.rows || []) {
        const value = speed.get(row);
        if (previous && row[0] - previous[0] <= speed.gap && Number.isFinite(value)) {
            distance += Math.max(0, value + previous[1]) * (row[0] - previous[0]) / 7.2;
        }
        distanceRows.push([row[0], distance]);
        previous = Number.isFinite(value) ? [row[0], value] : null;
    }
    $("axis").selectedIndex = 0;
    $("axis").options[1].disabled = distance < 1;
    $("distance").title = speed ? "Distance integrated from " + speed.name + ", excluding gaps" : "";
    $("choices").replaceChildren();
    for (const c of Object.values(channels)) {
        const label = document.createElement("label"), box = document.createElement("input");
        box.type = "checkbox";
        box.onchange = updateSelection;
        c.box = box;
        label.append(box, c.name + " " + c.unit);
        $("choices").append(label);
    }
    defaultChannels();
}

function defaultChannels() {
    const ids = [channels.speed ? "speed" : channels.front ? "front" : "rear", "lean", "pitch",
        channels.tps ? "tps" : "aps", channels.decel ? "decel" : "long"];
    const list = Object.values(channels);
    for (const c of list) c.box.checked = ids.includes(c.id);
    if (!list.some(c => c.box.checked)) list.slice(0, 4).forEach(c => c.box.checked = true);
    updateSelection();
}

function updateSelection() {
    selected = Object.values(channels).filter(c => c.box.checked);
    for (const c of Object.values(channels)) c.box.disabled = c.box.checked && selected.length === 1;
    $("channel-count").textContent = selected.length;
    $("values").replaceChildren();
    for (const c of selected) {
        const row = document.createElement("div");
        row.style.color = c.color;
        c.output = document.createElement("b");
        row.append(c.name, c.output);
        $("values").append(row);
    }
    $("plots").style.minHeight = Math.max(1, selected.length) * 42 + 24 + "px";
    if (chartView) { chartPlots(); readouts(); }
    compare();
}

function readouts() {
    for (const c of selected) {
        const v = c.read(position);
        c.output.textContent = c.id === "aiding" ? modeNames[v] || "—" : formatted(v, c.unit === "°" ? "°" : c.unit ? " " + c.unit : "", c.digits);
    }
    const x = plotX(position);
    $("cursor").hidden = x < plotLeft() || x > plotLeft() + plotWidth();
    $("cursor").style.left = x + "px";
}

function chartPlots() {
    if (!$("charts").clientWidth || !chartView) return;
    const {ctx, h} = drawSurface($("charts"));
    const left = plotLeft(), width = plotWidth(), height = h - 24;
    const rows = height / selected.length;
    const ticks = Math.max(2, Math.floor(width / 105));
    for (let i = 0; i <= ticks; i++) {
        const x = left + width * i / ticks, value = chartView[0] + span() * i / ticks;
        line(ctx, x, 0, x, height, "#23323c");
        ctx.fillStyle = colors.dim;
        ctx.textAlign = !i ? "left" : i === ticks ? "right" : "center";
        ctx.fillText(byDistance() ? number(value, span() < 10 ? 1 : 0) + " m" : timeText(value), x, height + 16);
    }
    ctx.save();

    if (interval) {
        ctx.save();
        ctx.beginPath();
        ctx.rect(left, 0, width, height);
        ctx.clip();
        ctx.fillStyle = "#75dacf24";
        ctx.fillRect(plotX(interval[0]), 0, plotX(interval[1])-plotX(interval[0]), height);
        for (const t of interval) line(ctx, plotX(t), 0, plotX(t), height, colors.mint);
        ctx.restore();
    }
    const start = timeAt(left), end = timeAt(left + width);
    selected.forEach((c, i) => {
        const other = c.id === "lean" ? channels.rawLean : c.id === "pitch" ? channels.rawPitch : null;
        const layers = other ? [other, c] : [c];
        const ranges = layers.map(layer => [layer, Math.max(0, indexAfter(layer.rows, start)-1),
            Math.min(layer.rows.length, indexAfter(layer.rows, end)+1)]);
        let min = Infinity, max = -Infinity;
        for (const [layer, from, to] of ranges) {
            for (let j = from; j < to; j++) {
                const v = layer.get(layer.rows[j]);
                if (Number.isFinite(v)) { min = Math.min(min, v); max = Math.max(max, v); }
            }
        }
        const top = rows * i;
        line(ctx, left, top + rows, left + width, top + rows, "#283940");
        if (min === Infinity) return;
        if (max === min) { max++; min--; }
        const y = v => top + 6 + (max - v) / (max - min) * (rows - 12);
        if (min < 0 && max > 0) line(ctx, left, y(0), left+width, y(0), "#455965");
        if (left > 100) {
            ctx.fillStyle = colors.dim;
            ctx.textAlign = "right";
            ctx.fillText(number(max,c.digits),left-9,top+13);
            ctx.fillText(number(min,c.digits),left-9,top+rows-5);
        }
        ctx.save();
        ctx.beginPath();
        ctx.rect(left, top, width, rows);
        ctx.clip();
        for (const [layer, from, to] of ranges) {
            ctx.beginPath();
            let last, lastY;
            for (let j = from; j < to; j++) {
                const row = layer.rows[j], t = row[0], v = layer.get(row);
                if (!Number.isFinite(v)) { last = undefined; continue; }
                const px = plotX(t), py = y(v);
                if (last == null || t - last > layer.gap) ctx.moveTo(px, py);
                else {
                    if (layer.step) ctx.lineTo(px, lastY);
                    ctx.lineTo(px, py);
                }
                last = t;
                lastY = py;
            }
            ctx.setLineDash(layer === c ? [] : [4, 4]);
            ctx.lineWidth = 1.6;
            ctx.strokeStyle = layer.color;
            ctx.stroke();
        }
        ctx.restore();
    });
    ctx.restore();
}

function chartWindow(start, width) {
    const size = clamp(width, Math.min(byDistance() ? 2 : .5, axisEnd()), axisEnd());
    start = clamp(start, 0, axisEnd() - size);
    chartView = [start, start + size];
    chartPlots();
    readouts();
}

function resetCharts() { chartWindow(0, axisEnd()); }

function compare() {
    const box = $("comparison");
    box.hidden = !interval;
    if (!interval) return;
    const [a, b] = interval;
    const clear = document.createElement("button");
    clear.textContent = "Clear";
    clear.onclick = () => { interval = null; compare(); chartPlots(); };
    box.replaceChildren(clear, "A " + timeText(a) + " → B " + timeText(b) + " · " +
        number(b-a, 2) + " s · " + number(distanceAt(b)-distanceAt(a)) + " m");
    for (const c of selected) {
        const av = c.read(a), bv = c.read(b);
        const item = document.createElement("span");
        item.style.color = c.color;
        item.textContent = c.name + " " + number(av, c.digits) + " → " + number(bv, c.digits) +
            (av == null || bv == null ? "" : " (Δ " + number(bv-av, c.digits) + " " + c.unit + ")");
        box.append(item);
    }
}

function initCharts() {
    $("defaults").onclick = defaultChannels;
    $("axis").onchange = resetCharts;
    $("chart-fit").onclick = resetCharts;
    $("measure").onclick = () => {
        measuring = !measuring;
        $("measure").setAttribute("aria-pressed", measuring);
        document.querySelector(".hint").textContent = measuring ? "Drag across traces to compare" : "Scroll to zoom · Drag to pan";
    };
    const canvas = $("charts");
    canvas.onwheel = e => {
        if (!ride) return;
        e.preventDefault();
        const width = span() * (e.deltaY > 0 ? 1.25 : .8);
        chartWindow(chartView[0] + (span()-width) * clamp((e.offsetX-plotLeft())/plotWidth(), 0, 1), width);
    };
    drag(canvas, (x, y, startX, startY, dx) => {
        if (!measuring) chartWindow(chartView[0] - dx * span()/plotWidth(), span());
        else {
            setPlaying(false);
            interval = [timeAt(startX), timeAt(x)].sort((a,b) => a-b);
            compare();
            chartPlots();
            seek(timeAt(x));
        }
    }, x => seek(timeAt(x)));
}
