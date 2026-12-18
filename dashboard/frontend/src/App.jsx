import React, { useEffect, useMemo, useState } from 'react'
import Chart from './Chart.jsx'
import ExperimentsView from './ExperimentsView.jsx'
import LiveDiagnostics from './LiveDiagnostics.jsx'
import { initialLanguage, translate } from './i18n.js'

async function getJson(url, options) {
  const response = await fetch(url, { credentials: 'same-origin', ...options })
  const data = await response.json()
  if (!response.ok) throw new Error(data.detail || `HTTP ${response.status}`)
  return data
}

function clock(value, language) {
  return value ? new Date(value).toLocaleString(language === 'en' ? 'en-US' : 'zh-CN', { hour12: false }) : '—'
}

function metric(value, unit, decimals = 2) {
  return typeof value === 'number' ? `${value.toFixed(decimals)} ${unit}` : '—'
}

function panelOption(x, series, units = '', dualAxis = false) {
  const option = {
    animationDuration: 300,
    backgroundColor: 'transparent',
    color: ['#29c9ff', '#3684ff', '#8c77ff'],
    grid: { left: 48, right: 24, top: 36, bottom: 38 },
    tooltip: { trigger: 'axis', backgroundColor: '#092447', borderColor: '#3489d7', textStyle: { color: '#e3f5ff' } },
    legend: { top: 0, textStyle: { color: '#9ebcda' } },
    xAxis: { type: 'category', data: x, boundaryGap: false, axisLine: { lineStyle: { color: '#396082' } }, axisLabel: { color: '#8eafcf' } },
    yAxis: { type: 'value', name: units, nameTextStyle: { color: '#8eafcf' }, splitLine: { lineStyle: { color: '#183e63' } }, axisLabel: { color: '#8eafcf' } },
    series: series.map((s, i) => ({ ...s, type: 'line', yAxisIndex: dualAxis && i === 1 ? 1 : 0, smooth: true, showSymbol: false, areaStyle: { opacity: 0.06 }, lineStyle: { width: 2 } }))
  }
  if (dualAxis) {
    option.grid.right = 62
    option.yAxis = [{ ...option.yAxis, name: 'token/Wh' }, { ...option.yAxis, name: 'V', position: 'right' }]
  }
  return option
}

function NodeCard({ node, index, connected, isControl, t, language }) {
  const valid = connected && node?.quality === 'verified_live'
  const m = valid ? node.measurement : null
  const quality = connected ? node?.quality : 'stale_or_offline'
  return <article className={`node-card ${valid ? 'node-live' : ''}`}>
    <div className="node-top"><span className="node-index">0{index + 1}</span><span className={`badge ${valid ? 'good' : 'muted'}`}>{t(quality)}</span></div>
    <div className="node-name">{t('node')} {String(index + 1).padStart(2, '0')}</div>
    <div className="node-sub">{node?.device_id || t('unmapped')} · {isControl ? t('realLink') : t('gridNode')}</div>
    <div className="node-metrics">
      <div><span>{t('batteryVoltage')}</span><strong>{metric(m?.vbat_v, 'V')}</strong></div>
      <div><span>{t('batteryCurrent')}</span><strong>{metric(m?.ibat_a, 'A')}</strong></div>
      <div><span>{t('fault')}</span><strong>{valid ? `0x${Number(node.fault_mask ?? 0).toString(16).padStart(8, '0')}` : '—'}</strong></div>
    </div>
    <div className="node-footer">{t('latestMeasurement')}{valid ? clock(node.measurement_time_utc, language) : t('noVerifiedData')}</div>
  </article>
}

