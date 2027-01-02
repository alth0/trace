"use strict";

let routePoints, mapView, mapPixels, follow, streets, bounds, peaks;
const ramps = {
    lean: ["#b698ff", "#61e8cd", "#ffc270"],
    speed: ["#65d2ff", "#6df3bb", "#ffcb68"],
    tps: ["#7099cf", "#92f384"],
    decel: ["#7bbad8", "#ff766a"]
};

function prepareRoute() {
    // Normalized Web Mercator, unwrapped around the first fix.
    const origin = ride.route[0]?.[2] || 0;
    bounds = [Infinity, Infinity, -Infinity, -Infinity];
    routePoints = ride.route.map(([t, lat, lon]) => {
        const x = (origin + (lon - origin + 540) % 360) / 360;
        const y = (1 - Math.asinh(Math.tan(radians(clamp(lat, -85.051, 85.051)))) / Math.PI) / 2;
        bounds = [Math.min(bounds[0], x), Math.min(bounds[1], y), Math.max(bounds[2], x), Math.max(bounds[3], y)];
        const frame = ride.vehicle[indexAfter(ride.vehicle, t)-1];
        return [t, x, y, frame && t-frame[0] <= 1 && frame[1].brake];
    });
    peaks = [];
    let peak;
    // One representative maximum per continuous left/right lean above 15°.
    for (const [t, roll] of ride.attitude) {
        if (peak && (Math.abs(roll) < 15 || roll * peak[1] < 0 || t - peak[2] > .5)) {
            peaks.push(peak);
            peak = null;
        }
        if (Math.abs(roll) >= 15) {
            if (!peak || Math.abs(roll) > Math.abs(peak[1])) peak = [t, roll, t];
            peak[2] = t;
        }
    }
    if (peak) peaks.push(peak);
    const select = $("map-color");
    select.replaceChildren();
    for (const key of Object.keys(ramps)) {
        if (channels[key]) select.add(new Option(key === "speed" ? "Speed" : channels[key].name, key));
    }
    select.hidden = !select.options.length;
    streets = currentSample;
    $("tiles").replaceChildren();
    mapPixels = mapView = null;
    setFollow(false);
    drawMap();
}

function setFollow(value) {
    follow = value;
    $("follow").setAttribute("aria-pressed", value);
}

function drawTiles(w, h) {
    const layer = $("tiles"), visible = new Set();
    $("credit").hidden = !streets;
    $("basemap").setAttribute("aria-pressed", streets);
    if (!streets) { layer.replaceChildren(); return; }
    const {x, y, scale} = mapView;
    const z = clamp(Math.round(Math.log2(scale/256)), 0, 19);
    const n = 2 ** z, size = scale / n;
    const left = x*n - w/(2*size), top = y*n - h/(2*size);
    for (let i = Math.floor(left); i < left+w/size; i++) {
        for (let j = Math.max(0, Math.floor(top)); j < Math.min(n, top+h/size); j++) {
            const id = "tile-" + [z,i,j].join("-");
            let img = $(id);
            if (!img) {
                img = new Image();
                img.id = id;
                img.alt = "";
                img.onerror = () => { img.hidden = true; };
                img.src = "https://tile.openstreetmap.org/" + [z, ((i%n)+n)%n, j].join("/") + ".png";
                layer.append(img);
            }
            visible.add(id);
            img.style.cssText = "width:" + (size+.5) + "px;left:" + ((i-left)*size) + "px;top:" + ((j-top)*size) + "px";
        }
    }
    for (const img of [...layer.children]) if (!visible.has(img.id)) img.remove();
}

