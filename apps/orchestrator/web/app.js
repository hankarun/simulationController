// SimControl controller web app. Talks to the orchestrator only through:
//   GET  /api/status, GET /api/events (Server-Sent Events, full status per event)
//   POST /api/sessions {profile, station}, DELETE /api/sessions/{id}
//   POST /api/power {action, machines, force}, POST /api/config/reload
// All UI state that must survive a re-render (selection, station, expanded cards) lives here,
// not in the DOM: every status event re-renders the lists.
'use strict';

const $ = id => document.getElementById(id);
const esc = s => String(s ?? '').replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
const store = {
  get(k) { try { return localStorage.getItem(k); } catch { return null; } },
  set(k, v) { try { localStorage.setItem(k, v); } catch { /* private mode */ } },
};

const ACTIVE = ['STARTING', 'RUNNING', 'STOPPING'];
const FINAL_APP = ['STOPPED', 'EXITED', 'CRASHED', 'FAILED'];
const TONE = {
  READY: 'success', RUNNING: 'success', STARTING: 'warning', STOPPING: 'warning',
  CRASHED: 'danger', FAILED: 'danger', PENDING: 'secondary', STOPPED: 'secondary', EXITED: 'secondary',
};
const badge = (state, extra = '') =>
  `<span class="badge state-badge state-${esc(state)} text-${TONE[state] || 'secondary'}-emphasis bg-${TONE[state] || 'secondary'}-subtle ${extra}">${esc(state)}</span>`;
const timeOf = ms => ms ? new Date(ms).toLocaleTimeString() : '';

const ui = {
  status: null,
  station: store.get('station') || '',
  selected: new Set(),          // machine names ticked in the machines table
  expanded: new Set(),          // finished sessions whose app list is open
  busy: false,
  profileKey: '',
  view: 'control',              // "control" | "pcs" (location.hash)
  pcsOnlineOnly: store.get('pcsOnlineOnly') === '1',
};

// ------------------------------------------------------------------ helpers

function toast(text, tone = 'danger') {
  const el = document.createElement('div');
  el.className = `toast align-items-center text-bg-${tone} border-0`;
  el.setAttribute('role', tone === 'danger' ? 'alert' : 'status');
  el.innerHTML = `<div class="d-flex"><div class="toast-body">${esc(text)}</div>` +
    '<button type="button" class="btn-close btn-close-white me-2 m-auto" data-bs-dismiss="toast" aria-label="Close"></button></div>';
  $('toasts').appendChild(el);
  el.addEventListener('hidden.bs.toast', () => el.remove());
  new bootstrap.Toast(el, { delay: tone === 'danger' ? 8000 : 4000 }).show();
}

async function call(method, url, body) {
  ui.busy = true;
  renderStart();
  try {
    const res = await fetch(url, {
      method, headers: { 'Content-Type': 'application/json' }, body: body && JSON.stringify(body),
    });
    const data = await res.json().catch(() => ({}));
    if (!res.ok && data.error) toast(data.error);
    return { ok: res.ok, data };
  } catch {
    toast('Orchestrator unreachable');
    return { ok: false, data: {} };
  } finally {
    ui.busy = false;
    renderStart();
  }
}

const visibleProfiles = s => s.profiles.filter(p => !ui.station || !p.station || p.station === ui.station);

// ------------------------------------------------------------------ render

function renderHeader(s) {
  $('systemBadge').textContent = s.system ? s.system.id : 'no system';
  document.title = `SimControl — ${s.system ? s.system.id : s.name}`;
  $('sub').textContent = [s.system?.description, `orchestrator “${s.name}” v${s.version}`,
    `${s.clients} agent${s.clients === 1 ? '' : 's'} connected`].filter(Boolean).join(' · ');
  const err = $('systemError');
  err.classList.toggle('d-none', !!s.system);
  err.textContent = s.system ? '' : (s.systemError || 'No [system] id in orchestrator.toml');

  const sel = $('station');
  const key = s.stations.join('|');
  if (sel.dataset.key !== key) {
    sel.dataset.key = key;
    sel.innerHTML = '<option value="">All stations</option>' +
      s.stations.map(st => `<option value="${esc(st)}">${esc(st)}</option>`).join('');
  }
  if (ui.station && !s.stations.includes(ui.station)) ui.station = '';
  sel.value = ui.station;
}

