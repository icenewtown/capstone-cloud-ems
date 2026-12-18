import React, { useEffect, useState } from 'react'

const number = (value, unit, digits = 2) => typeof value === 'number' ? `${value.toFixed(digits)} ${unit}` : '—'

export default function LiveDiagnostics({ t, language }) {
  const [data, setData] = useState(null)
  const [available, setAvailable] = useState(false)
  useEffect(() => {
    let active = true
    let inFlight = false
    const controller = new AbortController()
    async function refresh() {
      if (inFlight) return
      inFlight = true
      try {
        const response = await fetch('/api/public/diagnostics', { signal: controller.signal, cache: 'no-store' })
        if (!response.ok) throw new Error('unavailable')
        const body = await response.json()
        if (active) { setData(body); setAvailable(true) }
      } catch { if (active) setAvailable(false) }
      finally { inFlight = false }
    }
    refresh()
    const timer = setInterval(refresh, 5000)
    return () => { active = false; controller.abort(); clearInterval(timer) }
  }, [])
  const connected = available && data?.broker_connected === true
  const nodes = data?.nodes || []
  const stamp = value => value ? new Date(value).toLocaleString(language === 'en' ? 'en-US' : 'zh-CN', { hour12: false }) : '—'
  return <section className="panel" id="live">
    <div className="section-heading"><div><span className="eyebrow">MQTT · {t('diagReadOnly')}</span><h2>{t('diagTitle')}</h2></div><span className={`badge ${connected ? 'good' : 'warn'}`}>{t(connected ? 'diagBrokerOnline' : 'diagBrokerOffline')}</span></div>
    <p className="intro">{t('diagIntro')}</p>
    <div className="node-grid">{nodes.map(node => {
      const live = connected && node.connection === 'online'
      const values = live && node.measurement_fresh ? node.measurement : null
      return <article className={`node-card ${values && node.fault_mask === 0 ? 'node-live' : ''}`} key={node.device_id}>
        <div className="node-top"><strong>{node.device_id}</strong><span className={`badge ${live ? 'good' : 'muted'}`}>{t(available ? `diag_${node.connection}` : 'diagUnavailable')}</span></div>
        <p className="footnote">STM32 UART · {t(live && node.uart_fresh ? 'diagLinkFresh' : 'diagLinkMissing')}</p>
        <div className="node-metrics diagnostic-metrics">
          <div><span>{t('diagSolar')}</span><strong>{number(values?.solar_v, 'V')}</strong></div>
          <div><span>{t('batteryVoltage')}</span><strong>{number(values?.battery_v, 'V')}</strong></div>
          <div><span>{t('diagInductor')}</span><strong>{number(values?.inductor_a, 'A', 3)}</strong></div>
          <div><span>{t('diagLoad')}</span><strong>{number(values?.load_a, 'A', 3)}</strong></div>
          <div><span>{t('diagTemperature')}</span><strong>{number(values?.battery_temp_c, '°C', 1)}</strong></div>
          <div><span>{t('fault')}</span><strong>{live && node.uart_fresh && typeof node.fault_mask === 'number' ? `0x${node.fault_mask.toString(16)}` : '—'}</strong></div>
        </div>
        <p className="footnote">{t('diagPowerStage')} · {live && node.uart_fresh && typeof node.power_armed === 'boolean' ? t(node.power_armed ? 'diagArmed' : 'diagLocked') : '—'}</p>
        <div className="node-footer">{t('diagLastMessage')} {stamp(node.last_message_time_utc)}<br />{t('diagSequence')} {node.sequence ?? '—'}</div>
      </article>
    })}</div>
    {!nodes.length && <div className="empty-chart">{t(available ? 'diagWaiting' : 'diagUnavailable')}</div>}
    <p className="footnote">{t('diagLimits')}</p>
  </section>
}