function drawMap() {
    if (!$("map").clientWidth || !routePoints) return;
    const {ctx, w, h} = drawSurface($("map"));
    if (!routePoints.length) {
        $("map-legend").textContent = "";
        $("credit").hidden = true;
        ctx.fillStyle = colors.dim;
        ctx.textAlign = "center";
        ctx.fillText("No position data", w/2, h/2);
        return;
    }
    const [west, north, east, south] = bounds;
    if (!mapView || mapView.fit) {
        mapView = {x:(west+east)/2, y:(north+south)/2, fit:true,
            scale:Math.min((w-74)/(east-west), (h-48)/(south-north), 2**26)};
    }
    drawTiles(w,h);
    const {x, y, scale} = mapView;
    const project = (a,b) => [w/2 + (a-x)*scale, h/2 + (b-y)*scale];
    const points = routePoints.map(([t,a,b,brake]) => [t, ...project(a,b), brake]);
    mapPixels = {points, project};
    const key = $("map-color").value;
    const ramp = ramps[key] || [colors.mint, colors.mint];
    const limit = {lean:45, speed:ride.maxima[2] || 1, tps:100, decel:10}[key] || 1;
    const legend = $("map-legend");
    legend.textContent = key === "lean" ? "45° L" : "0";
    const gradient = document.createElement("i");
    gradient.style.background = "linear-gradient(90deg," + ramp.join(",") + ")";
    legend.append(gradient, key === "lean" ? "45° R" : key ? number(limit,0)+" "+channels[key].unit : "Route");
    if (points.some(p => p[3])) {
        const brake = document.createElement("span");
        brake.textContent = "   ● Braking";
        brake.style.color = "#ff8989";
        legend.append(brake);
    }
    legend.title = "Dots mark peak lean in each turn. Red highlights show inferred braking.";
    ctx.lineCap = "round";
    for (const base of [true,false]) {
        for (let i = 1; i < points.length; i++) {
            const [t,bx,by,brake] = points[i], [before,ax,ay] = points[i-1];
            if (t-before > 2 || Math.max(ax,bx)<-10 || Math.min(ax,bx)>w+10 ||
                Math.max(ay,by)<-10 || Math.min(ay,by)>h+10) continue;
            if (base) {
                line(ctx,ax,ay,bx,by,brake ? "#ce5656" : "#071117",brake ? 10 : 7);
                continue;
            }
            const value = channels[key]?.read(t);
            const f = clamp((value ?? 0)/limit + (key === "lean" ? 1 : 0), 0, ramp.length-1);
            const j = Math.min(Math.floor(f), ramp.length-2);
            const mix = [1,3,5].map(k => {
                const a = parseInt(ramp[j].slice(k,k+2),16), b = parseInt(ramp[j+1].slice(k,k+2),16);
                return Math.round(a + (b-a)*(f-j));
            });
            line(ctx,ax,ay,bx,by,!key ? colors.mint : value == null ? "#93a5b1" : "rgb("+mix+")",4);
        }
    }
    for (const [t] of peaks) {
        const [px,py] = at(points,t,[1,2],2);
        if (px == null) continue;
        circle(ctx, px, py, 4, "white");
        ctx.fillStyle = "#0e1a20";
        ctx.fill();
    }
    ctx.fillStyle = "white";
    ctx.fillText("N ↑", 12, 19);
}

function updateBike() {
    $("distance").textContent = $("axis").options[1].disabled ? "" : number(distanceAt(position)/1000,2)+" km";
    const [x,y] = at(routePoints, position, [1,2], 2);
    $("bike").hidden = !mapPixels || x == null;
    if ($("bike").hidden) return;
    if (follow && (x !== mapView.x || y !== mapView.y)) {
        Object.assign(mapView, {x,y,fit:false});
        drawMap();
    }
    const [px,py] = mapPixels.project(x,y);
    const i = indexAfter(routePoints, position);
    const a = routePoints[i-1], b = routePoints[i] || a;
    const heading = Math.atan2(b[1]-a[1], a[2]-b[2]);
    $("bike").style.transform = "translate(" + px + "px," + py + "px) rotate(" + heading + "rad)";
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

function zoomMap(factor, px = 0, py = 0) {
    if (!mapView) return;
    const scale = clamp(mapView.scale * factor, 256, 2**28);
    mapView.x += px * (1/mapView.scale - 1/scale);
    mapView.y += py * (1/mapView.scale - 1/scale);
    Object.assign(mapView, {scale, fit:false});
    drawMap();
    updateBike();
}

function initMap() {
    const map = $("map");
    drag(map, (x,y,sx,sy,dx,dy) => {
        if (!mapView) return;
        setFollow(false);
        mapView.fit = false;
        mapView.x -= dx / mapView.scale;
        mapView.y -= dy / mapView.scale;
        drawMap();
        updateBike();
    }, (x,y) => {
        const t = nearestRoute(x,y);
        if (t != null) seek(t,true);
    });
    map.onwheel = e => {
        if (!mapView) return;
        e.preventDefault();
        zoomMap(e.deltaY > 0 ? .8 : 1.25, e.offsetX-map.clientWidth/2, e.offsetY-map.clientHeight/2);
    };
    $("plus").onclick = () => zoomMap(1.5);
    $("minus").onclick = () => zoomMap(1/1.5);
    $("follow").onclick = () => { setFollow(!follow); updateBike(); };
    $("map-fit").onclick = () => { mapView = null; setFollow(false); drawMap(); updateBike(); };
    $("map-color").onchange = drawMap;
    $("basemap").onclick = () => {
        if (!streets && !currentSample && !confirm("Load street tiles from OpenStreetMap? Requests reveal the visible area and your IP address.")) return;
        streets = !streets;
        drawMap();
    };
}
