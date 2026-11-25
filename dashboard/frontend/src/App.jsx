import React, { useEffect, useMemo, useState } from 'react'
import Chart from './Chart.jsx'

const qualityLabel = {
  verified_live: '实物实时',
  no_verified_measurement: '测量待验证',
  diagnostic_or_simulated: '诊断／模拟',
  stale_or_offline: '数据已过期',
  pending_validation: '待验收'
}

async function getJson(url, options) {
  const response = await fetch(url, { credentials: 'same-origin', ...options })
  const data = await response.json()
  if (!response.ok) throw new Error(data.detail || `HTTP ${response.status}`)
  return data
}

function clock(value) {
  return value ? new Date(value).toLocaleString('zh-CN', { hour12: false }) : '—'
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

function NodeCard({ node, index, connected, isControl }) {
  const valid = connected && node?.quality === 'verified_live'
  const m = valid ? node.measurement : null
  const quality = connected ? node?.quality : 'stale_or_offline'
  return <article className={`node-card ${valid ? 'node-live' : ''}`}>
    <div className="node-top"><span className="node-index">0{index + 1}</span><span className={`badge ${valid ? 'good' : 'muted'}`}>{qualityLabel[quality] || '待验收'}</span></div>
    <div className="node-name">NODE {String(index + 1).padStart(2, '0')}</div>
    <div className="node-sub">{node?.device_id || '未映射'} · {isControl ? 'MPPT 实物链路' : '微电网节点'}</div>
    <div className="node-metrics">
      <div><span>电池电压</span><strong>{metric(m?.vbat_v, 'V')}</strong></div>
      <div><span>电池电流</span><strong>{metric(m?.ibat_a, 'A')}</strong></div>
      <div><span>故障</span><strong>{valid ? `0x${Number(node.fault_mask ?? 0).toString(16).padStart(8, '0')}` : '—'}</strong></div>
    </div>
    <div className="node-footer">最新实测：{valid ? clock(node.measurement_time_utc) : '暂无经验证数据'}</div>
  </article>
}

function LiveView({ snapshot, connected }) {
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
    history.map(p => new Date(p.timestamp_utc).toLocaleTimeString('zh-CN', { hour12: false })),
    [{ name: '电池电压 V', data: history.map(p => p.values.vbat_v ?? null) },
     { name: '电池电流 A', data: history.map(p => p.values.ibat_a ?? null) }]
  ), [history])
  const liveCount = connected ? nodes.filter(n => n.quality === 'verified_live').length : 0
  const controlNode = nodes.find(n => n.device_id === snapshot?.control_device_id)
  return <>
    <section className="summary-grid">
      <div className="summary-card"><span>实物实时节点</span><strong>{liveCount}<small> / 3</small></strong><em>仅统计经验证测量</em></div>
      <div className="summary-card"><span>控制链路</span><strong>{connected && controlNode?.quality === 'verified_live' ? '可观察' : '待验收'}</strong><em>STM32 · ESP32 · MQTT</em></div>
      <div className="summary-card"><span>数据更新时间</span><strong className="small-strong">{clock(snapshot?.server_time_utc)}</strong><em>服务器 UTC 数据时间</em></div>
    </section>
    <section className="panel topology">
      <div className="section-heading"><div><span className="eyebrow">ENERGY NETWORK</span><h2>三节点微电网</h2></div><span className="subtle">未验收节点不填充模拟数值</span></div>
      <div className="network"><div className="bus"><span>DC BUS</span><strong>实时拓扑</strong><small>仅对已验证路径显示能量流</small></div><div className="node-grid">{nodes.map((n, i) => <NodeCard key={n.device_id} node={n} index={i} connected={connected} isControl={n.device_id === snapshot?.control_device_id} />)}</div></div>
    </section>
    <section className="panel trend">
      <div className="section-heading"><div><span className="eyebrow">LIVE TELEMETRY</span><h2>最近 60 分钟</h2></div><span className="subtle">数据来源：已验证的实物遥测</span></div>
      {connected && history.length ? <Chart option={chart} /> : <div className="empty-chart">暂无经验证的电压与电流历史数据</div>}
      <p className="footnote">板上没有独立 PV 输入电流传感器；页面不把 PV 输入功率或效率标为板载实测。</p>
    </section>
  </>
}