function renderStart() {
  const s = ui.status;
  if (!s) return;
  const sel = $('profile');
  const list = visibleProfiles(s);
  const key = ui.station + '#' + list.map(p => p.name + (p.error ? '!' : '')).join('|');
  if (key !== ui.profileKey) {            // rebuild only when the list changes: keeps the choice
    ui.profileKey = key;
    const want = sel.value || store.get('profile');
    sel.innerHTML = list.length
      ? list.map(p => `<option value="${esc(p.name)}">${esc(p.name)}${p.error ? ' (invalid)' : ''}</option>`).join('')
      : `<option value="">${s.system ? 'No profiles' : 'No system loaded'}</option>`;
    if (list.some(p => p.name === want)) sel.value = want;
  }
  const p = list.find(x => x.name === sel.value);
  let html = '';
  if (p) {
    if (p.description) html += `<p class="mb-2">${esc(p.description)}</p>`;
    if (p.station) html += `<p class="mb-2 text-body-secondary"><i class="bi bi-person-workspace me-1"></i>${esc(p.station)}</p>`;
    if (p.error) {
      html += `<div class="alert alert-danger py-2 mb-0">${esc(p.error)}</div>`;
    } else {
      html += '<div class="d-flex flex-wrap align-items-center gap-1">' + p.steps.map((step, i) =>
        (i ? '<i class="bi bi-arrow-right step-arrow"></i>' : '') +
        step.map(a => `<span class="badge rounded-pill text-bg-light border step-chip">${esc(a.app)}<span class="text-body-secondary fw-normal"> @${esc(a.machine)}</span></span>`).join(' '))
        .join('') + '</div>';
      if (p.busy.length) {
        const bySession = {};
        p.busy.forEach(b => (bySession[b.session] ??= { station: b.station, machines: [] }).machines.push(b.machine));
        html += '<div class="alert alert-warning py-2 mt-3 mb-0"><i class="bi bi-lock me-1"></i>In use: ' +
          Object.entries(bySession).map(([id, v]) =>
            `${esc(v.machines.join(', '))} by ${esc(v.station || id)}`).join('; ') + '</div>';
      }
    }
  }
  $('profileInfo').innerHTML = html;
  $('start').disabled = ui.busy || !p || !!p.error || p.busy.length > 0;
}

function sessionCard(ss) {
  const active = ACTIVE.includes(ss.state);
  const ready = ss.apps.filter(a => a.state === 'READY').length;
  const pct = ss.apps.length ? Math.round(100 * ready / ss.apps.length) : 0;
  const open = active || ui.expanded.has(ss.id);
  const tone = TONE[ss.state] || 'secondary';
  const stepText = ss.step ? `step ${ss.step}/${ss.total_steps} · ` : '';
  const msgTone = ss.state === 'FAILED' || /CRASHED|FAILED/.test(ss.message) ? 'danger' : 'secondary';

  let rows = '';
  let last = 0;
  for (const a of ss.apps) {
    const first = a.step !== last; last = a.step;
    const details = a.message || (a.state === 'EXITED' || a.state === 'CRASHED' ? `exit code ${a.exit_code}` : '');
    rows += `<tr class="${first && a.step > 1 ? 'step-first' : ''}"><td class="num text-body-secondary">${first ? a.step : ''}</td>` +
      `<td>${esc(a.app)}</td><td>${esc(a.machine)}</td><td>${badge(a.state)}</td>` +
      `<td class="num text-body-secondary">${a.pid || ''}</td><td class="small text-body-secondary">${esc(details)}</td></tr>`;
  }

  return `<div class="card session-card ${active ? `border-${tone}-subtle` : 'finished'}" data-session="${esc(ss.id)}">
    <div class="card-body pb-2">
      <div class="d-flex flex-wrap align-items-center gap-2">
        <span class="fw-semibold">${esc(ss.profile)}</span>
        ${ss.station ? `<span class="badge text-bg-light border"><i class="bi bi-person-workspace me-1"></i>${esc(ss.station)}</span>` : ''}
        ${badge(ss.state)}
        <span class="small text-body-secondary ms-auto">${stepText}${ready}/${ss.apps.length} ready · ${timeOf(ss.started_ms)}</span>
        ${active
          ? `<button class="btn btn-sm btn-outline-danger" data-stop="${esc(ss.id)}" ${ss.state === 'STOPPING' ? 'disabled' : ''}><i class="bi bi-stop-fill me-1"></i>Stop</button>`
          : `<button class="btn btn-sm btn-link text-body-secondary" data-toggle-session="${esc(ss.id)}" aria-expanded="${open}"><i class="bi bi-chevron-${open ? 'up' : 'down'}"></i></button>`}
      </div>
      <div class="progress mt-2" role="progressbar" aria-label="Apps ready" aria-valuenow="${pct}" aria-valuemin="0" aria-valuemax="100">
        <div class="progress-bar bg-${tone === 'secondary' ? 'secondary' : tone} ${ss.state === 'STARTING' ? 'progress-bar-striped progress-bar-animated' : ''}" style="width:${pct}%"></div>
      </div>
      ${ss.message ? `<div class="small mt-2 text-${msgTone}-emphasis">${esc(ss.message)}</div>` : ''}
      <div class="small text-body-secondary mt-1 font-monospace">${esc(ss.id)}</div>
    </div>
    ${open ? `<div class="table-responsive"><table class="table table-sm mb-0 small">
      <thead><tr><th>Step</th><th>App</th><th>Machine</th><th>State</th><th>PID</th><th>Details</th></tr></thead>
      <tbody>${rows}</tbody></table></div>` : ''}
  </div>`;
}

