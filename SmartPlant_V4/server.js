// Local simulation only. Never expose this server to the public internet.
const http = require('node:http'), fs = require('node:fs'), path = require('node:path'), crypto = require('node:crypto');
// In-memory state is isolated per pot and resets when the server restarts.
const nodes = new Map(), history = new Map();
// A 12-bit ADC produces integer counts from 0 to 4095.
const validRaw = v => Number.isInteger(v) && v >= 0 && v <= 4095;
// Normalize using each sensor’s measured dry and wet endpoints.
const percent = d => Math.max(0, Math.min(100, 100 * (d.rawMoisture - d.dryRaw) / (d.wetRaw - d.dryRaw)));
// Invert the calibration formula for simulated watering.
const rawFromPct = (d, m) => Math.round(d.dryRaw + (d.wetRaw - d.dryRaw) * m / 100);
// Seed two independent demo nodes with illustrative calibration values.
for (const [i, m] of [24, 67].entries()) {
    const id = 'plant-0' + (i + 1);
    nodes.set(id, {
        deviceId: id,
        name: 'Pot ' + (i + 1),
        moisture: m,
        dryRaw: 3200,
        wetRaw: 1400,
        rawMoisture: Math.round(3200 + (1400 - 3200) * m / 100),
        threshold: 35,
        mode: 'auto',
        pumpOn: false,
        timestamp: new Date().toISOString(),
        lastCommandId: null,
        until: 0,
        next: 0
    });
}
// Simulate bounded watering pulses and soaking intervals, not a real plant model.
function tick() {
    const now = Date.now();
    for (const d of nodes.values()) {
        if (d.pumpOn && now >= d.until) {
            d.pumpOn = false;
            d.next = now + 10000;
        }
        if (d.mode === 'auto' && !d.pumpOn && d.moisture < d.threshold && now >= d.next) {
            d.pumpOn = true;
            d.until = now + 3000;
        }
        if (d.pumpOn)
            d.rawMoisture = rawFromPct(d, Math.min(100, percent(d) + 2));
        d.moisture = percent(d);
        d.timestamp = new Date().toISOString();
        const rows = history.get(d.deviceId) || [];
        rows.unshift({
            node: d.deviceId,
            recorded_at: Date.now(),
            moisture_pct: d.moisture,
            raw_moisture: d.rawMoisture,
            dry_raw: d.dryRaw,
            wet_raw: d.wetRaw,
            threshold_pct: d.threshold,
            mode: d.mode,
            pump_on: d.pumpOn,
            last_command_id: d.lastCommandId
        });
        history.set(d.deviceId, rows.slice(0, 60));
    }
}
setInterval(tick, 1000);
tick();
// Return consistent JSON responses and prevent caching of changing readings.
const send = (res, status, obj) => {
    res.writeHead(status, {
        'Content-Type': 'application/json',
        'Cache-Control': 'no-store'
    });
    res.end(JSON.stringify(obj));
};
// Limit request size before parsing JSON.
async function body(req) {
    let s = '';
    for await (const chunk of req) {
        s += chunk;
        if (s.length > 16384)
            throw Error('Request too large');
    }
    return JSON.parse(s || '{}');
}
const validPct = v => Number.isInteger(v) && v >= 0 && v <= 100;
// Serve the frontend and implement the same API contract as the cloud backend.
const server = http.createServer(async (req, res) => {
    try {
        const url = new URL(req.url, 'http://localhost'), p = url.pathname, m = req.method;
        // Allow only known static files; do not expose project source or secrets.
        if (!p.startsWith('/api/')) {
            const files = {
                '/': 'index.html',
                '/index.html': 'index.html',
                '/style.css': 'style.css',
                '/app.js': 'app.js',
                '/config.js': 'config.js'
            };
            const f = files[p];
            if (!f) {
                res.writeHead(404);
                return res.end('Not found');
            }
            res.writeHead(200, { 'Content-Type': f.endsWith('.html') ? 'text/html' : f.endsWith('.css') ? 'text/css' : 'application/javascript' });
            return res.end(fs.readFileSync(path.join(__dirname, 'public', f)));
        }
        const b = m === 'POST' ? await body(req) : {};
        const fail = (status, error) => send(res, status, { error });
        if (p === '/api/devices' && m === 'GET')
            return send(res, 200, { devices: [...nodes.keys()].map(id => {
                    const { until, next, ...d } = nodes.get(id);
                    return d;
                }) });
        if (p === '/api/devices' && m === 'POST') {
            if (!nodes.has(b.deviceId))
                return fail(404, 'Unknown device ID');
            return send(res, 200, { ok: true });
        }
        // Retrieve the requested node’s stored history.
        const read = p.match(/^\/api\/readings\/([^/]+)$/);
        if (m === 'GET' && read) {
            const id = decodeURIComponent(read[1]);
            if (!nodes.has(id))
                return fail(403, 'Device not registered');
            return send(res, 200, { node: id, readings: history.get(id) || [] });
        }
        // Route device commands and local-only calibration requests by device ID.
        const match = p.match(/^\/api\/commands\/([^/]+)$/), demo = p.match(/^\/api\/demo\/([^/]+)$/);
        if (m === 'POST' && (match || demo)) {
            const id = decodeURIComponent((match || demo)[1]);
            if (!nodes.has(id))
                return fail(403, 'Unknown demo node');
            const d = nodes.get(id);
            // Calibration edits affect simulation only and stop automatic watering.
            if (demo) {
                if ('dryRaw' in b || 'wetRaw' in b) {
                    if (!validRaw(b.dryRaw) || !validRaw(b.wetRaw) || b.dryRaw === b.wetRaw)
                        return fail(400, 'Calibration endpoints must be distinct integers from 0–4095');
                    d.dryRaw = b.dryRaw;
                    d.wetRaw = b.wetRaw;
                    d.mode = 'manual';
                    d.pumpOn = false;
                    d.next = Date.now() + 10000;
                    history.delete(id);
                }
                else {
                    if (!validRaw(b.rawMoisture))
                        return fail(400, 'Raw ADC must be an integer from 0–4095');
                    d.rawMoisture = b.rawMoisture;
                }
                d.moisture = percent(d);
                return send(res, 200, { ok: true });
            }
            const now = Date.now();
            // Validate commands before changing the selected simulated device.
            switch (b.type) {
                case 'setMode':
                    if (!['auto', 'manual'].includes(b.mode))
                        return fail(400, 'Invalid mode');
                    d.mode = b.mode;
                    d.pumpOn = false;
                    d.next = now + 10000;
                    break;
                case 'setThreshold':
                    if (!validPct(b.threshold))
                        return fail(400, 'Invalid threshold');
                    d.threshold = b.threshold;
                    break;
                case 'water':
                    if (d.mode !== 'manual' || b.durationSec !== 3 || d.pumpOn || now < d.next)
                        return fail(409, 'Manual mode and completed cooldown required');
                    d.pumpOn = true;
                    d.until = now + 3000;
                    break;
                case 'stop':
                    d.mode = 'manual';
                    d.pumpOn = false;
                    d.next = now + 10000;
                    break;
                default: return fail(400, 'Unknown command');
            }
            // Report the command ID so the dashboard can confirm application.
            d.lastCommandId = crypto.randomUUID();
            d.timestamp = new Date().toISOString();
            return send(res, 202, { commandId: d.lastCommandId });
        }
        return fail(404, 'Unknown endpoint');
    }
    catch (e) {
        return send(res, 400, { error: 'Invalid request' });
    }
});
server.listen(Number(process.env.PORT || 3000), '127.0.0.1', () => console.log('SmartPlant simulation: http://localhost:' + (process.env.PORT || 3000)));
