import React, { useState } from 'react'

const fmt = (v, u = '', d = 2) => (typeof v === 'number' && Number.isFinite(v) ? `${v.toFixed(d)}${u ? ` ${u}` : ''}` : '—')

function connectionBadge(conn, isEn) {
  if (conn === 'online_hw') return { cls: 'badge-good', text: isEn ? 'ONLINE · REAL HW' : '在线 · 实板硬件' }
  if (conn === 'online_hil') return { cls: 'badge-amber', text: isEn ? 'ONLINE · HIL SIM' : '在线 · HIL 仿真' }
  return { cls: 'badge-muted', text: isEn ? 'OFFLINE' : '离线' }
}

function roleBadge(role, isEn) {
  if (role === 'Seller') return { cls: 'role-seller', text: isEn ? 'Seller' : '卖方 (Seller)' }
  if (role === 'Buyer') return { cls: 'role-buyer', text: isEn ? 'Buyer' : '买方 (Buyer)' }
  if (role === 'Neutral') return { cls: 'role-neutral', text: isEn ? 'Neutral' : '中性 (Neutral)' }
  return { cls: 'role-unknown', text: '—' }
}

export default function MicrogridTopology({ overview, language }) {
  const [showReserved, setShowReserved] = useState(false)
  const isEn = language === 'en'
  const nodes = overview?.active_nodes || []
  const reserved = overview?.reserved_nodes || []
  const trading = overview?.trading || {}

  const nodeB = nodes.find(n => n.device_id === 'esp32-002') || { device_id: 'esp32-002', connection: 'offline', provenance: 'real_hw' }
  const nodeR = nodes.find(n => n.device_id === 'esp32-001') || { device_id: 'esp32-001', connection: 'offline', provenance: 'hil_simulated' }

  const activeTrade = trading.trades && trading.trades.length > 0 ? trading.trades[0] : null
  const flowLeftToRight = activeTrade && activeTrade.seller_id === 'esp32-002'
  const flowRightToLeft = activeTrade && activeTrade.seller_id === 'esp32-001'
  const busSuspended = trading.status === 'bus_suspended'

  const statusMeta = (() => {
    if (trading.status === 'matching_live') {
      return {
        cls: 'badge-good',
        title: isEn ? 'LIVE P2P MATCHING' : '双节点实时撮合中',
        sub: isEn
          ? `${activeTrade.seller_id} → ${activeTrade.buyer_id} · ${fmt(activeTrade.power_w, 'W', 2)}`
          : `${activeTrade.seller_id} → ${activeTrade.buyer_id} · 传输 ${fmt(activeTrade.power_w, 'W', 2)}`,
      }
    }
    if (busSuspended) {
      return {
        cls: 'badge-danger',
        title: isEn ? 'DC BUS SUSPENDED' : '直流母线欠压保护',
        sub: isEn ? `Min Vbus < ${trading.vbus_threshold_v} V` : `最低母线电压低于 ${trading.vbus_threshold_v} V 保护线`,
      }
    }
    if (trading.status === 'normal_no_trade') {
      return {
        cls: 'badge-blue',
        title: isEn ? '2 NODES ONLINE · BALANCED' : '双节点在线 · 暂无需撮合',
        sub: isEn ? 'Both nodes synced; awaiting Seller + Buyer pair' : '双节点遥测同步，等待卖方/买方互补角色',
      }
    }
    const missing = (trading.missing_peers || []).join(', ')
    return {
      cls: 'badge-muted',
      title: isEn ? 'WAITING FOR PEER' : '等待对端节点上线',
      sub: missing
        ? (isEn ? `Awaiting live telemetry from ${missing}` : `等待 ${missing} 上报实时遥测后触发撮合`)
        : (isEn ? 'Connecting to Cloud EMS…' : '正在连接云端 EMS…'),
    }
  })()

  const bConn = connectionBadge(nodeB.connection, isEn)
  const rConn = connectionBadge(nodeR.connection, isEn)
  const bRole = roleBadge(nodeB.telemetry?.role, isEn)
  const rRole = roleBadge(nodeR.telemetry?.role, isEn)

  const bVbus = nodeB.telemetry?.vbus_v ?? nodeB.hardware?.battery_v ?? null
  const bVsol = nodeB.telemetry?.vsolar_v ?? nodeB.hardware?.solar_v ?? null
  const rSoc = nodeR.telemetry?.soc_pct ?? null
  const bSoc = nodeB.telemetry?.soc_pct ?? null

  return (
    <section className="card-panel topology-section" id="topology">
      <div className="panel-head">
        <div>
          <span className="kicker">{isEn ? 'SECTION 1 · LIVE 2-NODE MICROGRID ARCHITECTURE' : '一、双节点直流微电网实时拓扑与 P2P 交易撮合'}</span>
          <h2>{isEn ? 'Two-Node Hardware-in-the-Loop (HIL) Microgrid Topology' : '双节点半实物（HIL）微电网架构与实时撮合状态'}</h2>
        </div>
        <div className="head-pills">
          <span className={`pill ${statusMeta.cls}`}>{statusMeta.title}</span>
        </div>
      </div>

      <p className="lead-note">
        {isEn
          ? 'Focused 2-node live deployment: Node 2 (esp32-002) bridges physical MPPT-1210-HUS Board B telemetry, while Node 1 (esp32-001) runs a physical ESP32 HIL peer gateway. Data provenance is explicitly labeled on every card.'
          : '当前云端 EMS 已切换为 2 节点实时撮合模式：节点 2（esp32-002）对接 MPPT-1210-HUS Board B 物理功率主板，节点 1（esp32-001）为独立物理 ESP32 半实物（HIL）对端网关；实板测量与 HIL 仿真均严格区分标注。'}
      </p>

      <div className="topo-grid">
        {/* LEFT: Node 2 (Board B Real Hardware) */}
        <article className={`topo-node ${nodeB.connection !== 'offline' ? 'is-online' : ''}`}>
          <div className="topo-node-top">
            <div>
              <div className="node-code">esp32-002 · NODE 2</div>
              <h3>{isEn ? 'Board B Power Stage' : 'Board B 同步 Buck 主板'}</h3>
            </div>
            <span className={`pill ${bConn.cls}`}>{bConn.text}</span>
          </div>
          <div className="node-sub-row">
            <span className="tag-hw">{isEn ? 'MPPT-1210-HUS · STM32L072' : 'MPPT-1210-HUS 实物板'}</span>
            <span className={`role-chip ${bRole.cls}`}>{bRole.text}</span>
          </div>
          {bSoc !== null && (
            <div className="soc-bar-wrap">
              <div className="soc-bar-head"><span>SOC</span><strong>{fmt(bSoc, '%', 1)}</strong></div>
              <div className="soc-track"><div className="soc-fill fill-blue" style={{ width: `${Math.min(100, Math.max(0, bSoc))}%` }} /></div>
            </div>
          )}
          <div className="metric-grid-2">
            <div className="metric-cell"><span>{isEn ? 'PV Input (V_SOLAR)' : '光伏输入 V_SOLAR'}</span><strong>{fmt(bVsol, 'V', 2)}</strong></div>
            <div className="metric-cell"><span>{isEn ? 'DC Bus (V_BAT)' : '母线/电池 V_BAT'}</span><strong>{fmt(bVbus, 'V', 2)}</strong></div>
            <div className="metric-cell"><span>{isEn ? 'Generation (P_gen)' : '发电功率 P_gen'}</span><strong>{fmt(nodeB.telemetry?.pgen_w, 'W', 2)}</strong></div>
            <div className="metric-cell"><span>{isEn ? 'Power Stage / Fault' : '功率级 / 故障码'}</span><strong>
              {nodeB.power_armed === true ? (isEn ? 'ARMED' : '运行中') : nodeB.power_armed === false ? (isEn ? 'LOCKED' : '待机锁') : '—'}
              {typeof nodeB.fault_mask === 'number' ? ` · 0x${nodeB.fault_mask.toString(16)}` : ''}
            </strong></div>
          </div>
          <div className="node-meta-foot">
            <span>{isEn ? 'Age' : '更新间隔'}: {nodeB.age_seconds !== null && nodeB.age_seconds !== undefined ? `${nodeB.age_seconds}s` : '—'}</span>
            <span>UART: {nodeB.uart_fresh ? (isEn ? 'Fresh' : '新鲜') : (isEn ? 'Idle' : '待接入')}</span>
          </div>
        </article>

        {/* CENTER: Animated SVG Energy Flow & Cloud EMS Pricing Engine */}
        <div className="topo-center">
          <svg className="flow-svg" viewBox="0 0 260 88" aria-label="Microgrid Energy Flow">
            <line x1="12" y1="44" x2="248" y2="44" className="bus-rail-bg" />
            <line
              x1="12" y1="44" x2="248" y2="44"
              className={`bus-rail-flow ${flowLeftToRight ? 'flow-ltr' : flowRightToLeft ? 'flow-rtl' : busSuspended ? 'flow-err' : 'flow-idle'}`}
            />
            <circle cx="16" cy="44" r="5" className={nodeB.connection !== 'offline' ? 'dot-active' : 'dot-idle'} />
            <circle cx="244" cy="44" r="5" className={nodeR.connection !== 'offline' ? 'dot-active' : 'dot-idle'} />
            <rect x="78" y="14" width="104" height="60" rx="8" className={`bus-core-box ${busSuspended ? 'bus-core-err' : activeTrade ? 'bus-core-live' : ''}`} />
            <text x="130" y="37" textAnchor="middle" className="svg-bus-title">12 V DC BUS</text>
            <text x="130" y="55" textAnchor="middle" className="svg-bus-sub">
              {activeTrade ? `${fmt(activeTrade.power_w, 'W', 1)} ${flowLeftToRight ? '→' : '←'}` : (isEn ? 'CLOUD EMS' : '云端 EMS')}
            </text>
          </svg>

          <div className="ems-summary-box">
            <div className="ems-status-line">{statusMeta.sub}</div>
            <div className="ems-kv-grid">
              <div>
                <span>{isEn ? 'Clearing Price' : '实时撮合电价'}</span>
                <strong>{fmt(trading.price_token_per_wh, 'tok/Wh', 3)}</strong>
              </div>
              <div>
                <span>{isEn ? 'Bus Protection' : '母线保护状态'}</span>
                <strong className={busSuspended ? 'text-danger' : 'text-good'}>{trading.bus_status || 'Pending'}</strong>
              </div>
              <div>
                <span>{isEn ? 'Supply / Demand' : '供给 / 需求'}</span>
                <strong>{fmt(trading.supply_w, 'W', 1)} / {fmt(trading.demand_w, 'W', 1)}</strong>
              </div>
              <div>
                <span>{isEn ? 'Min Bus Voltage' : '最低母线电压'}</span>
                <strong>{fmt(trading.vbus_min_v, 'V', 2)}</strong>
              </div>
            </div>
          </div>
        </div>

        {/* RIGHT: Node 1 (esp32-001 Remote HIL Node) */}
        <article className={`topo-node ${nodeR.connection !== 'offline' ? 'is-online' : ''}`}>
          <div className="topo-node-top">
            <div>
              <div className="node-code">esp32-001 · NODE 1</div>
              <h3>{isEn ? 'Remote HIL Peer Node' : '远程 HIL 对端网关'}</h3>
            </div>
            <span className={`pill ${rConn.cls}`}>{rConn.text}</span>
          </div>
          <div className="node-sub-row">
            <span className="tag-hil">{isEn ? 'Physical ESP32 · HIL Profile' : '物理 ESP32 · HIL 仿真负载'}</span>
            <span className={`role-chip ${rRole.cls}`}>{rRole.text}</span>
          </div>
          <div className="soc-bar-wrap">
            <div className="soc-bar-head"><span>SOC</span><strong>{fmt(rSoc, '%', 1)}</strong></div>
            <div className="soc-track">
              <div
                className={`soc-fill ${rSoc !== null && rSoc < 30 ? 'fill-amber' : 'fill-emerald'}`}
                style={{ width: `${rSoc !== null ? Math.min(100, Math.max(0, rSoc)) : 0}%` }}
              />
            </div>
          </div>
          <div className="metric-grid-2">
            <div className="metric-cell"><span>{isEn ? 'Bus Voltage (V_BUS)' : '母线电压 V_BUS'}</span><strong>{fmt(nodeR.telemetry?.vbus_v, 'V', 2)}</strong></div>
            <div className="metric-cell"><span>{isEn ? 'Net Surplus' : '净盈余功率'}</span><strong>{fmt(nodeR.telemetry?.net_surplus_w, 'W', 2)}</strong></div>
            <div className="metric-cell"><span>{isEn ? 'Generation (P_gen)' : '发电功率 P_gen'}</span><strong>{fmt(nodeR.telemetry?.pgen_w, 'W', 2)}</strong></div>
            <div className="metric-cell"><span>{isEn ? 'Load Demand (P_load)' : '负载需求 P_load'}</span><strong>{fmt(nodeR.telemetry?.pload_w, 'W', 2)}</strong></div>
          </div>
          <div className="node-meta-foot">
            <span>{isEn ? 'Age' : '更新间隔'}: {nodeR.age_seconds !== null && nodeR.age_seconds !== undefined ? `${nodeR.age_seconds}s` : '—'}</span>
            <span>{isEn ? 'Seq' : '帧序号'}: {nodeR.telemetry?.sequence ?? '—'}</span>
          </div>
        </article>
      </div>

      {/* Reserved 3rd Node Disclosure */}
      {reserved.length > 0 && (
        <div className="reserved-strip">
          <button type="button" className="reserved-toggle" onClick={() => setShowReserved(v => !v)}>
            <span>
              {isEn
                ? `Reserved Expansion (${reserved.map(r => r.device_id).join(', ')}) · Inactive in 2-Node Mode`
                : `预留扩展节点（${reserved.map(r => r.device_id).join(', ')}）· 当前 2 节点模式暂未启用`}
            </span>
            <span>{showReserved ? '▲' : '▼'}</span>
          </button>
          {showReserved && (
            <div className="reserved-body">
              {reserved.map(r => (
                <div key={r.device_id} className="reserved-row">
                  <strong>{r.device_id}</strong>
                  <span>{isEn ? 'Status: Reserved for 3-node scaling after Board A U2/U6 population.' : '状态：已预留 ACL 与主题订阅，待 Board A 补焊 U2/U6 后支持 3 节点扩展。'}</span>
                  <span className="pill badge-muted">{r.connection}</span>
                </div>
              ))}
            </div>
          )}
        </div>
      )}
    </section>
  )
}