function renderSessions(s) {
  const showFinished = $('showFinished').checked;
  const list = s.sessions.filter(ss => (!ui.station || ss.station === ui.station) &&
                                       (showFinished || ACTIVE.includes(ss.state)));
  $('sessions').innerHTML = list.length ? list.map(sessionCard).join('')
    : `<div class="card card-body text-body-secondary text-center py-4"><i class="bi bi-inbox fs-3 mb-1"></i>
       No ${showFinished ? '' : 'active '}sessions${ui.station ? ' for ' + esc(ui.station) : ''}</div>`;
}

function renderMachines(s) {
  const names = new Set(s.machines.map(m => m.name));
  for (const n of [...ui.selected]) if (!names.has(n)) ui.selected.delete(n);
  const online = s.machines.filter(m => m.agent).length;
  $('machineCount').textContent = s.machines.length ? `${online}/${s.machines.length} online` : '';

  $('machines').innerHTML = s.machines.length ? s.machines.map(m => {
    const a = m.agent;
    const alive = a ? a.apps.filter(x => !FINAL_APP.includes(x.state)).length : 0;
    const ses = m.session
      ? `<span class="badge text-bg-primary-subtle text-primary-emphasis border border-primary-subtle"><i class="bi bi-lock-fill me-1"></i>${esc(m.session.station || m.session.id)}</span>`
      : '<span class="text-body-secondary small">free</span>';
    const pw = m.power ? `<span class="small text-${m.power.ok ? 'body-secondary' : 'danger-emphasis'}">${esc(m.power.text)} <span class="text-body-secondary">${timeOf(m.power.time_ms)}</span></span>` : '';
    return `<tr>
      <td><input class="form-check-input" type="checkbox" data-machine="${esc(m.name)}" ${ui.selected.has(m.name) ? 'checked' : ''} aria-label="Select ${esc(m.name)}"></td>
      <td class="fw-semibold">${esc(m.name)}<div class="small text-body-secondary fw-normal">${esc(m.mac || m.hostname)}</div></td>
      <td>${a ? '<span class="badge text-bg-success-subtle text-success-emphasis"><i class="bi bi-circle-fill me-1 small"></i>online</span>'
              : '<span class="badge text-bg-secondary-subtle text-secondary-emphasis">offline</span>'}</td>
      <td>${ses}</td>
      <td>${a ? `${esc(a.hostname)}<div class="small text-body-secondary">${esc(a.ip)} · v${esc(a.version)}</div>` : ''}</td>
      <td class="text-end num">${a ? alive : ''}</td>
      <td>${pw}</td>
    </tr>`;
  }).join('') : `<tr><td colspan="7" class="text-body-secondary">${s.system ? 'No machines in the system file' : 'No system loaded'}</td></tr>`;

  const n = ui.selected.size;
  $('selCount').textContent = n ? `${n} selected` : '';
  document.querySelectorAll('[data-power]').forEach(b => { b.disabled = n === 0; });
  const all = $('selAll');
  all.checked = n > 0 && n === s.machines.length;
  all.indeterminate = n > 0 && n < s.machines.length;

  $('unassignedCol').classList.toggle('d-none', !s.unassigned.length);
  $('unassigned').innerHTML = s.unassigned.map(u =>
    `<tr><td>${esc(u.hostname || '(registering)')}</td><td>${esc(u.ip)}</td>` +
    `<td class="small text-body-secondary">${esc(u.reason || u.interfaces.map(i => i.mac).join(', '))}</td></tr>`).join('');
}

