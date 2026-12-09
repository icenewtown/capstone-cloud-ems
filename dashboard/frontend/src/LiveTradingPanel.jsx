import React, { useMemo } from 'react'
import Chart from './Chart.jsx'

function shortTime(iso) {
  if (!iso) return ''
  const d = new Date(iso)
  if (Number.isNaN(d.getTime())) return ''
  return d.toLocaleTimeString('en-GB', { hour12: false })
}

export default function LiveTradingPanel({ overview, language }) {
  const isEn = language === 'en'
  const nodes = overview?.active_nodes || []
  const nodeB = nodes.find(n => n.device_id === 'esp32-002')
  const nodeR = nodes.find(n => n.device_id === 'esp32-001')

  const sB = nodeB?.series || []
  const sR = nodeR?.series || []
  const hasPowerData = sB.some(p => p.pgen_w !== null || p.pload_w !== null) || sR.some(p => p.pgen_w !== null || p.pload_w !== null)
  const hasVoltData = sB.length > 0 || sR.length > 0

  const powerOption = useMemo(() => {
    const base = sB.length >= sR.length ? sB : sR
    const labels = base.map(p => shortTime(p.t))
    return {
      animation: false,
      backgroundColor: '#ffffff',
      tooltip: { trigger: 'axis', backgroundColor: '#ffffff', borderColor: '#cbd5e1', textStyle: { color: '#0f172a', fontSize: 12 } },
      legend: { top: 6, textStyle: { color: '#334155', fontSize: 12 } },
      grid: { left: 54, right: 24, top: 44, bottom: 36 },
      xAxis: {
        type: 'category',
        data: labels,
        axisLine: { lineStyle: { color: '#cbd5e1' } },
        axisLabel: { color: '#64748b', fontSize: 11 },
      },
      yAxis: {
        type: 'value',
        name: isEn ? 'Power (W)' : '功率 (W)',
        nameTextStyle: { color: '#475569', fontSize: 12, padding: [0, 0, 0, 8] },
        splitLine: { lineStyle: { color: '#e2e8f0', type: 'dashed' } },
        axisLabel: { color: '#475569', fontSize: 11 },
      },
      series: [
        {
          name: isEn ? 'Node 2 P_gen (Board B Hardware)' : '节点 2 发电 P_gen (Board B 实板)',
          type: 'line', showSymbol: false, smooth: false, connectNulls: true,
          lineStyle: { width: 2.6, color: '#1d4ed8' },
          itemStyle: { color: '#1d4ed8' },
          areaStyle: {
            color: {
              type: 'linear', x: 0, y: 0, x2: 0, y2: 1,
              colorStops: [
                { offset: 0, color: 'rgba(29, 78, 216, 0.16)' },
                { offset: 1, color: 'rgba(29, 78, 216, 0.01)' },
              ],
            },
          },
          data: sB.map(p => p.pgen_w),
        },
        {
          name: isEn ? 'Node 1 P_load (HIL Buyer)' : '节点 1 负载 P_load (HIL 买家)',
          type: 'line', showSymbol: false, smooth: false, connectNulls: true,
          lineStyle: { width: 2.2, color: '#b45309', type: 'dashed' },
          itemStyle: { color: '#b45309' },
          data: sR.map(p => p.pload_w),
        },
        {
          name: isEn ? 'Node 1 P_gen (HIL)' : '节点 1 发电 P_gen (HIL)',
          type: 'line', showSymbol: false, smooth: false, connectNulls: true,
          lineStyle: { width: 2.0, color: '#047857' },
          itemStyle: { color: '#047857' },
          data: sR.map(p => p.pgen_w),
        },
      ],
    }
  }, [sB, sR, isEn])

  const voltOption = useMemo(() => {
    const base = sB.length >= sR.length ? sB : sR
    const labels = base.map(p => shortTime(p.t))
    return {
      animation: false,
      backgroundColor: '#ffffff',
      tooltip: { trigger: 'axis', backgroundColor: '#ffffff', borderColor: '#cbd5e1', textStyle: { color: '#0f172a', fontSize: 12 } },
      legend: { top: 6, textStyle: { color: '#334155', fontSize: 12 } },
      grid: { left: 54, right: 28, top: 44, bottom: 36 },
      xAxis: {
        type: 'category',
        data: labels,
        axisLine: { lineStyle: { color: '#cbd5e1' } },
        axisLabel: { color: '#64748b', fontSize: 11 },
      },
      yAxis: {
        type: 'value',
        name: isEn ? 'Voltage (V)' : '电压 (V)',
        min: 8,
        nameTextStyle: { color: '#475569', fontSize: 12, padding: [0, 0, 0, 8] },
        splitLine: { lineStyle: { color: '#e2e8f0', type: 'dashed' } },
        axisLabel: { color: '#475569', fontSize: 11 },
      },
      series: [
        {
          name: isEn ? 'Node 2 V_BAT (Board B)' : '节点 2 母线 V_BAT (Board B)',
          type: 'line', showSymbol: false, connectNulls: true,
          lineStyle: { width: 2.6, color: '#1d4ed8' },
          itemStyle: { color: '#1d4ed8' },
          data: sB.map(p => p.vbus_v),
          markLine: {
            symbol: 'none',
            silent: true,
            label: { fontSize: 11, position: 'insideEndTop' },
            data: [
              { yAxis: 12.25, name: 'Soft Backoff', lineStyle: { color: '#b45309', type: 'dashed', width: 1.5 }, label: { formatter: '12.25 V Soft Backoff', color: '#b45309' } },
              { yAxis: 12.80, name: 'Hard OV', lineStyle: { color: '#b91c1c', type: 'dotted', width: 1.8 }, label: { formatter: '12.80 V Hard OV Latch', color: '#b91c1c' } },
            ],
          },
        },
        {
          name: isEn ? 'Node 1 V_BUS (HIL)' : '节点 1 母线 V_BUS (HIL)',
          type: 'line', showSymbol: false, connectNulls: true,
          lineStyle: { width: 2.2, color: '#047857' },
          itemStyle: { color: '#047857' },
          data: sR.map(p => p.vbus_v),
        },
        {
          name: isEn ? 'Node 2 V_SOLAR (PV Input)' : '节点 2 光伏输入 V_SOLAR',
          type: 'line', showSymbol: false, connectNulls: true,
          lineStyle: { width: 2.2, color: '#7c3aed', type: 'dashed' },
          itemStyle: { color: '#7c3aed' },
          data: sB.map(p => p.vsolar_v),
        },
      ],
    }
  }, [sB, sR, isEn])

  return (
    <section className="card-panel" id="live-nodes">
      <div className="panel-head">
        <div>
          <span className="kicker">{isEn ? 'SECTION 2 · REAL-TIME TELEMETRY & SUPERVISORY ACK' : '二、双节点实时遥测曲线与指令校验回执'}</span>
          <h2>{isEn ? 'Live Power, DC Bus Voltage & Protection Envelope' : '实时功率、直流母线电压与保护边界监控'}</h2>
        </div>
        <span className="pill badge-blue">{isEn ? 'Auto-Refresh · 2 s · Stacked Full-Width' : '自动刷新 · 2 秒 · 上下双大图'}</span>
      </div>

      <div className="chart-stack">
        <div className="chart-box">
          <div className="chart-title">
            <h3>{isEn ? '1) Active Node Power Trajectory (Rolling 3-Min Buffer)' : '1) 双节点实时功率走势（滚动 180 帧全宽视图）'}</h3>
            <span>{isEn ? 'Board B Real P_gen vs HIL Node 1 P_load' : 'Board B 实板发电 vs HIL 节点 1 负载'}</span>
          </div>
          {hasPowerData
            ? <Chart option={powerOption} height={345} label="Live Node Power Chart" />
            : <div className="empty-box">{isEn ? 'Waiting for live MQTT telemetry frames from esp32-001 / esp32-002…' : '等待 esp32-001 / esp32-002 上报实时 MQTT 遥测帧…'}</div>}
        </div>

        <div className="chart-box">
          <div className="chart-title">
            <h3>{isEn ? '2) DC Bus & PV Input Voltage vs Protection Thresholds' : '2) 直流母线 / 光伏电压与安全保护边界（全宽视图）'}</h3>
            <span>{isEn ? 'Soft Backoff 12.25 V · Hard OV Latch 12.80 V' : '软退避 12.25 V · 硬过压锁存 12.80 V'}</span>
          </div>
          {hasVoltData
            ? <Chart option={voltOption} height={345} label="Live Bus Voltage Chart" />
            : <div className="empty-box">{isEn ? 'No live voltage samples buffered yet.' : '暂无实时电压采样缓存，节点上线后自动绘制。'}</div>}
        </div>
      </div>

      <div className="ack-panel">
        <h3>{isEn ? 'Latest MQTT Supervisory Command & Safety ACK Audit' : '最新 MQTT 调度指令与本地安全校验回执（ACK）'}</h3>
        <div className="table-wrap">
          <table className="ieee-table">
            <thead>
              <tr>
                <th>{isEn ? 'Node' : '节点'}</th>
                <th>{isEn ? 'Command ID' : '指令 ID'}</th>
                <th>{isEn ? 'Action / Target' : '动作 / 目标功率'}</th>
                <th>{isEn ? 'Validation Result' : '校验结果'}</th>
                <th>{isEn ? 'Reason / Mode' : '原因 / 模式'}</th>
                <th>{isEn ? 'Age' : '距今'}</th>
              </tr>
            </thead>
            <tbody>
              {nodes.map(n => {
                const a = n.last_ack
                return (
                  <tr key={n.device_id}>
                    <td><strong>{n.device_id}</strong></td>
                    <td className="mono">{a?.command_id || '—'}</td>
                    <td>{a?.action ? `${a.action}${typeof a.target_power_w === 'number' ? ` · ${a.target_power_w.toFixed(1)} W` : ''}` : '—'}</td>
                    <td>
                      {a?.result
                        ? <span className={`pill ${a.result === 'accepted' || a.result === 'applied' ? 'badge-good' : 'badge-amber'}`}>{a.result}</span>
                        : '—'}
                    </td>
                    <td>{a ? `${a.reason || 'ok'} (${a.execution_mode || 'n/a'})` : (isEn ? 'No command received' : '暂无指令记录')}</td>
                    <td className="num">{a?.age_seconds !== null && a?.age_seconds !== undefined ? `${a.age_seconds}s` : '—'}</td>
                  </tr>
                )
              })}
            </tbody>
          </table>
        </div>
      </div>
    </section>
  )
}
