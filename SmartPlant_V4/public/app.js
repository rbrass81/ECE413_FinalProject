'use strict';
// Shared configuration and DOM references.
const cfg = window.SMARTPLANT_CONFIG, view = document.querySelector('#view'), notice = document.querySelector('#notice');
// Session state, registered devices, and outstanding command acknowledgments.
let token = cfg.demo ? null : sessionStorage.getItem('smartplantToken'), devices = [], pending = new Map(), busy = false, generation = 0;
// Escape dynamic text before inserting it into HTML templates.
const esc = v => String(v ?? '').replace(/[&<>"']/g, c => ({
    '&': '&amp;',
    '<': '&lt;',
    '>': '&gt;',
    '"': '&quot;',
    "'": '&#39;'
}[c]));
const page = () => location.hash.slice(1) || (cfg.demo ? 'dashboard' : 'home');
function message(s, error = false) {
    notice.textContent = s;
    notice.className = error ? 'error' : 'ok';
}
// Central HTTP helper: attach authentication in live mode and surface API errors.
async function api(path, method = 'GET', body) {
    const r = await fetch(cfg.apiBase + path, {
        method,
        headers: {
            ...(body ? { 'Content-Type': 'application/json' } : {}),
            ...(token ? { Authorization: 'Bearer ' + token } : {})
        },
        ...(body ? { body: JSON.stringify(body) } : {})
    });
    let data;
    try {
        data = await r.json();
    }
    catch {
        throw Error('Invalid server response');
    }
    if (!r.ok)
        throw Error(data.error || `Request failed (${r.status})`);
    return data;
}
function authNav() {
    document.querySelector('#account').hidden = cfg.demo || !!token;
    document.querySelector('#logout').hidden = cfg.demo || !token;
}
// Hash-based navigation keeps all pages within the same static website.
function render() {
    authNav();
    document.querySelector('#banner').textContent = cfg.demo ? 'SIMULATION MODE — readings and pumps are simulated. No physical hardware is connected.' : 'LIVE MODE — readings reflect the last device report.';
    const p = page();
    if (p === 'home') {
        view.innerHTML = `<div class="hero">
            <h1>Healthy plants. Smarter watering.</h1>
            <p>Monitor two soil zones and independently manage irrigation from anywhere.</p>
            <a class="btn" href="#dashboard">Open dashboard</a>
            </div>
            <div class="grid">
            <article class="panel">
            <h2>How it works</h2>
            <p>Each nRF52840 reads a capacitive soil moisture sensor and controls a pump through a motor driver. An ESP32-S3 gateway exchanges data and commands over BLE, then communicates with AWS IoT Core using MQTT over TLS.</p>
            <p>Telemetry → IoT rule → DynamoDB → Lambda / API Gateway → dashboard. Commands travel from the API through IoT Core and the gateway to the intended node.</p>
            </article>
            <article class="panel">
            <h2>Our team</h2>
            <p>ECE 413 · University of Arizona</p>
            <p>
            <strong>Rodrigo Perez</strong> — sensor nodes and pump control</p>
            <p>
            <strong>Jesus Garcia Jimenez</strong> — gateway and AWS</p>
            <p>
            <strong>Ryan Brass</strong> — web application</p>
            <p>All three team members contributed to system integration.</p>
            </article>
            </div>
            <details class="panel">
            <summary>Project resources and AI disclosure</summary>
            <p>
            <a href="https://docs.aws.amazon.com/iot/">AWS IoT Core</a> · <a href="https://docs.aws.amazon.com/lambda/">Lambda</a> · <a href="https://docs.aws.amazon.com/dynamodb/">DynamoDB</a> · <a href="https://docs.aws.amazon.com/apigateway/">API Gateway</a> · <a href="https://docs.arduino.cc/">Arduino</a>
            </p>
            <p>ChatGPT assisted with the website, simulation, API contract and backend draft. See README for details and libraries.</p>
            </details>`;
        return;
    }
    if (p === 'references') {
        location.hash = 'home';
        return;
    }
    if (p === 'login' || p === 'register') {
        if (cfg.demo) {
            location.hash = 'dashboard';
            return;
        }
        const reg = p === 'register';
        view.innerHTML = `<article class="panel">
            <h1>${reg ? 'Create account' : 'Welcome back'}</h1>
            <form id="auth">
            <label>Email<input type="email" name="email" required autocomplete="email">
            </label>
            <label>Password<input type="password" name="password" required minlength="8" autocomplete="${reg ? 'new-password' : 'current-password'}">
            </label>
            <button>${reg ? 'Register' : 'Login'}</button>
            </form>
            <p>
            <a href="#${reg ? 'login' : 'register'}">${reg ? 'Already registered? Log in' : 'Create an account'}</a>
            </p>
            </article>`;
        return;
    }
    if (!cfg.demo && !token) {
        location.hash = 'login';
        return;
    }
    if (p === 'devices') {
        view.innerHTML = cfg.demo ? `<h1>Connected pots</h1>
            <article class="panel">
                <p>Both demo nodes are preconfigured. No registration needed for local development.</p>
                <div id="nodes"></div>
            </article>` : `<h1>My devices</h1>
            <article class="panel">
            <form id="add" class="inline">
            <label>Device ID<input name="deviceId" placeholder="plant-01" required>
            </label>${cfg.demo ? '' : '<label>Device claim code<input name="claimCode" type="password" required></label>'}<button>Add device</button>
            </form>
            <p class="muted">${cfg.demo ? 'Simulation IDs: plant-01 and plant-02.' : 'Use the ID printed or configured on your physical node.'}</p>
            <div id="nodes">
            </div>
            </article>`;
        drawDevices();
        return;
    }
    if (p === 'dashboard') {
        view.innerHTML = `<h1>Irrigation dashboard</h1>
            <p class="muted">Independent watering zones · Capacitive Soil Moisture Sensor V2.0.0 · 12-bit ADC (A4)</p>
            <div id="nodes" class="grid"></div>`;
        drawDevices();
        return;
    }
    location.hash = 'home';
}
// Lightweight SVG chart, no external CDN required.
function historyChart(history = []) {
    const rows = history.filter(r => Number.isFinite(r.moisture_pct) && Number.isFinite(r.recorded_at)).slice(0, 60).reverse();
    if (!rows.length)
        return '<p class="muted">No stored readings yet.</p>';
    const start = rows[0].recorded_at, end = rows.at(-1).recorded_at;
    const points = rows.map(r => `${10 + 280 * (r.recorded_at - start) / Math.max(1, end - start)},${110 - Math.max(0, Math.min(100, r.moisture_pct))}`).join(' ');
    return `<svg role="img" aria-label="Recent relative soil moisture history" viewBox="0 0 300 120" style="width:100%;max-height:150px">
        <path d="M10 10 V110 H290" fill="none" stroke="#aaa"/>
        <polyline points="${points}" fill="none" stroke="#23865b" stroke-width="3"/>${rows.length === 1 ? `<circle cx="10" cy="${110 - rows[0].moisture_pct}" r="4" fill="#23865b"/>` : ''}</svg>
        <small class="muted">${rows.length} readings · ${esc(new Date(start).toLocaleTimeString())} – ${esc(new Date(end).toLocaleTimeString())}</small>`;
}
// Render each pot using reported data, never assumed pump state.
function drawDevices() {
    const target = document.querySelector('#nodes');
    if (!target)
        return;
    if (target.contains(document.activeElement) && ['INPUT', 'SELECT'].includes(document.activeElement.tagName))
        return;
    if (!devices.length) {
        target.innerHTML = cfg.demo ? '<p>No simulated readings available.</p>' : '<p>No devices yet. <a href="#devices">Register a device</a>.</p>';
        return;
    }
    if (page() === 'devices') {
        target.innerHTML = devices.map(d => `<div class="line">
            <strong>${esc(d.deviceId)}</strong>
            <span>${esc(d.name || d.deviceId)}</span>
            </div>`).join('');
        return;
    }
    // Preserve expanded calibration panels across periodic refreshes.
    const expanded = new Set([...target.querySelectorAll('details[open]')].map(x => x.closest('[data-id]')?.dataset.id));
    target.innerHTML = devices.map(d => {
        const fresh = Number.isFinite(Date.parse(d.timestamp)) && Date.now() - Date.parse(d.timestamp) < 30000;
        let m = Number.isFinite(d.moisture) ? Math.max(0, Math.min(100, d.moisture)) : null;
        const id = esc(d.deviceId), wait = pending.get(d.deviceId);
        // Only show calibrated moisture when both endpoints and the ADC count are valid.
        const cal = Number.isInteger(d.dryRaw) && Number.isInteger(d.wetRaw) && d.dryRaw >= 0 && d.dryRaw <= 4095 && d.wetRaw >= 0 && d.wetRaw <= 4095 && d.dryRaw !== d.wetRaw;
        const raw = Number.isInteger(d.rawMoisture) && d.rawMoisture >= 0 && d.rawMoisture <= 4095 ? d.rawMoisture : null;
        if (!cal || raw === null)
            m = null;
        return `<article class="panel" data-id="${id}">
            <h2>${esc(d.name || d.deviceId)}</h2>
            <p class="muted">${id} · ${fresh ? 'Recent report' : 'Stale / no report'}</p>
            <div class="reading">${m === null ? '—' : Math.round(m) + '%'}</div>
            <div class="muted">Relative soil moisture (calibrated, not volumetric water content)</div>
            <div class="bar">
            <span style="width:${m ?? 0}%">
            </span>
            </div>
            <div class="line">
            <span>Raw ADC reading</span>
            <strong>${raw === null ? '—' : raw + ' / 4095'}</strong>
            </div>
            <div class="line">
            <span>${cfg.demo ? 'Simulated calibration' : 'Reported calibration'}</span>
            <strong>${cal ? 'Dry ' + d.dryRaw + ' · Wet ' + d.wetRaw : 'Not reported'}</strong>
            </div>
            <div class="line">
            <span>Reported mode</span>
            <strong>${esc(d.mode || 'Unknown')}</strong>
            </div>
            <div class="line">
            <span>Reported pump</span>
            <strong>${typeof d.pumpOn === 'boolean' ? (d.pumpOn ? 'ON' : 'OFF') : 'Unknown'}</strong>
            </div>
            <div class="line">
            <span>Threshold</span>
            <strong>${Number.isFinite(d.threshold) ? d.threshold + '%' : '—'}</strong>
            </div>
            <small class="muted">Last report: ${d.timestamp ? esc(new Date(d.timestamp).toLocaleString()) : 'Never'}</small>
            <p class="muted">${wait ? 'Command ' + esc(wait.state) : ''}</p>
            <h3>Recent moisture readings</h3>${historyChart(d.history)}<div class="controls">
            <button data-action="auto" ${!fresh || !cal ? 'disabled' : ''}>Automatic mode</button>
            <button class="secondary" data-action="manual" ${!fresh ? 'disabled' : ''}>Manual mode</button>
            <form class="inline threshold">
            <label>Relative moisture threshold (%)<input name="threshold" type="number" min="0" max="100" step="1" required value="${Number.isFinite(d.threshold) ? d.threshold : 35}">
            </label>
            <button ${!fresh || !cal ? 'disabled' : ''}>Save</button>
            </form>
            <button data-action="water" ${!fresh || d.mode !== 'manual' || wait?.state === 'pending' ? 'disabled' : ''}>Water now (3 sec)</button>
            <button class="secondary" data-action="stop" >Stop pump / manual mode</button>${!cal && !cfg.demo ? '<p class="warn">Calibration not reported by firmware. Automatic mode and threshold changes are disabled until valid dry/wet endpoints arrive.</p>' : ''}${cal && Number.isFinite(d.threshold) ? `<small class="muted">Threshold corresponds to approximately ${Math.round(d.dryRaw + (d.wetRaw - d.dryRaw) * d.threshold / 100)} raw counts.</small>` : ''}${cfg.demo ? `<details class="calibration" ${expanded.has(d.deviceId) ? 'open' : ''}>
            <summary>Sensor calibration &amp; raw reading test</summary>
            <p class="muted">Example endpoints only. Enter your measured averages for this sensor. These changes affect the simulation only, not the physical board.</p>
            <form class="calibrate">
            <label>Dry soil ADC<input name="dryRaw" type="number" min="0" max="4095" step="1" required value="${cal ? d.dryRaw : 3200}">
            </label>
            <label>Wet soil ADC<input name="wetRaw" type="number" min="0" max="4095" step="1" required value="${cal ? d.wetRaw : 1400}">
            </label>
            <button class="secondary">Apply demo calibration</button>
            </form>
            <form class="inline simulate">
            <label>Simulate raw ADC (0–4095)<input name="rawMoisture" type="number" min="0" max="4095" step="1" required value="${raw ?? 2600}">
            </label>
            <button class="secondary">Apply</button>
            </form>
            </details>` : ''}</div>
            </article>`;
    }).join('');
}
// Poll each registered node; match command IDs to confirm applied commands.
async function refresh() {
    if ((!cfg.demo && !token) || !['dashboard', 'devices'].includes(page()) || busy)
        return;
    busy = true;
    const g = generation;
    try {
        const r = await api('/devices');
        const reports = await Promise.all(r.devices.map(async (d) => {
            const h = await api('/readings/' + encodeURIComponent(d.deviceId));
            const latest = h.readings[0];
            return {
                ...d,
                ...(latest ? {
                    moisture: latest.moisture_pct,
                    rawMoisture: latest.raw_moisture,
                    dryRaw: latest.dry_raw,
                    wetRaw: latest.wet_raw,
                    threshold: latest.threshold_pct,
                    mode: latest.mode,
                    pumpOn: latest.pump_on,
                    timestamp: new Date(latest.recorded_at).toISOString(),
                    lastCommandId: latest.last_command_id
                } : {}),
                history: h.readings
            };
        }));
        if (g !== generation)
            return;
        devices = reports;
        for (const d of devices) {
            const p = pending.get(d.deviceId);
            if (p?.state === 'pending') {
                if (d.lastCommandId === p.commandId)
                    p.state = 'confirmed by device';
                else if (Date.now() - p.time > 15000)
                    p.state = 'not confirmed — check connection';
            }
        }
        drawDevices();
    }
    catch (e) {
        if (g === generation) {
            devices = [];
            drawDevices();
            message('Unable to retrieve device data: ' + e.message, true);
        }
    }
    finally {
        busy = false;
    }
}
// A successful HTTP response means accepted, not physically executed.
async function command(id, body) {
    const r = await api('/commands/' + encodeURIComponent(id), 'POST', body);
    pending.set(id, {
        commandId: r.commandId,
        time: Date.now(),
        state: 'pending'
    });
    message('Command accepted; waiting for device report.');
    drawDevices();
    await refresh();
}
// Handle account, device registration, threshold, and simulation forms.
view.addEventListener('submit', async (e) => {
    e.preventDefault();
    const f = e.target, data = Object.fromEntries(new FormData(f)), id = f.closest('[data-id]')?.dataset.id;
    try {
        document.activeElement?.blur();
        if (f.id === 'auth') {
            const reg = page() === 'register', r = await api('/auth/' + (reg ? 'register' : 'login'), 'POST', data);
            if (reg) {
                message('Account created. Please log in.');
                location.hash = 'login';
            }
            else {
                token = r.token;
                sessionStorage.setItem('smartplantToken', token);
                generation++;
                location.hash = 'dashboard';
            }
        }
        else if (f.id === 'add') {
            await api('/devices', 'POST', data);
            f.reset();
            message('Device registered.');
            await refresh();
        }
        else if (f.classList.contains('threshold'))
            await command(id, { type: 'setThreshold', threshold: Number(data.threshold) });
        else if (f.classList.contains('simulate')) {
            await api('/demo/' + encodeURIComponent(id), 'POST', { rawMoisture: Number(data.rawMoisture) });
            await refresh();
        }
        else if (f.classList.contains('calibrate')) {
            await api('/demo/' + encodeURIComponent(id), 'POST', { dryRaw: Number(data.dryRaw), wetRaw: Number(data.wetRaw) });
            message('Demo calibration updated for ' + id);
            await refresh();
        }
    }
    catch (err) {
        message(err.message, true);
    }
});
// Delegate pump and mode button events to the selected pot.
view.addEventListener('click', async (e) => {
    const b = e.target.closest('button[data-action]');
    if (!b)
        return;
    const id = b.closest('[data-id]').dataset.id;
    const actions = {
        auto: { type: 'setMode', mode: 'auto' },
        manual: { type: 'setMode', mode: 'manual' },
        water: { type: 'water', durationSec: 3 },
        stop: { type: 'stop' }
    };
    b.disabled = true;
    try {
        await command(id, actions[b.dataset.action]);
    }
    catch (err) {
        message(err.message, true);
    }
    finally {
        b.disabled = false;
    }
});
// Clear local credentials and invalidate the backend session when logging out.
document.querySelector('#logout').onclick = async () => {
    try {
        await api('/auth/logout', 'POST');
    }
    catch (e) {
        message('Server logout could not be confirmed: ' + e.message, true);
    }
    finally {
        generation++;
        token = null;
        devices = [];
        pending.clear();
        sessionStorage.removeItem('smartplantToken');
        location.hash = 'home';
    }
};
// Render on navigation and refresh at the configured polling interval.
window.addEventListener('hashchange', () => {
    render();
    refresh();
});
render();
refresh();
setInterval(refresh, cfg.refreshMs);