function renderLog(s) {
  const log = $('log');
  const atBottom = log.scrollTop + log.clientHeight >= log.scrollHeight - 4;
  log.innerHTML = s.logs.map(l => `<span class="${esc(l.level)}">${timeOf(l.t)} [${esc(l.level)}] ${esc(l.text)}</span>`).join('\n');
  if (atBottom) log.scrollTop = log.scrollHeight;
}

// ------------------------------------------------------------------ PC info view

const loadTone = p => p >= 90 ? 'danger' : p >= 70 ? 'warning' : 'success';
const tempTone = c => c >= 85 ? 'danger' : c >= 70 ? 'warning' : 'body';
const fmt = (v, digits = 0) => (v == null ? '–' : Number(v).toFixed(digits));
const gb = mb => mb == null ? '–' : (mb / 1024).toFixed(1);

function uptime(s) {
  if (s == null) return '';
  const d = Math.floor(s / 86400), h = Math.floor(s % 86400 / 3600), m = Math.floor(s % 3600 / 60);
  return d ? `${d}d ${h}h` : h ? `${h}h ${m}m` : `${m}m`;
}

function bar(label, percent, value, title = '') {
  const known = percent != null;
  const p = known ? Math.max(0, Math.min(100, percent)) : 0;
  return `<div class="metric" title="${esc(title)}">
    <span class="label">${esc(label)}</span>
    <div class="progress" role="progressbar" aria-label="${esc(label)}" aria-valuenow="${Math.round(p)}" aria-valuemin="0" aria-valuemax="100">
      <div class="progress-bar bg-${known ? loadTone(p) : 'secondary'}" style="width:${p}%"></div>
    </div>
    <span class="value">${value}</span>
  </div>`;
}

const temp = c => c == null ? '' : `<span class="temp text-${tempTone(c)}${tempTone(c) === 'body' ? '' : '-emphasis'}"><i class="bi bi-thermometer-half"></i>${fmt(c)}°C</span>`;

