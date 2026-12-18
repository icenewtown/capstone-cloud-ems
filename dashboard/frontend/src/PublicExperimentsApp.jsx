import React, { useEffect, useMemo, useState } from 'react'
import ExperimentsView from './ExperimentsView.jsx'
import LiveDiagnostics from './LiveDiagnostics.jsx'
import { initialLanguage, translate } from './i18n.js'

// Public read-only status and archives; no session, operator, or command components.
export default function PublicExperimentsApp() {
  const [language, setLanguage] = useState(initialLanguage)
  const t = useMemo(() => (key, ...args) => translate(language, key, ...args), [language])
  useEffect(() => {
    document.documentElement.lang = language === 'en' ? 'en' : 'zh-CN'
    try { localStorage.setItem('capstone-dashboard-language', language) } catch { /* optional preference */ }
  }, [language])
  return <div className="app-shell public-report">
    <div className="ambient ambient-one" /><div className="ambient ambient-two" />
    <header className="topbar"><div className="brand"><span className="brand-mark">◈</span><div><b>CAPSTONE <span>MICROGRID</span></b><small>{t('publicReport')}</small></div></div><span className="badge muted">{t('archivedMeasurements')}</span><div className="language-switch" role="group" aria-label="Language / 语言">{['zh', 'en'].map(code => <button key={code} type="button" className={language === code ? 'active' : ''} aria-pressed={language === code} onClick={() => setLanguage(code)}>{code === 'zh' ? '中文' : 'EN'}</button>)}</div></header>
    <main><div className="hero"><div><span className="eyebrow">CAPSTONE II / LIVE + ARCHIVE</span><h1>{t('publicHero')}</h1><p>{t('publicReportSub')}</p></div></div><nav className="report-nav"><a href="#live">{t('diagTitle')}</a><a href="#records">{t('navExperiments')}</a></nav><LiveDiagnostics t={t} language={language} /><div id="records"><ExperimentsView t={t} /></div></main>
    <footer>CAPSTONE · {t('publicReport')}</footer>
  </div>
}
