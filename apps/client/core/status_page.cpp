#include "status_page.h"

#include "simcore/json.h"
#include "simcore/netinfo.h"
#include "simcore/version.h"

#include <httplib.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

namespace simclient {

namespace {

constexpr const char* kPage = R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>SimControl Client</title>
<style>
  :root { --bg:#f6f7f9; --fg:#1d2330; --muted:#6b7280; --card:#fff; --line:#e3e6eb; --accent:#2f6fdb; }
  @media (prefers-color-scheme: dark) { :root { --bg:#14171c; --fg:#e6e8eb; --muted:#9aa1ab; --card:#1c2027; --line:#2c323b; --accent:#6d9cf0; } }
  body { margin:0; font:14px/1.45 system-ui, sans-serif; background:var(--bg); color:var(--fg); }
  main { max-width:760px; margin:0 auto; padding:24px 16px; }
  h1 { font-size:20px; margin:0 0 2px; }
  .muted { color:var(--muted); }
  .card { background:var(--card); border:1px solid var(--line); border-radius:8px; padding:16px; margin-top:16px; }
  dl { display:grid; grid-template-columns:max-content 1fr; gap:6px 16px; margin:0; }
  dt { color:var(--muted); }  dd { margin:0; word-break:break-all; }
  .dot { display:inline-block; width:9px; height:9px; border-radius:50%; margin-right:6px; vertical-align:middle; }
  .actions { display:flex; gap:8px; flex-wrap:wrap; margin-top:14px; }
  button, a.btn { font:inherit; padding:6px 12px; border-radius:6px; border:1px solid var(--line); background:var(--card); color:var(--fg); cursor:pointer; text-decoration:none; }
  a.btn.primary { background:var(--accent); border-color:var(--accent); color:#fff; }
  a.btn[aria-disabled=true] { opacity:.45; pointer-events:none; }
  pre { margin:0; max-height:320px; overflow:auto; font:12px/1.5 ui-monospace, Menlo, Consolas, monospace; white-space:pre-wrap; }
  .warning, .error, .critical { color:#d13c3c; } .debug, .trace { color:var(--muted); }
  h2 { font-size:15px; margin:0 0 10px; }
  table { width:100%; border-collapse:collapse; }
  th, td { text-align:left; padding:5px 8px; border-bottom:1px solid var(--line); }
  th { color:var(--muted); font-weight:500; }
</style>
</head>
<body>
<main>
  <h1>SimControl Client</h1>
  <div class="muted" id="host"></div>
  <div class="card">
    <dl>
      <dt>Status</dt><dd id="state">–</dd>
      <dt>Orchestrator</dt><dd id="orch">–</dd>
      <dt>Machine</dt><dd id="machine">–</dd>
      <dt>Mode</dt><dd id="mode">–</dd>
      <dt>Version</dt><dd id="ver">–</dd>
    </dl>
    <div class="actions">
      <a class="btn primary" id="ctl" target="_blank" aria-disabled="true">Open controller</a>
      <button id="reconnect">Reconnect</button>
    </div>
  </div>
  <div class="card" style="overflow-x:auto"><h2>Apps</h2>
    <table><thead><tr><th>App</th><th>State</th><th>PID</th><th>Details</th></tr></thead>
    <tbody id="apps"><tr><td colspan="4" class="muted">No apps started</td></tr></tbody></table>
  </div>
  <div class="card"><pre id="log"></pre></div>
</main>
<script>
const colors = { Connected:'#2ea04f', Connecting:'#e0a11b', 'Searching for orchestrator':'#e0a11b' };
const appColors = { READY:'#2ea04f', STARTING:'#e0a11b', STOPPING:'#e0a11b', CRASHED:'#d13c3c', FAILED:'#d13c3c' };
const el = id => document.getElementById(id);
const esc = s => String(s ?? '').replace(/[&<>"]/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]));
async function refresh() {
  try {
    const s = await (await fetch('/api/status')).json();
    el('host').textContent = s.hostname;
    el('state').innerHTML = `<span class="dot" style="background:${colors[s.state] || '#8a8f98'}"></span>${esc(s.state)}`;
    el('orch').textContent = s.orchestrator ? `${s.orchestrator.name || 'unnamed'} (${s.orchestrator.host}:${s.orchestrator.agentPort})` : '–';
    el('machine').textContent = s.machineId ? `${s.machineId} (system ${s.systemId})`
      : (s.state === 'Connected' ? 'not in the orchestrator\'s machine list' : '–');
    el('apps').innerHTML = s.apps.length ? s.apps.map(a =>
      `<tr><td>${esc(a.app_name)}</td><td><span class="dot" style="background:${appColors[a.state] || '#8a8f98'}"></span>${esc(a.state)}</td>` +
      `<td>${a.pid || ''}</td><td class="muted">${esc(a.message)}</td></tr>`).join('')
      : '<tr><td colspan="4" class="muted">No apps started</td></tr>';
    el('mode').textContent = s.autoDiscovery ? 'Auto-discovery (UDP broadcast)' : 'Configured address';
    el('ver').textContent = s.version;
    const ctl = el('ctl');
    if (s.controllerUrl) { ctl.href = s.controllerUrl; ctl.setAttribute('aria-disabled', 'false'); }
    else { ctl.removeAttribute('href'); ctl.setAttribute('aria-disabled', 'true'); }
    const log = el('log'), atBottom = log.scrollTop + log.clientHeight >= log.scrollHeight - 4;
    log.innerHTML = s.logs.map(l => `<span class="${l.level}">${new Date(l.t).toLocaleTimeString()} [${l.level}] ${esc(l.text)}</span>`).join('\n');
    if (atBottom) log.scrollTop = log.scrollHeight;
  } catch (e) { el('state').textContent = 'Client not responding'; }
}
el('reconnect').onclick = () => fetch('/api/reconnect', { method: 'POST' }).then(refresh);
refresh(); setInterval(refresh, 1000);
</script>
</body>
</html>
)HTML";

} // namespace

std::string controllerUrl(const Status& s) {
    if (s.state != State::Connected || s.orchestrator.webPort == 0)
        return {};
    return "http://" + s.orchestrator.host + ":" + std::to_string(s.orchestrator.webPort) + "/";
}

StatusPage::StatusPage(ClientService& service, unsigned short port) : service_(service), port_(port) {}

StatusPage::~StatusPage() { stop(); }

bool StatusPage::start(std::string* error) {
    if (port_ == 0)
        return true;  // disabled
    http_ = std::make_unique<httplib::Server>();
    http_->Get("/", [](const httplib::Request&, httplib::Response& res) {
        res.set_content(kPage, "text/html; charset=utf-8");
    });
    http_->Get("/api/status", [this](const httplib::Request&, httplib::Response& res) {
        res.set_content(statusJson(), "application/json");
    });
    http_->Post("/api/reconnect", [this](const httplib::Request&, httplib::Response& res) {
        service_.reconnect();
        res.status = 204;
    });
    if (!http_->bind_to_port("127.0.0.1", port_)) {
        if (error)
            *error = "status page: cannot listen on 127.0.0.1:" + std::to_string(port_);
        http_.reset();
        return false;
    }
    thread_ = std::thread([this] { http_->listen_after_bind(); });
    running_ = true;
    spdlog::info("status page on {}", url());
    return true;
}

void StatusPage::stop() {
    if (http_)
        http_->stop();
    if (thread_.joinable())
        thread_.join();
    http_.reset();
    running_ = false;
}

std::string StatusPage::url() const { return "http://127.0.0.1:" + std::to_string(port_) + "/"; }

std::string StatusPage::statusJson() const {
    using simcore::json::str;
    const auto s = service_.status();
    std::string js = "{\"hostname\":" + str(simcore::netinfo::hostName()) + ",\"version\":" + str(simcore::kVersion) +
                     ",\"state\":" + str(toString(s.state)) +
                     ",\"autoDiscovery\":" + (s.autoDiscovery ? "true" : "false") + ",\"orchestrator\":";
    if (s.state == State::Connecting || s.state == State::Connected) {
        js += "{\"host\":" + str(s.orchestrator.host) + ",\"name\":" + str(s.orchestrator.name) +
              ",\"agentPort\":" + std::to_string(s.orchestrator.agentPort) +
              ",\"webPort\":" + std::to_string(s.orchestrator.webPort) + "}";
    } else {
        js += "null";
    }
    js += ",\"systemId\":" + str(s.systemId) + ",\"machineId\":" + str(s.machineId) +
          ",\"apps\":" + nlohmann::json(service_.apps()).dump();
    js += ",\"controllerUrl\":" + str(controllerUrl(s)) + ",\"logs\":" + simcore::json::recentLogs() + "}";
    return js;
}

} // namespace simclient