function SimulationView() {
  const [data, setData] = useState(null)
  const [cursor, setCursor] = useState(0)
  useEffect(() => { getJson('/api/public/simulation').then(setData).catch(() => setData({ available: false, points: [] })) }, [])
  const points = data?.points || []
  const current = points[Math.min(cursor, points.length - 1)]
  const option = useMemo(() => panelOption(
    points.map(p => `${p.time_h.toFixed(1)}h`),
    [{ name: '交易价格 token/Wh', data: points.map(p => p.price_token_per_Wh) },
     { name: '母线电压 V', data: points.map(p => p.vbus_V) }], '', true
  ), [points])
  return <section className="panel simulation">
    <div className="section-heading"><div><span className="eyebrow">THREE-NODE EMS MODEL</span><h2>EMS 24 小时算法仿真</h2></div><span className="badge simulation-badge">仿真数据 · 非实物</span></div>
    <p className="intro">独立展示三节点角色、交易和母线保护的合成结果。这里的数据不参与设备控制。</p>
    {data?.available ? <>
      <div className="sim-cards">{[1, 2, 3].map(i => <div className="summary-card" key={i}><span>NODE 0{i}</span><strong>{current?.[`role_node_${i}`] || '—'}</strong><em>SOC {metric(current?.[`soc_node_${i}`], '%', 1)}</em></div>)}</div>
      <div className="sim-stats"><span>仿真时刻 <b>{current?.time_h.toFixed(1)} h</b></span><span>交易能量 <b>{metric(current?.traded_energy_Wh, 'Wh', 3)}</b></span><span>母线状态 <b>{current?.trading_status || '—'}</b></span></div>
      <input className="time-slider" type="range" min="0" max={Math.max(0, points.length - 1)} value={cursor} onChange={e => setCursor(Number(e.target.value))} aria-label="选择仿真时刻" />
      <Chart option={option} height={350} />
      <p className="footnote">每个点汇总 5 分钟合成输出；价格与电压使用该窗口末值，交易能量为窗口内累计。</p>
    </> : <div className="empty-chart">尚未安装可复现的 EMS 仿真输出文件</div>}
  </section>
}

function OperatorView() {
  const [session, setSession] = useState(null)
  const [username, setUsername] = useState('')
  const [password, setPassword] = useState('')
  const [readiness, setReadiness] = useState(null)
  const [commands, setCommands] = useState([])
  const [power, setPower] = useState('1')
  const [notice, setNotice] = useState('')
  useEffect(() => { getJson('/api/session').then(setSession).catch(() => {}) }, [])
  useEffect(() => {
    if (!session) return
    const refresh = () => Promise.all([getJson('/api/operator/readiness'), getJson('/api/operator/commands')])
      .then(([r, c]) => { setReadiness(r); setCommands(c.commands) }).catch(e => setNotice(e.message))
    refresh()
    const timer = setInterval(refresh, 3000)
    return () => clearInterval(timer)
  }, [session])
  async function login(event) {
    event.preventDefault()
    try {
      const result = await getJson('/api/login', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ username, password }) })
      setSession(result); setPassword(''); setNotice('已登录')
    } catch (error) { setNotice(`登录失败：${error.message}`) }
  }
  async function issue(mode) {
    if (!window.confirm(mode === 'STOP' ? '确认请求 STM32 停止充电？' : `确认请求 ${power} W Buck 充电？`)) return
    try {
      const result = await getJson('/api/operator/command', {
        method: 'POST', headers: { 'Content-Type': 'application/json', 'X-CSRF-Token': session.csrf },
        body: JSON.stringify({ device_id: readiness.device_id, mode, target_power_w: mode === 'STOP' ? 0 : Number(power), idempotency_key: crypto.randomUUID(), confirmed: true })
      })
      setNotice(result.status === 'publish_unknown'
        ? `命令 ${result.command_id}：MQTT 发布结果未知，可能已送达。请先核对回执；新的充电请求会保持锁定。`
        : `命令 ${result.command_id}：${result.status}。等待 STM32 回执和实测确认。`)
    } catch (error) { setNotice(`命令未执行：${error.message}`) }
  }
  async function logout() {
    try { await getJson('/api/logout', { method: 'POST', headers: { 'X-CSRF-Token': session.csrf } }) } catch { /* clear local view */ }
    setSession(null); setReadiness(null); setCommands([])
  }
  if (!session) return <section className="panel login-panel"><span className="eyebrow">OPERATOR ACCESS</span><h2>操作员登录</h2><p>公共页面始终只读；只有授权操作员可请求单套设备的 Buck 充电与停止。</p><form onSubmit={login}><label>用户名<input value={username} onChange={e => setUsername(e.target.value)} autoComplete="username" required /></label><label>密码<input value={password} onChange={e => setPassword(e.target.value)} type="password" autoComplete="current-password" required /></label><button type="submit">登录控制台</button></form>{notice && <p className="notice">{notice}</p>}</section>
  return <div className="operator-grid"><section className="panel"><div className="section-heading"><div><span className="eyebrow">OPERATOR CONSOLE</span><h2>单套实物控制</h2></div><button className="ghost" onClick={logout}>退出 {session.username}</button></div><div className="readiness"><span>设备：{readiness?.device_id || '—'}</span><span className={`badge ${readiness?.blocker ? 'warn' : 'good'}`}>{readiness?.blocker || '可提交充电请求'}</span></div><label className="power-input">目标充电功率 W<input type="number" min="0.1" step="0.1" max={readiness?.max_charge_w || 0} value={power} onChange={e => setPower(e.target.value)} /></label><div className="control-buttons"><button disabled={!!readiness?.blocker} onClick={() => issue('CHARGE')}>确认充电目标</button><button className="stop" disabled={!readiness?.stop_available} onClick={() => issue('STOP')}>停止充电</button></div><p className="footnote">发送成功不等于硬件执行。只有 STM32 回执和后续实测确认，页面才显示完成。</p>{notice && <p className="notice">{notice}</p>}</section><section className="panel"><span className="eyebrow">COMMAND AUDIT</span><h2>命令与回执</h2><div className="command-list">{commands.length ? commands.map(c => <div className="command-item" key={c.command_id}><span><b>{c.mode}</b> {metric(c.target_power_w, 'W', 1)}<small>{clock(c.created_utc)} · {c.issued_by}</small></span><span className={`badge ${c.status === 'verified_output' ? 'good' : ['rejected', 'publish_failed', 'publish_unknown', 'timed_out', 'output_unverified'].includes(c.status) ? 'warn' : 'muted'}`}>{c.status}{c.reason ? ` · ${c.reason}` : ''}</span></div>) : <div className="empty-chart">暂无命令记录</div>}</div></section></div>
}

