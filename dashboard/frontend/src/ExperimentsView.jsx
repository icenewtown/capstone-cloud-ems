import React, { useEffect, useMemo, useState } from 'react'
import Chart from './Chart.jsx'

function options(rows, t, error = false) {
  return {
    color: ['#29c9ff', '#8c77ff'],
    tooltip: { trigger: 'axis', valueFormatter: v => `${Number(v).toFixed(error ? 3 : 4)} ${error ? '%' : 'V'}` },
    legend: { textStyle: { color: '#9ebcda' }, top: 0 },
    grid: { left: 58, right: 24, top: 46, bottom: 42 },
    xAxis: { type: 'category', data: rows.map(r => `${r.setpoint_v} V`), axisLabel: { color: '#8eafcf' } },
    yAxis: { type: 'value', name: error ? '%' : 'V', min: error ? -1.6 : null, max: error ? 1.6 : null,
      axisLabel: { color: '#8eafcf' }, nameTextStyle: { color: '#8eafcf' }, splitLine: { lineStyle: { color: '#183e63' } } },
    series: error ? [{ name: t('relativeError'), type: 'bar', barMaxWidth: 35, data: rows.map(r => r.error_percent),
      markLine: { symbol: 'none', lineStyle: { color: '#e9ad6d', type: 'dashed' }, label: { color: '#e9ad6d' }, data: [{ yAxis: 1.5 }, { yAxis: -1.5 }] } }]
      : [{ name: t('meterReading'), type: 'line', symbolSize: 8, data: rows.map(r => r.meter_v) },
         { name: t('mqttMean'), type: 'line', symbolSize: 8, data: rows.map(r => r.mqtt_mean_v) }]
  }
}

function downloadCsv(rows) {
  const columns = ['setpoint_v', 'meter_v', 'mqtt_mean_v', 'error_mv', 'error_percent', 'unique_frames', 'pass']
  const csv = [columns.join(','), ...rows.map(row => columns.map(key => row[key]).join(','))].join('\r\n')
  const url = URL.createObjectURL(new Blob([csv], { type: 'text/csv;charset=utf-8' }))
  const link = document.createElement('a')
  link.href = url; link.download = 'solar-voltage-comparison-2026-11-27.csv'; link.click()
  setTimeout(() => URL.revokeObjectURL(url), 1000)
}