function LiveView({ snapshot, connected, t, language }) {
  const nodes = snapshot?.nodes || Array.from({ length: 3 }, (_, i) => ({ device_id: `esp32-00${i + 1}`, quality: 'pending_validation' }))
  const [history, setHistory] = useState([])
  useEffect(() => {
    const device = snapshot?.control_device_id
    if (!device) return
    let alive = true
    const refresh = () => getJson(`/api/public/history?device_id=${encodeURIComponent(device)}&minutes=60`)
      .then(data => { if (alive) setHistory(data.points) }).catch(() => { if (alive) setHistory([]) })
    refresh()
    const timer = setInterval(refresh, 10000)
    return () => { alive = false; clearInterval(timer) }
  }, [snapshot?.control_device_id])
  const chart = useMemo(() => panelOption(
    history.map(p => new Date(p.timestamp_utc).toLocaleTimeString(language === 'en' ? 'en-US' : 'zh-CN', { hour12: false })),
    [{ name: `${t('batteryVoltage')} V`, data: history.map(p => p.values.vbat_v ?? null) },
     { name: `${t('batteryCurrent')} A`, data: history.map(p => p.values.ibat_a ?? null) }]
  ), [history, language])
  const liveCount = connected ? nodes.filter(n => n.quality === 'verified_live').length : 0
  const controlNode = nodes.find(n => n.device_id === snapshot?.control_device_id)
  return <>
    <LiveDiagnostics t={t} language={language} />
    <section className="summary-grid">
      <div className="summary-card"><span>{t('realNodeCount')}</span><strong>{liveCount}<small> / 3</small></strong><em>{t('verifiedOnly')}</em></div>
      <div className="summary-card"><span>{t('controlLink')}</span><strong>{connected && controlNode?.quality === 'verified_live' ? t('observable') : t('pending_validation')}</strong><em>STM32 · ESP32 · MQTT</em></div>
      <div className="summary-card"><span>{t('updatedAt')}</span><strong className="small-strong">{clock(snapshot?.server_time_utc, language)}</strong><em>{t('serverUtc')}</em></div>
    </section>
    <section className="panel topology">
      <div className="section-heading"><div><span className="eyebrow">{t('energyNetwork')}</span><h2>{t('microgrid')}</h2></div><span className="subtle">{t('noSyntheticFill')}</span></div>
      <div className="network"><div className="bus"><span>{t('dcBus')}</span><strong>{t('topology')}</strong><small>{t('verifiedFlowOnly')}</small></div><div className="node-grid">{nodes.map((n, i) => <NodeCard key={n.device_id} node={n} index={i} connected={connected} isControl={n.device_id === snapshot?.control_device_id} t={t} language={language} />)}</div></div>
    </section>
    <section className="panel trend">
      <div className="section-heading"><div><span className="eyebrow">{t('liveTelemetry')}</span><h2>{t('recentHour')}</h2></div><span className="subtle">{t('verifiedSource')}</span></div>
      {connected && history.length ? <Chart option={chart} label={t('chartLabel')} /> : <div className="empty-chart">{t('noHistory')}</div>}
      <p className="footnote">{t('noPvSensor')}</p>
    </section>
  </>
}

function SimulationView({ t }) {
  const [data, setData] = useState(null)
  const [cursor, setCursor] = useState(0)
  useEffect(() => { getJson('/api/public/simulation').then(setData).catch(() => setData({ available: false, points: [] })) }, [])
  const points = data?.points || []
  const current = points[Math.min(cursor, points.length - 1)]
  const option = useMemo(() => panelOption(
    points.map(p => `${p.time_h.toFixed(1)}h`),
    [{ name: t('price'), data: points.map(p => p.price_token_per_Wh) },
     { name: t('busVoltage'), data: points.map(p => p.vbus_V) }], '', true
  ), [points, t])
  return <section className="panel simulation">
    <div className="section-heading"><div><span className="eyebrow">{t('emsModel')}</span><h2>{t('simTitle')}</h2></div><span className="badge simulation-badge">{t('simBadge')}</span></div>
    <p className="intro">{t('simIntro')}</p>
    {data?.available ? <>
      <div className="sim-cards">{[1, 2, 3].map(i => <div className="summary-card" key={i}><span>{t('node')} 0{i}</span><strong>{current ? t(current[`role_node_${i}`]) : '—'}</strong><em>SOC {metric(current?.[`soc_node_${i}`], '%', 1)}</em></div>)}</div>
      <div className="sim-stats"><span>{t('simTime')} <b>{current?.time_h.toFixed(1)} h</b></span><span>{t('tradedEnergy')} <b>{metric(current?.traded_energy_Wh, 'Wh', 3)}</b></span><span>{t('busStatus')} <b>{current ? t(current.trading_status) : '—'}</b></span></div>
      <input className="time-slider" type="range" min="0" max={Math.max(0, points.length - 1)} value={cursor} onChange={e => setCursor(Number(e.target.value))} aria-label={t('selectSimTime')} />
      <Chart option={option} height={350} label={t('chartLabel')} />
      <p className="footnote">{t('simFootnote')}</p>
    </> : <div className="empty-chart">{t('noSimData')}</div>}
  </section>
}

