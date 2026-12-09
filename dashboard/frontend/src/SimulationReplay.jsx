import React, { useEffect, useMemo, useState } from 'react'
import Chart from './Chart.jsx'

export default function SimulationReplay({ language }) {
  const isEn = language === 'en'
  const [sim, setSim] = useState(null)

  useEffect(() => {
    let active = true
    fetch('/api/public/simulation', { cache: 'no-store' })
      .then(r => (r.ok ? r.json() : null))
      .then(data => { if (active && data?.available) setSim(data) })
      .catch(() => {})
    return () => { active = false }
  }, [])

  const points = sim?.points || []

  const socOption = useMemo(() => ({
    animation: false,
    backgroundColor: '#ffffff',
    tooltip: { trigger: 'axis', backgroundColor: '#ffffff', borderColor: '#cbd5e1', textStyle: { color: '#0f172a', fontSize: 12 } },
    legend: { top: 4, textStyle: { color: '#334155', fontSize: 11 } },
    grid: { left: 48, right: 20, top: 38, bottom: 32 },
    xAxis: {
      type: 'category',
      data: points.map(p => `${p.time_h.toFixed(1)}h`),
      axisLine: { lineStyle: { color: '#cbd5e1' } },
      axisLabel: { color: '#64748b', fontSize: 11, interval: 47 },
    },
    yAxis: {
      type: 'value', name: '%', min: 0, max: 100,
      nameTextStyle: { color: '#64748b', fontSize: 11 },
      splitLine: { lineStyle: { color: '#e2e8f0', type: 'dashed' } },
      axisLabel: { color: '#475569', fontSize: 11 },
    },
    series: [
      {
        name: 'Node 1 SOC', type: 'line', showSymbol: false,
        lineStyle: { width: 2, color: '#1d4ed8' }, itemStyle: { color: '#1d4ed8' },
        data: points.map(p => Number(p.soc_node_1?.toFixed(2))),
        markLine: {
          symbol: 'none', silent: true,
          label: { fontSize: 10, position: 'insideEndTop' },
          data: [
            { yAxis: 70, lineStyle: { color: '#047857', type: 'dashed' }, label: { formatter: 'Seller > 70%', color: '#047857' } },
            { yAxis: 30, lineStyle: { color: '#b45309', type: 'dashed' }, label: { formatter: 'Buyer < 30%', color: '#b45309' } },
          ],
        },
      },
      {
        name: 'Node 2 SOC', type: 'line', showSymbol: false,
        lineStyle: { width: 2, color: '#047857' }, itemStyle: { color: '#047857' },
        data: points.map(p => Number(p.soc_node_2?.toFixed(2))),
      },
      {
        name: 'Node 3 SOC', type: 'line', showSymbol: false,
        lineStyle: { width: 1.6, color: '#94a3b8', type: 'dashed' }, itemStyle: { color: '#94a3b8' },
        data: points.map(p => Number(p.soc_node_3?.toFixed(2))),
      },
    ],
  }), [points])

  const priceOption = useMemo(() => ({
    animation: false,
    backgroundColor: '#ffffff',
    tooltip: { trigger: 'axis', backgroundColor: '#ffffff', borderColor: '#cbd5e1', textStyle: { color: '#0f172a', fontSize: 12 } },
    legend: { top: 4, textStyle: { color: '#334155', fontSize: 11 } },
    grid: { left: 54, right: 54, top: 38, bottom: 32 },
    xAxis: {
      type: 'category',
      data: points.map(p => `${p.time_h.toFixed(1)}h`),
      axisLine: { lineStyle: { color: '#cbd5e1' } },
      axisLabel: { color: '#64748b', fontSize: 11, interval: 47 },
    },
    yAxis: [
      {
        type: 'value', name: 'tok/Wh',
        nameTextStyle: { color: '#1d4ed8', fontSize: 11 },
        splitLine: { lineStyle: { color: '#e2e8f0', type: 'dashed' } },
        axisLabel: { color: '#475569', fontSize: 11 },
      },
      {
        type: 'value', name: 'Wh',
        nameTextStyle: { color: '#047857', fontSize: 11 },
        splitLine: { show: false },
        axisLabel: { color: '#047857', fontSize: 11 },
      },
    ],
    series: [
      {
        name: isEn ? 'Traded Energy (Wh / 5 min)' : '撮合电量 (Wh / 5 分钟)',
        type: 'bar', yAxisIndex: 1,
        itemStyle: { color: '#a7f3d0' },
        data: points.map(p => Number(p.traded_energy_Wh?.toFixed(3))),
      },
      {
        name: isEn ? 'Clearing Price (token/Wh)' : '动态出清电价 (token/Wh)',
        type: 'line', showSymbol: false,
        lineStyle: { width: 2, color: '#1d4ed8' }, itemStyle: { color: '#1d4ed8' },
        data: points.map(p => Number(p.price_token_per_Wh?.toFixed(4))),
      },
    ],
  }), [points, isEn])

  return (
    <section className="card-panel" id="sim-24h">
      <div className="panel-head">
        <div>
          <span className="kicker">{isEn ? 'SECTION 5 · 24-HOUR EMS TRADING MODEL BASELINE' : '五、24 小时云端 EMS 与 P2P 动态定价模型基线'}</span>
          <h2>{isEn ? 'Algorithm Verification: 24-Hour SOC & Clearing Price Replay' : '算法基线：24 小时节点 SOC 与动态出清电价回放'}</h2>
        </div>
        <span className="pill badge-muted">{isEn ? 'Synthetic Model Replay' : '离线仿真基线'}</span>
      </div>
      <p className="lead-note">
        {isEn
          ? '5-minute aggregated replay of the validated rule-based EMS algorithm (cloud_ems_python/ems_24h_log.csv), presented separately from live hardware/HIL measurements.'
          : '基于已验证的规则型 EMS 撮合算法（ems_24h_log.csv，5 分钟聚合）回放，与上方实时硬件/HIL 数据严格分离呈现。'}
      </p>

      {points.length > 0 ? (
        <div className="chart-2col">
          <div className="chart-box">
            <div className="chart-title">
              <h3>{isEn ? '24h Battery SOC & Seller/Buyer Thresholds' : '24 小时电池 SOC 与卖方/买方阈值'}</h3>
              <span>70% / 30%</span>
            </div>
            <Chart option={socOption} height={250} label="24h SOC Simulation" />
          </div>
          <div className="chart-box">
            <div className="chart-title">
              <h3>{isEn ? '24h Dynamic Price & Matched P2P Volume' : '24 小时动态电价与 P2P 撮合电量'}</h3>
              <span>token/Wh · Wh</span>
            </div>
            <Chart option={priceOption} height={250} label="24h Clearing Price Simulation" />
          </div>
        </div>
      ) : (
        <div className="empty-box">{isEn ? '24h simulation dataset unavailable.' : '24 小时仿真数据暂不可用。'}</div>
      )}
    </section>
  )
}