function pcCard(m) {
  const a = m.agent, x = a?.metrics;
  const head = `<div class="card-header d-flex align-items-center gap-2">
      <span class="fw-semibold text-nowrap">${esc(m.name)}</span>
      ${a ? '<span class="badge text-bg-success-subtle text-success-emphasis">online</span>'
          : '<span class="badge text-bg-secondary-subtle text-secondary-emphasis">offline</span>'}
      ${m.session ? `<span class="badge text-bg-primary-subtle text-primary-emphasis"><i class="bi bi-lock-fill me-1"></i>${esc(m.session.station || m.session.id)}</span>` : ''}
      <span class="ms-auto small text-body-secondary text-truncate" style="min-width:0" title="${a ? esc(a.hostname + ' · ' + a.ip) : ''}">${a ? `${esc(a.hostname)} · ${esc(a.ip)}` : ''}</span>
    </div>`;
  if (!a || !x) {
    return `<div class="col-md-6 col-xl-4"><div class="card pc-card h-100 ${a ? '' : 'offline'}">${head}
      <div class="card-body small text-body-secondary">${a ? 'Waiting for the first report… (agent older than this orchestrator, or [agent] metrics_ms = 0)' : 'No agent connected.'}</div></div></div>`;
  }
  const memP = x.mem_total_mb ? 100 * x.mem_used_mb / x.mem_total_mb : null;
  const diskP = x.disk_total_gb ? 100 * (x.disk_total_gb - x.disk_free_gb) / x.disk_total_gb : null;
  let body = bar('CPU', x.cpu_percent, `${fmt(x.cpu_percent)}% ${temp(x.cpu_temp_c)}`, x.cpu_model) +
    bar('RAM', memP, `${gb(x.mem_used_mb)} / ${gb(x.mem_total_mb)} GB`) +
    bar(`Disk ${x.disk_path || ''}`.trim().slice(0, 8), diskP, `${fmt(x.disk_free_gb)} GB free`, x.disk_path);
  for (const g of x.gpus || []) {
    const vramP = g.mem_total_mb ? 100 * g.mem_used_mb / g.mem_total_mb : null;
    body += `<div class="gpu-name"><i class="bi bi-gpu-card me-1"></i>${esc(g.name)}</div>` +
      bar('GPU', g.load_percent, `${fmt(g.load_percent)}% ${temp(g.temp_c)}`) +
      bar('VRAM', vramP, `${gb(g.mem_used_mb)} / ${gb(g.mem_total_mb)} GB`);
  }
  const stale = a.metrics_age_ms > 6000;
  const foot = [x.uptime_s != null && `up ${uptime(x.uptime_s)}`, x.os,
    x.cpu_model && `${x.cpu_model}${x.cores ? ` (${x.cores} threads)` : ''}`].filter(Boolean).map(esc).join(' · ');
  return `<div class="col-md-6 col-xl-4"><div class="card pc-card h-100">${head}
    <div class="card-body">${body}</div>
    <div class="card-footer small text-body-secondary d-flex gap-2">
      <span class="text-truncate" title="${esc(foot)}">${foot}</span>
      <span class="ms-auto text-nowrap ${stale ? 'text-warning-emphasis' : ''}">${stale ? `<i class="bi bi-exclamation-triangle me-1"></i>${Math.round(a.metrics_age_ms / 1000)} s old` : ''}</span>
    </div></div></div>`;
}

function renderPcs(s) {
  const list = s.machines.filter(m => !ui.pcsOnlineOnly || m.agent);
  const online = s.machines.filter(m => m.agent).length;
  $('pcCount').textContent = s.machines.length ? `${online}/${s.machines.length} online` : '';
  $('pcs').innerHTML = list.length ? list.map(pcCard).join('')
    : `<div class="col-12 text-body-secondary small">${s.machines.length ? 'No PC online.' : 'No machines in the system file.'}</div>`;
}

function showView() {
  ui.view = location.hash === '#pcs' ? 'pcs' : 'control';
  $('viewControl').classList.toggle('d-none', ui.view !== 'control');
  $('viewPcs').classList.toggle('d-none', ui.view !== 'pcs');
  document.querySelectorAll('[data-view]').forEach(a => {
    a.classList.toggle('active', a.dataset.view === ui.view);
    if (a.dataset.view === ui.view) a.setAttribute('aria-current', 'page'); else a.removeAttribute('aria-current');
  });
  if (ui.status) render(ui.status);
}

function render(s) {
  ui.status = s;
  renderHeader(s);
  if (ui.view === 'pcs') {
    renderPcs(s);
    return;
  }
  renderStart();
  renderSessions(s);
  renderMachines(s);
  renderLog(s);
}

window.addEventListener('hashchange', showView);
$('pcsOnlineOnly').checked = ui.pcsOnlineOnly;
$('pcsOnlineOnly').addEventListener('change', e => {
  ui.pcsOnlineOnly = e.target.checked;
  store.set('pcsOnlineOnly', ui.pcsOnlineOnly ? '1' : '0');
  if (ui.status) renderPcs(ui.status);
});
showView();

// ------------------------------------------------------------------ actions

$('station').addEventListener('change', e => {
  ui.station = e.target.value;
  store.set('station', ui.station);
  if (ui.status) render(ui.status);
});
$('profile').addEventListener('change', e => { store.set('profile', e.target.value); renderStart(); });
$('showFinished').addEventListener('change', () => ui.status && renderSessions(ui.status));