function OperatorView({ t, language }) {
  const [session, setSession] = useState(null)
  const [username, setUsername] = useState('')
  const [password, setPassword] = useState('')
  const [readiness, setReadiness] = useState(null)
  const [commands, setCommands] = useState([])
  const [power, setPower] = useState('1')
  const [notice, setNotice] = useState(null)
  const noticeText = notice ? t(notice.key, ...notice.args.map(arg => t(arg))) : ''
  useEffect(() => { getJson('/api/session').then(setSession).catch(() => {}) }, [])
  useEffect(() => {
    if (!session) return
    const refresh = () => Promise.all([getJson('/api/operator/readiness'), getJson('/api/operator/commands')])
      .then(([r, c]) => { setReadiness(r); setCommands(c.commands) }).catch(e => setNotice({ key: e.message, args: [] }))
    refresh()
    const timer = setInterval(refresh, 3000)
    return () => clearInterval(timer)
  }, [session])
  async function login(event) {
    event.preventDefault()
    try {
      const result = await getJson('/api/login', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ username, password }) })
      setSession(result); setPassword(''); setNotice({ key: 'loggedIn', args: [] })
    } catch (error) { setNotice({ key: 'loginError', args: [error.message] }) }
  }
  async function issue(mode) {
    if (!window.confirm(mode === 'STOP' ? t('confirmStop') : t('confirmCharge', power))) return
    try {
      const result = await getJson('/api/operator/command', {
        method: 'POST', headers: { 'Content-Type': 'application/json', 'X-CSRF-Token': session.csrf },
        body: JSON.stringify({ device_id: readiness.device_id, mode, target_power_w: mode === 'STOP' ? 0 : Number(power), idempotency_key: crypto.randomUUID(), confirmed: true })
      })
      setNotice(result.status === 'publish_unknown'
        ? { key: 'publishUnknown', args: [result.command_id] }
        : { key: 'commandAwaiting', args: [result.command_id, result.status] })
    } catch (error) { setNotice({ key: 'commandError', args: [error.message] }) }
  }
  async function logout() {
    try { await getJson('/api/logout', { method: 'POST', headers: { 'X-CSRF-Token': session.csrf } }) } catch { /* clear local view */ }
    setSession(null); setReadiness(null); setCommands([])
  }
  if (!session) return <section className="panel login-panel"><span className="eyebrow">{t('operatorAccess')}</span><h2>{t('operatorLogin')}</h2><p>{t('loginIntro')}</p><form onSubmit={login}><label>{t('username')}<input value={username} onChange={e => setUsername(e.target.value)} autoComplete="username" required /></label><label>{t('password')}<input value={password} onChange={e => setPassword(e.target.value)} type="password" autoComplete="current-password" required /></label><button type="submit">{t('loginButton')}</button></form>{noticeText && <p className="notice">{noticeText}</p>}</section>
  return <div className="operator-grid"><section className="panel"><div className="section-heading"><div><span className="eyebrow">{t('operatorHeading')}</span><h2>{t('operatorConsole')}</h2></div><button className="ghost" onClick={logout}>{t('logout')} {session.username}</button></div><div className="readiness"><span>{t('device')}{readiness?.device_id || '—'}</span><span className={`badge ${readiness?.blocker ? 'warn' : 'good'}`}>{readiness?.blocker ? t(readiness.blocker) : t('chargeReady')}</span></div><label className="power-input">{t('targetPower')}<input type="number" min="0.1" step="0.1" max={readiness?.max_charge_w || 0} value={power} onChange={e => setPower(e.target.value)} /></label><div className="control-buttons"><button disabled={!!readiness?.blocker} onClick={() => issue('CHARGE')}>{t('chargeButton')}</button><button className="stop" disabled={!readiness?.stop_available} onClick={() => issue('STOP')}>{t('stopButton')}</button></div><p className="footnote">{t('controlFootnote')}</p>{noticeText && <p className="notice">{noticeText}</p>}</section><section className="panel"><span className="eyebrow">{t('commandAuditHeading')}</span><h2>{t('commandAudit')}</h2><div className="command-list">{commands.length ? commands.map(c => <div className="command-item" key={c.command_id}><span><b>{t(c.mode)}</b> {metric(c.target_power_w, 'W', 1)}<small>{clock(c.created_utc, language)} · {c.issued_by}</small></span><span className={`badge ${c.status === 'verified_output' ? 'good' : ['rejected', 'publish_failed', 'publish_unknown', 'timed_out', 'output_unverified'].includes(c.status) ? 'warn' : 'muted'}`}>{t(c.status)}{c.reason ? ` · ${t(c.reason)}` : ''}</span></div>) : <div className="empty-chart">{t('noCommands')}</div>}</div></section></div>
}

