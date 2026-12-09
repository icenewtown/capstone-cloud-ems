import React, { useEffect, useMemo, useState } from 'react'
import MicrogridTopology from './MicrogridTopology.jsx'
import LiveTradingPanel from './LiveTradingPanel.jsx'
import MpptTrackerPanel from './MpptTrackerPanel.jsx'
import HardwareMilestones from './HardwareMilestones.jsx'
import SimulationReplay from './SimulationReplay.jsx'
import ExperimentsView from './ExperimentsView.jsx'
import { initialLanguage, translate } from './i18n.js'

// Public read-only live 2-node microgrid monitor & bench validation showcase.
export default function PublicExperimentsApp() {
  const [language, setLanguage] = useState(initialLanguage)
  const [overview, setOverview] = useState(null)
  const [archive, setArchive] = useState(null)
  const [apiAvailable, setApiAvailable] = useState(false)
  const [showLegacyArchive, setShowLegacyArchive] = useState(false)

  const t = useMemo(() => (key, ...args) => translate(language, key, ...args), [language])
  const isEn = language === 'en'

  useEffect(() => {
    document.documentElement.lang = isEn ? 'en' : 'zh-CN'
    document.title = isEn
      ? 'XMUM EEE414 Capstone · Two-Node DC Microgrid & P2P EMS Monitor'
      : 'XMUM EEE414 Capstone · 双节点低压直流微电网与 P2P 交易监控'
    try { localStorage.setItem('capstone-dashboard-language', language) } catch { /* optional */ }
  }, [language, isEn])

  // Poll live 2-node overview every 2 seconds
  useEffect(() => {
    let active = true
    let inFlight = false
    const controller = new AbortController()
    async function poll() {
      if (inFlight) return
      inFlight = true
      try {
        const res = await fetch('/api/public/live-overview', { signal: controller.signal, cache: 'no-store' })
        if (!res.ok) throw new Error('live-overview unavailable')
        const body = await res.json()
        if (active) { setOverview(body); setApiAvailable(true) }
      } catch {
        if (active) setApiAvailable(false)
      } finally {
        inFlight = false
      }
    }
    poll()
    const timer = setInterval(poll, 2000)
    return () => { active = false; controller.abort(); clearInterval(timer) }
  }, [])

  // Fetch archived bench milestones once
  useEffect(() => {
    let active = true
    fetch('/api/public/experiments', { cache: 'no-store' })
      .then(r => (r.ok ? r.json() : null))
      .then(data => { if (active && data) setArchive(data) })
      .catch(() => {})
    return () => { active = false }
  }, [])

  const brokerOk = apiAvailable && overview?.broker_connected === true
  const onlineCount = (overview?.active_nodes || []).filter(n => n.connection !== 'offline').length
  const serverStamp = overview?.server_time_utc
    ? new Date(overview.server_time_utc).toLocaleTimeString(isEn ? 'en-GB' : 'zh-CN', { hour12: false })
    : '—'

  return (
    <div className="academic-shell">
      <header className="acad-topbar">
        <div className="topbar-inner">
          <div className="brand-block">
            <span className="brand-crest" aria-hidden="true">DC</span>
            <div>
              <div className="brand-title">XMUM EEE414 · CAPSTONE II <span className="group-tag">Group 6</span></div>
              <div className="brand-sub">
                {isEn
                  ? 'Two-Node Low-Voltage DC Microgrid · MPPT-1210-HUS & Cloud P2P EMS'
                  : '双节点低压直流微电网 · MPPT-1210-HUS 硬件与云端 P2P 能源交易系统'}
              </div>
            </div>
          </div>

          <div className="topbar-controls">
            <span className={`pill ${brokerOk ? 'badge-good' : 'badge-danger'}`}>
              <i className={`live-dot ${brokerOk ? 'pulse-green' : 'dot-red'}`} />
              {brokerOk
                ? (isEn ? `MQTT Live (${onlineCount}/2 Nodes)` : `MQTT 在线 (${onlineCount}/2 节点)`)
                : (isEn ? 'Broker Offline' : 'Broker 离线')}
            </span>
            <span className="pill badge-muted hide-sm">
              {isEn ? `Read-Only · ${serverStamp}` : `只读观测 · ${serverStamp}`}
            </span>
            <div className="lang-toggle" role="group" aria-label="Language / 语言">
              {['zh', 'en'].map(code => (
                <button
                  key={code}
                  type="button"
                  className={language === code ? 'active' : ''}
                  aria-pressed={language === code}
                  onClick={() => setLanguage(code)}
                >
                  {code === 'zh' ? '中文' : 'EN'}
                </button>
              ))}
            </div>
          </div>
        </div>

        <nav className="section-nav" aria-label="Section navigation">
          <div className="section-nav-inner">
            <a href="#topology">{isEn ? '1. 2-Node Topology' : '1. 双节点拓扑与撮合'}</a>
            <a href="#live-nodes">{isEn ? '2. Live Telemetry & ACK' : '2. 实时曲线与回执'}</a>
            <a href="#mppt-tracker">{isEn ? '3. MPPT Live Trace' : '3. MPPT 实时轨迹'}</a>
            <a href="#hardware-validation">{isEn ? '4. Hardware Validation' : '4. 硬件实测验证'}</a>
            <a href="#sim-24h">{isEn ? '5. 24h EMS Model' : '5. 24h 算法基线'}</a>
            <a href="#archive">{isEn ? '6. Nov 27 Archive' : '6. 历史归档'}</a>
          </div>
        </nav>
      </header>

      <main className="acad-main">
        <section className="hero-banner">
          <div>
            <div className="hero-eyebrow">
              {isEn
                ? 'PROTOTYPE LIVE MONITOR · ALIYUN ECS (120.55.184.134) · TLS MQTT :8883'
                : 'PROTOTYPE 实时观测大屏 · 阿里云 ECS (120.55.184.134) · TLS MQTT :8883'}
            </div>
            <h1>
              {isEn
                ? 'Two-Node DC Microgrid Control & Cloud P2P Trading Platform'
                : '双节点低压直流微电网功率控制与云端 P2P 能源交易平台'}
            </h1>
            <p className="hero-desc">
              {isEn
                ? 'End-to-end integration of STM32L072 synchronous Buck converter hardware (Board B, 94.3% measured peak efficiency), dual physical ESP32 TLS/MQTT gateways, and real-time 2-node cloud EMS matching.'
                : '完整集成 STM32L072 同步 Buck 功率板（Board B，实测最高板端效率 94.3%）、双物理 ESP32 TLS/MQTT 网关与阿里云 2 节点实时 EMS 撮合引擎，透明区分实板硬件、半实物仿真与离线基线数据。'}
            </p>
          </div>
          <div className="hero-meta-card">
            <div><span>{isEn ? 'Active Topology' : '当前拓扑模式'}</span><strong>2-Node Active (001 ↔ 002)</strong></div>
            <div><span>{isEn ? 'Bus Protection' : '母线欠压保护线'}</span><strong>V_BUS ≥ 9.0 V (3S 12 V)</strong></div>
            <div><span>{isEn ? 'Public Access' : '公网安全策略'}</span><strong>Strict Read-Only (GET)</strong></div>
          </div>
        </section>

        <MicrogridTopology overview={overview} language={language} />
        <LiveTradingPanel overview={overview} language={language} />
        <MpptTrackerPanel overview={overview} language={language} />
        <HardwareMilestones archive={archive} language={language} />
        <SimulationReplay language={language} />

        <section className="card-panel legacy-archive-panel" id="archive">
          <div className="panel-head">
            <div>
              <span className="kicker">{isEn ? 'SECTION 6 · HISTORICAL BENCH ARCHIVE' : '六、早期校准历史归档（2026-11-27）'}</span>
              <h2>{isEn ? 'Stage 1 High-Range V_SOLAR Five-Point Verification Archive' : '2026-11-27 高压段五点一致性核验原始档案'}</h2>
            </div>
            <button type="button" className="btn-outline" onClick={() => setShowLegacyArchive(v => !v)}>
              {showLegacyArchive
                ? (isEn ? 'Hide Archive ▲' : '收起归档 ▲')
                : (isEn ? 'Expand Nov 27 Archive ▼' : '展开 11/27 原始档案 ▼')}
            </button>
          </div>
          {showLegacyArchive && (
            <div className="legacy-inner">
              <ExperimentsView t={t} />
            </div>
          )}
        </section>
      </main>

      <footer className="acad-footer">
        <div>XMUM EEE414 Capstone Project II · Group 6 · MPPT-1210-HUS + ESP32 + Aliyun Cloud EMS</div>
        <div>{isEn ? 'Public Read-Only Telemetry & Bench Evidence Portal' : '公网只读遥测与硬件实测证据展示门户'}</div>
      </footer>
    </div>
  )
}