export default function ExperimentsView({ t }) {
  const [report, setReport] = useState(null)
  useEffect(() => {
    const controller = new AbortController()
    fetch('/api/public/experiments', { signal: controller.signal }).then(r => {
      if (!r.ok) throw new Error('unavailable')
      return r.json()
    }).then(setReport).catch(e => { if (e.name !== 'AbortError') setReport({ available: false }) })
    return () => controller.abort()
  }, [])
  const rows = report?.comparison?.rows || []
  const voltageChart = useMemo(() => options(rows, t), [rows, t])
  const errorChart = useMemo(() => options(rows, t, true), [rows, t])
  if (!report?.available) return <section className="panel empty-chart" role="status">{t(report ? 'noExperiments' : 'loadingExperiments')}</section>
  const result = report.comparison
  return <div className="experiments">
    <section className="panel">
      <div className="section-heading"><div><span className="eyebrow">{report.report_date} · {report.device_id}</span><h2>{t('experimentTitle')}</h2></div><span className="badge muted">{t('archivedMeasurements')}</span></div>
      <p className="intro">{t('experimentIntro')}</p>
      <div className="experiment-badges"><span className={`badge ${result.all_observed_points_pass ? 'good' : 'warn'}`}>{t(result.all_observed_points_pass ? 'solarComparisonPassed' : 'failed')}</span><span className="badge warn">{t('stage1Pending')}</span></div>
    </section>
    <section className="summary-grid">
      <div className="summary-card"><span>{t('maximumError')}</span><strong>{result.max_absolute_error_mv.toFixed(2)} <small>mV</small></strong><em>{t('acceptanceLimit')}</em></div>
      <div className="summary-card"><span>{t('maximumRelativeError')}</span><strong>{result.max_absolute_error_percent.toFixed(3)} <small>%</small></strong><em>{t('acceptanceLimit')}</em></div>
      <div className="summary-card"><span>{t('independentFrames')}</span><strong>{rows.reduce((n, r) => n + r.unique_frames, 0)}</strong><em>{t('frameCountNote')}</em></div>
    </section>
    <div className="experiment-chart-grid">
      <section className="panel"><h2>{t('voltageComparison')}</h2><Chart option={voltageChart} height={310} label={t('voltageComparison')} /><p className="footnote">{t('sourceSetpoint')} / V</p></section>
      <section className="panel"><h2>{t('errorComparison')}</h2><Chart option={errorChart} height={310} label={t('errorComparison')} /><p className="footnote">{t('acceptanceLimit')}</p></section>
    </div>
    <section className="panel"><h2>{t('voltageComparison')}</h2><div className="experiment-table-scroll"><table className="experiment-table"><thead><tr>{['sourceSetpoint', 'meterReading', 'mqttMean', 'voltageError', 'relativeError', 'frames', 'result'].map(k => <th key={k} scope="col">{t(k)}</th>)}</tr></thead><tbody>{rows.map(r => <tr key={r.setpoint_v}><th scope="row">{r.setpoint_v.toFixed(1)} V</th><td>{r.meter_v.toFixed(2)} V</td><td>{r.mqtt_mean_v.toFixed(5)} V</td><td>+{r.error_mv.toFixed(2)} mV</td><td>+{r.error_percent.toFixed(3)}%</td><td>{r.unique_frames}</td><td><span className={`badge ${r.pass ? 'good' : 'warn'}`}>{t(r.pass ? 'passed' : 'failed')}</span></td></tr>)}</tbody></table></div></section>
    <div className="experiment-chart-grid"><section className="panel"><h2>{t('measurementSetup')}</h2><p>{t('measurementSetupText')}</p><h3>{t('experimentStatus')}</h3><p>{t('experimentStatusText')}</p><h3>{t('uartVerification')}</h3><p>{t('uartVerificationText')}</p></section><section className="panel"><h2>{t('pendingTitle')}</h2><ul className="experiment-list">{report.pending_checks.map(k => <li key={k}>{t(k)}</li>)}</ul></section></div>
    <section className="panel"><h2>{t('limitsTitle')}</h2><ul className="experiment-list">{report.limitations.map(k => <li key={k}>{t(k)}</li>)}</ul></section>
    <section className="panel"><details><summary>{t('functionalSweep')}</summary><p className="footnote">{t('functionalNote')}</p><div className="experiment-table-scroll"><table className="experiment-table"><thead><tr>{['sourceSetpoint', 'supplyReadback', 'sourceCurrent', 'mqttMean', 'frames'].map(k => <th scope="col" key={k}>{t(k)}</th>)}</tr></thead><tbody>{report.functional_sweep.rows.map(r => <tr key={r.source_setpoint_v}><th scope="row">{r.source_setpoint_v.toFixed(1)} V</th><td>{r.source_readback_mean_v.toFixed(4)} V</td><td>{r.source_readback_mean_ma.toFixed(4)} mA</td><td>{r.board_solar_mean_v.toFixed(4)} V</td><td>{r.unique_mqtt_measurements}</td></tr>)}</tbody></table></div></details></section>
    <section className="panel"><h2>{t('experimentEvidence')}</h2><p>{t('archiveNote')}</p><div className="experiment-downloads"><a href="/api/public/experiments" download="stage1-results-2026-11-27.json">{t('downloadResults')}</a><button onClick={() => downloadCsv(rows)}>{t('downloadCsv')}</button></div><details><summary>{t('sourceHashes')}</summary><ul className="experiment-sources">{report.evidence.map(e => <li key={e.path}><span>{e.path}</span><code>{e.sha256}</code></li>)}</ul></details></section>
  </div>
}