export default function App() {
  const [tab, setTab] = useState(() => ['live', 'sim', 'experiments', 'operator'].includes(window.location.hash.slice(1)) ? window.location.hash.slice(1) : 'live')
  const [language, setLanguage] = useState(initialLanguage)
  const [snapshot, setSnapshot] = useState(null)
  const [connected, setConnected] = useState(false)
  const t = useMemo(() => (key, ...args) => translate(language, key, ...args), [language])
  useEffect(() => {
    document.documentElement.lang = language === 'en' ? 'en' : 'zh-CN'
    try { localStorage.setItem('capstone-dashboard-language', language) } catch { /* storage may be unavailable */ }
  }, [language])
  useEffect(() => {
    getJson('/api/public/snapshot').then(setSnapshot).catch(() => {})
    const source = new EventSource('/api/public/stream')
    source.addEventListener('snapshot', event => { setSnapshot(JSON.parse(event.data)); setConnected(true) })
    source.onerror = () => setConnected(false)
    return () => source.close()
  }, [])
  useEffect(() => { window.history.replaceState(null, '', `${window.location.pathname}${window.location.search}#${tab}`) }, [tab])
  return <div className="app-shell"><div className="ambient ambient-one" /><div className="ambient ambient-two" /><header className="topbar"><div className="brand"><span className="brand-mark">◈</span><div><b>CAPSTONE <span>MICROGRID</span></b><small>{t('brandTagline')}</small></div></div><nav><button className={tab === 'live' ? 'active' : ''} onClick={() => setTab('live')}>{t('navLive')}</button><button className={tab === 'sim' ? 'active' : ''} onClick={() => setTab('sim')}>{t('navSim')}</button><button className={tab === 'experiments' ? 'active' : ''} onClick={() => setTab('experiments')}>{t('navExperiments')}</button><button className={tab === 'operator' ? 'active' : ''} onClick={() => setTab('operator')}>{t('navOperator')}</button></nav><div className="language-switch" role="group" aria-label="Language / 语言"><button type="button" className={language === 'zh' ? 'active' : ''} aria-pressed={language === 'zh'} onClick={() => setLanguage('zh')}>中文</button><button type="button" className={language === 'en' ? 'active' : ''} aria-pressed={language === 'en'} onClick={() => setLanguage('en')}>EN</button></div><div className={`connection ${connected ? 'is-connected' : ''}`}><i />{connected ? t('connected') : t('disconnected')}</div></header><main>{tab === 'live' && <button className="experiment-banner" onClick={() => setTab('experiments')}>{t('experimentBanner')} <span aria-hidden="true">→</span></button>}<div className="hero"><div><span className="eyebrow">DC MICROGRID / CAPSTONE II</span><h1>{tab === 'live' ? t('heroLive') : tab === 'sim' ? t('heroSim') : tab === 'experiments' ? t('heroExperiments') : t('heroOperator')}</h1><p>{tab === 'live' ? t('heroLiveSub') : tab === 'sim' ? t('heroSimSub') : tab === 'experiments' ? t('heroExperimentsSub') : t('heroOperatorSub')}</p></div><div className="hero-orbit" aria-hidden="true"><span /></div></div>{tab === 'live' ? <LiveView snapshot={snapshot} connected={connected} t={t} language={language} /> : tab === 'sim' ? <SimulationView t={t} /> : tab === 'experiments' ? <ExperimentsView t={t} /> : <OperatorView t={t} language={language} />}</main><footer>{t('footer')} {clock(snapshot?.server_time_utc, language)}</footer></div>
}