$('start').addEventListener('click', async () => {
  const profile = $('profile').value;
  const r = await call('POST', '/api/sessions', { profile, station: ui.station });
  if (r.ok) toast(`Starting ${profile}`, 'success');
});
$('reload').addEventListener('click', async () => {
  const r = await call('POST', '/api/config/reload');
  if (r.ok) toast('Configuration reloaded', 'success');
});

$('sessions').addEventListener('click', async e => {
  const stop = e.target.closest('[data-stop]');
  if (stop) {
    stop.disabled = true;
    await call('DELETE', '/api/sessions/' + encodeURIComponent(stop.dataset.stop));
    return;
  }
  const t = e.target.closest('[data-toggle-session]');
  if (t) {
    const id = t.dataset.toggleSession;
    ui.expanded.has(id) ? ui.expanded.delete(id) : ui.expanded.add(id);
    renderSessions(ui.status);
  }
});

$('machines').addEventListener('change', e => {
  const cb = e.target.closest('[data-machine]');
  if (!cb) return;
  cb.checked ? ui.selected.add(cb.dataset.machine) : ui.selected.delete(cb.dataset.machine);
  renderMachines(ui.status);
});
$('selAll').addEventListener('change', e => {
  ui.selected = new Set(e.target.checked ? ui.status.machines.map(m => m.name) : []);
  renderMachines(ui.status);
});

// Power: confirm in a modal, mention machines that are in a session, offer "force".
const powerModal = new bootstrap.Modal($('powerModal'));
let pendingPower = null;
const POWER_TEXT = {
  wake: { title: 'Wake machines', verb: 'Send Wake-on-LAN to', btn: 'btn-success', label: 'Wake' },
  restart: { title: 'Restart machines', verb: 'Restart', btn: 'btn-warning', label: 'Restart' },
  shutdown: { title: 'Shut down machines', verb: 'Shut down', btn: 'btn-danger', label: 'Shut down' },
};
document.querySelectorAll('[data-power]').forEach(b => b.addEventListener('click', () => {
  const action = b.dataset.power;
  const machines = [...ui.selected];
  const t = POWER_TEXT[action];
  const inSession = ui.status.machines.filter(m => ui.selected.has(m.name) && m.session);
  pendingPower = { action, machines };
  $('powerTitle').textContent = t.title;
  $('powerText').textContent = `${t.verb} ${machines.length} machine${machines.length === 1 ? '' : 's'}?` +
    (action === 'wake' ? '' : ' Their apps are stopped first.');
  $('powerList').innerHTML = machines.map(m => `<span class="badge text-bg-light border">${esc(m)}</span>`).join('');
  const busy = action !== 'wake' && inSession.length > 0;
  $('powerBusy').classList.toggle('d-none', !busy);
  $('powerBusy').innerHTML = busy ? '<i class="bi bi-exclamation-triangle me-1"></i>In a running session: ' +
    inSession.map(m => `${esc(m.name)} (${esc(m.session.station || m.session.id)})`).join(', ') : '';
  $('powerForceWrap').classList.toggle('d-none', !busy);
  $('powerForce').checked = false;
  $('powerGo').className = `btn ${t.btn}`;
  $('powerGo').textContent = t.label;
  powerModal.show();
}));
$('powerGo').addEventListener('click', async () => {
  if (!pendingPower) return;
  powerModal.hide();
  const { action, machines } = pendingPower;
  const r = await call('POST', '/api/power', { action, machines, force: $('powerForce').checked });
  const results = r.data.results || [];
  const failed = results.filter(x => !x.ok);
  if (results.length - failed.length)
    toast(`${POWER_TEXT[action].label}: ${results.length - failed.length} machine(s)`, 'success');
  failed.forEach(f => toast(`${f.machine}: ${f.message}`));
});

// ------------------------------------------------------------------ live updates

function setLive(ok) {
  document.querySelector('.live-dot').className = 'live-dot ' + (ok ? 'on' : 'off');
  $('liveText').textContent = ok ? 'live' : 'reconnecting…';
}
fetch('/api/status').then(r => r.json()).then(render).catch(() => setLive(false));
const events = new EventSource('/api/events');
events.onopen = () => setLive(true);
events.onmessage = e => { setLive(true); render(JSON.parse(e.data)); };
events.onerror = () => setLive(false);  // EventSource reconnects by itself
