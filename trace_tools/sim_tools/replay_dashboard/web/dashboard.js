"use strict";

const $ = id => document.getElementById(id);
const colors = {ink: "#e5edf8", dim: "#9eacc2", grid: "#344158",
                mint: "#58e3c2", amber: "#ffbb74", violet: "#b4a2ff", blue: "#75aaff"};
const modeNames = ["Initializing", "Gyro only", "Gravity aided", "GPS aided"];
const maxRpm = 12000, redlineRpm = 10500;
const video = $("video");
let ride, position = 0, playing = false, previousFrame = 0;
let currentFile, currentSample = true, videoURL, videoStarting = false;
let chartView;
const demo = document.body.hasAttribute('data-demo');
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
    ctx.fillStyle = "#214760";
    ctx.fillRect(x - r, y - r, r * 2, r * 2);
    if (roll !== null && pitch !== null) {
        ctx.translate(x, y);
        ctx.rotate(-radians(roll));
        const offset = clamp(pitch, -35, 35) * 1.65;
        ctx.fillStyle = "#644936";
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


function drawMFD(roll, pitch, speed, rpm, gear, throttle, wheelie) {
    const {ctx,w,h} = drawSurface($("mfd-card"));
    ctx.scale(w/1280,h/600);
    const white = "#f4fbff", dim = "#9fb4c0", track = "#293f4c";
    function label(text,x,y,size,color=white,align="left") {
        ctx.fillStyle = color;
        ctx.font = "700 " + size + "px Bahnschrift, Segoe UI, sans-serif";
        ctx.textAlign = align;
        ctx.fillText(text,x,y);
    }
    label("VELOCITY · km/h",53,82,42,dim);
    label(number(speed,0),53,290,155);
    label("GEAR",640,82,42,dim,"center");
    label(gear === 0 ? "N" : gear === 7 ? "↔" : gear ?? "—",640,308,208,gear === 0 ? "#57fc53" : white,"center");
    label("LEAN ANGLE",1050,82,42,dim,"center");
    const angle = radians(clamp(roll ?? 0,-60,60));
    const top = -Math.PI/2;
    ctx.lineWidth = 16;
    ctx.lineCap = "round";
    for (const [from,to,color] of [[-Math.PI/3,Math.PI/3,track],[Math.min(0,angle),Math.max(0,angle),colors.mint]]) {
        ctx.beginPath();
        ctx.arc(1050,280,138,top+from,top+to);
        ctx.strokeStyle = color;
        ctx.stroke();
    }
    for (const d of [-60,-30,0,30,60]) {
        const s = Math.sin(radians(d)), c = Math.cos(radians(d));
        line(ctx,1050+s*124,280-c*124,1050+s*152,280-c*152,d ? dim : white,d ? 2 : 5);
    }
    label(roll == null ? "—" : number(Math.abs(roll),0)+"°",1050,270,86,white,"center");
    label(roll == null ? "" : Math.abs(roll)<.5 ? "UPRIGHT" : roll<0 ? "LEFT" : "RIGHT",1050,330,32,colors.mint,"center");
    label(wheelie ? "WHEELIE  "+formatted(pitch,"°") : "PWR "+$("street-power").textContent+"   TCS "+$("street-tcs").textContent,
        53,399,32,wheelie ? colors.amber : white);
    ctx.fillStyle = track;
    ctx.fillRect(427,360,426,35);
    ctx.fillStyle = "#217965";
    ctx.fillRect(427,360,426*clamp(throttle ?? 0,0,100)/100,35);
    label(throttle == null ? "THROTTLE —" : "THROTTLE",640,388,29,white,"center");
    label("ENGINE SPEED",53,452,38,dim);
    label(formatted(rpm," rpm",0),1240,452,52,white,"right");
    for (let i=0; i<40; i++) {
        const red = i>=35;
        ctx.fillStyle = red ? "#643f49" : track;
        ctx.fillRect(32+i*30.5,484,25,82);
        ctx.fillStyle = red ? "#ff7575" : colors.mint;
        ctx.fillRect(32+i*30.5,484,25*clamp((rpm ?? 0)/300-i,0,1),82);
    }
}

function render() {
    if (!ride) return;
    $("seek").value = position;
    $("clock").firstChild.textContent = timeText(position) + " ";
    const value = id => channels[id]?.read(position) ?? null;
    const roll = value("lean"), pitch = value("pitch"), speed = value("speed");
    const rpm = value("rpm"), gear = value("gear"), throttle = value("tps");
    const forward = value("long"), right = value("lat");
    const lean = roll == null ? "—" : number(Math.abs(roll)) + "°" + (roll < 0 ? " L" : roll > 0 ? " R" : "");
    const stats = [number(speed ?? value("front") ?? value("rear")), number(rpm,0),
        gear === 0 ? "N" : gear === 7 ? "↔" : gear ?? "—", lean, number(pitch), number(throttle,0)];
    stats.forEach((v,i) => $("stat-"+i).textContent = v);
    $("stat-0").title = speed != null ? "GNSS" : value("front") != null ? "Front wheel" : value("rear") != null ? "Rear wheel" : "";
    const wheelie = value("wheelie");
    $("mode").textContent = wheelie ? "Wheelie" : modeNames[value("aiding")] || "—";
    $("mode").classList.toggle("wheelie", !!wheelie);
    $("roll").textContent = formatted(roll, "°");
    $("pitch").textContent = formatted(pitch, "°");
    $("lat-g").textContent = formatted(right, " g", 2);
    $("long-g").textContent = formatted(forward, " g", 2);
    if (!$("inspector").hidden) {
        renderVehicle();
        $("recorded").textContent = ride.compare.length ?
            "Recorded lean " + formatted(value("rawLean"), "°") + " · Pitch " + formatted(value("rawPitch"), "°") : "";
    }
    const view = document.body.dataset.view;
    if (view === "cockpit") {
        renderStreet(speed);
        $("street-lean").textContent = $("roll").textContent;
        $("street-pitch").textContent = $("pitch").textContent;
        if (!$("mfd-card").hidden) drawMFD(roll, pitch, speed ?? value("front") ?? value("rear"), rpm, gear, throttle, wheelie);
    } else {
        drawHorizon(roll,pitch);
        drawFriction(forward,right);
        if (view === "analysis") updateBike();
        if (playing && (axisAt(position) > chartView[1] || axisAt(position) < chartView[0])) chartWindow(axisAt(position), span());
        readouts();
    }
}

function seek(t, reveal = false) {
    if (!ride) return;
    position = clamp(t, 0, ride.duration);
    if (reveal && (axisAt(position) < chartView[0] || axisAt(position) > chartView[1])) resetCharts();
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

function jump(marker) {
    if (!marker) return;
    setPlaying(false);
    const radius = byDistance() ? 80 : 4;
    chartWindow(axisAt(marker.t) - radius, radius*2);
    seek(marker.t);
    closePanels();
}

function renderMarker(marker) {
    const tip = `${marker.label} · ${timeText(marker.t)}${marker.detail ? " · " + marker.detail : ""}`;
    const button = document.createElement("button");
    const tick = document.createElement("button");
    button.className = `highlight ${marker.kind}`;
    tick.className = `tick ${marker.kind}`;
    tick.style.left = `${marker.t / (ride.duration || 1) * 100}%`;
    tick.setAttribute("aria-label", tip);
    button.textContent = timeText(marker.t) + "   " + marker.label;
    if (marker.detail) {
        const detail = document.createElement("b");
        detail.textContent = marker.detail.replace(/(\d+\.\d)0(?=°| km)/g,"$1");
        button.append(detail);
    }
    for (const element of [tick, button]) {
        element.type = "button";
        element.title = tip;
        element.addEventListener("click", () => jump(marker));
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
    $("ride-name").textContent = currentSample ? "Rhine loop · Simulated" : data.name;
    $("provenance").textContent = data.details;
    $("seek").max = data.duration || 1;
    $("clock").querySelector("span").textContent = "/ " + timeText(data.duration);
    $("compare-key").hidden = !data.compare.length;
    $("scale").hidden = !data.gyro?.length;
    $("count").textContent = data.markers.length;
    for (const id of ["prev","next"]) $(id).disabled = !data.markers.length;
    for (const key of ["highlights", "timeline-marks"]) $(key).replaceChildren();
    for (const marker of data.markers) renderMarker(marker);
    if (!data.markers.length) $("highlights").textContent = "No ride events";
    $("play").disabled = !ride.duration;
    $("run-ekf").hidden = !data.native;
    $("view-raw").disabled = !currentFile && !currentSample && !data.startup;
    if (!keepTime && videoURL) {
        video.pause();
        URL.revokeObjectURL(videoURL);
        videoURL = null;
        video.removeAttribute("src");
        video.load();
        video.hidden = true;
        $("video-input").value = "";
        $("video-empty").hidden = false;
        $("offset").disabled = true;
        $("offset").value = "0";
        $("offset-value").textContent = "+0.0 s";
    }
    interval = chartView = null;
    if (measuring) $("measure").click();
    prepareChannels();
    prepareRoute();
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
    if (position >= ride.duration) seek(0, true);
    setPlaying(!playing);
});
$("seek").addEventListener("input", event => seek(Number(event.target.value), true));
$("rate").addEventListener("change", () => { video.playbackRate = parseFloat($("rate").value); });
document.addEventListener("keydown", event => {
    if (event.key === "Escape") closePanels();
    if (event.code === "Space" && event.target === document.body) {
        event.preventDefault();
        $("play").click();
        return;
    }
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
function drag(canvas, move, click) {
    let press;
    canvas.onpointerdown = e => {
        if (!ride || e.button !== 0 || !e.isPrimary) return;
        press = {x:e.offsetX, y:e.offsetY, px:e.offsetX, py:e.offsetY, moved:false};
        canvas.setPointerCapture(e.pointerId);
    };
    canvas.onpointermove = e => {
        if (!press || !e.isPrimary) return;
        const dx = e.offsetX - press.px, dy = e.offsetY - press.py;
        if (!press.moved && Math.hypot(dx,dy) < 3) return;
        move(e.offsetX,e.offsetY,press.x,press.y,dx,dy);
        Object.assign(press, {px:e.offsetX, py:e.offsetY, moved:true});
    };
    canvas.onpointerup = e => {
        if (!e.isPrimary) return;
        if (press && !press.moved) click(e.offsetX,e.offsetY);
        press = null;
    };
    canvas.onpointercancel = () => { press = null; };
}

function closePanels() {
    document.querySelectorAll("aside").forEach(panel => panel.hidden = true);
    document.querySelectorAll("[data-panel]").forEach(b => b.setAttribute("aria-expanded",false));
}

function redraw() {
    if (!ride) return;
    drawMap();
    chartPlots();
    render();
}

document.querySelectorAll("nav button").forEach(button => button.onclick = () => {
    closePanels();
    document.body.dataset.view = button.dataset.view;
    document.querySelectorAll("nav button").forEach(b => b.setAttribute("aria-pressed",b === button));
    redraw();
});
document.querySelectorAll("[data-panel]").forEach(button => {
    button.setAttribute("aria-controls",button.dataset.panel);
    button.onclick = () => {
        const panel = $(button.dataset.panel), open = panel.hidden;
        closePanels();
        panel.hidden = !open;
        button.setAttribute("aria-expanded",open);
        render();
    };
});
document.querySelectorAll("[data-close]").forEach(button => button.onclick = closePanels);
document.addEventListener("pointerdown", e => {
    if (!e.target.closest("aside,[data-panel]")) closePanels();
});
$("prev").onclick = () => jump(ride?.markers.findLast(m => m.t < position - .01) || ride?.markers.at(-1));
$("next").onclick = () => jump(ride?.markers.find(m => m.t > position + .01) || ride?.markers[0]);
for (const id of ["street","mfd"]) $(id).onclick = () => {
    for (const mode of ["street","mfd"]) {
        $(mode).setAttribute("aria-pressed", id===mode);
        $(mode+"-card").hidden = id!==mode;
    }
    render();
};
initCharts();
initMap();
const observer = new ResizeObserver(redraw);
for (const id of ["plots","map-area","horizon","gg","mfd-card"]) observer.observe($(id));
requestAnimationFrame(frame);
load(demo ? "sample.json" : "/api/initial", null, null, demo, false);