export default function App() {
  const [tab, setTab] = useState('live')
  const [snapshot, setSnapshot] = useState(null)
  const [connected, setConnected] = useState(false)
  useEffect(() => {
    getJson('/api/public/snapshot').then(setSnapshot).catch(() => {})
    const source = new EventSource('/api/public/stream')
    source.addEventListener('snapshot', event => { setSnapshot(JSON.parse(event.data)); setConnected(true) })
    source.onerror = () => setConnected(false)
    return () => source.close()
  }, [])
  return <div className="app-shell"><div className="ambient ambient-one" /><div className="ambient ambient-two" /><header className="topbar"><div className="brand"><span className="brand-mark">◈</span><div><b>CAPSTONE <span>MICROGRID</span></b><small>LIVE ENERGY OBSERVATORY</small></div></div><nav><button className={tab === 'live' ? 'active' : ''} onClick={() => setTab('live')}>实时总览</button><button className={tab === 'sim' ? 'active' : ''} onClick={() => setTab('sim')}>EMS 仿真</button><button className={tab === 'operator' ? 'active' : ''} onClick={() => setTab('operator')}>操作员</button></nav><div className={`connection ${connected ? 'is-connected' : ''}`}><i />{connected ? '页面连接在线' : '页面连接断开'}</div></header><main><div className="hero"><div><span className="eyebrow">DC MICROGRID / CAPSTONE II</span><h1>{tab === 'live' ? '微电网实时总览' : tab === 'sim' ? 'EMS 算法仿真' : '设备控制台'}</h1><p>{tab === 'live' ? '实物状态、数据质量与能量路径一目了然' : tab === 'sim' ? '三节点交易模型 · 与实物数据明确分离' : '仅授权操作员 · 单套 Buck 充电控制'}</p></div><div className="hero-orbit" aria-hidden="true"><span /></div></div>{tab === 'live' ? <LiveView snapshot={snapshot} connected={connected} /> : tab === 'sim' ? <SimulationView /> : <OperatorView />}</main><footer>CAPSTONE · 真实测量与算法仿真分别标注 · 服务时间 {clock(snapshot?.server_time_utc)}</footer></div>
}
