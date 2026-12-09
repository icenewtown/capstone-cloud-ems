import React, { useMemo } from 'react'
import Chart from './Chart.jsx'

export default function HardwareMilestones({ archive, language }) {
  const isEn = language === 'en'
  const m = archive?.milestones_20261208
  const stage3 = m?.stage3_buck_sweep || []
  const stage4 = m?.stage4_protections || []

  const effOption = useMemo(() => ({
    animation: false,
    backgroundColor: '#ffffff',
    tooltip: { trigger: 'axis', backgroundColor: '#ffffff', borderColor: '#cbd5e1', textStyle: { color: '#0f172a', fontSize: 12 } },
    legend: { top: 4, textStyle: { color: '#334155', fontSize: 11 } },
    grid: { left: 52, right: 56, top: 38, bottom: 32 },
    xAxis: {
      type: 'category',
      data: stage3.map(r => `D=${r.duty_permille / 10}%`),
      axisLine: { lineStyle: { color: '#cbd5e1' } },
      axisLabel: { color: '#334155', fontSize: 11 },
    },
    yAxis: [
      {
        type: 'value', name: 'W', min: 0, max: 8,
        nameTextStyle: { color: '#64748b', fontSize: 11 },
        splitLine: { lineStyle: { color: '#e2e8f0', type: 'dashed' } },
        axisLabel: { color: '#475569', fontSize: 11 },
      },
      {
        type: 'value', name: '%', min: 88, max: 98,
        nameTextStyle: { color: '#047857', fontSize: 11 },
        splitLine: { show: false },
        axisLabel: { color: '#047857', fontSize: 11, formatter: '{value}%' },
      },
    ],
    series: [
      {
        name: isEn ? 'Board Output Power (W)' : '板端输出功率 P_out (W)',
        type: 'bar', barWidth: 28,
        itemStyle: { color: '#bfdbfe', borderColor: '#1d4ed8', borderWidth: 1.2, borderRadius: [3, 3, 0, 0] },
        data: stage3.map(r => r.p_out_w),
      },
      {
        name: isEn ? 'Board Efficiency η (%)' : '板端实测效率 η (%)',
        type: 'line', yAxisIndex: 1, symbol: 'circle', symbolSize: 8,
        lineStyle: { width: 2.5, color: '#047857' },
        itemStyle: { color: '#047857' },
        data: stage3.map(r => r.eff_pct),
      },
    ],
  }), [stage3, isEn])

  return (
    <section className="card-panel" id="hardware-validation">
      <div className="panel-head">
        <div>
          <span className="kicker">{isEn ? 'SECTION 4 · VERIFIED BENCH EVIDENCE (AS OF 2026-12-09)' : '四、MPPT-1210-HUS 物理硬件实测验证（截至 2026-12-09）'}</span>
          <h2>{isEn ? 'Synchronous Buck Efficiency, Safety Protections & Dual-Board Progress' : '同步 Buck 实测效率、安全保护验证与双板进展'}</h2>
        </div>
        <span className="pill badge-good">{isEn ? 'Stage 0–4 Bench Verified' : 'Stage 0–4 台架实测通过'}</span>
      </div>

      {/* 4 Academic KPI Cards */}
      <div className="kpi-grid">
        <div className="kpi-card">
          <span className="kpi-label">{isEn ? 'Peak Buck Efficiency' : '同步 Buck 最高板端效率'}</span>
          <strong className="kpi-val text-good">94.3%</strong>
          <small>{isEn ? 'Stage 3 · 20.87 Ω dummy load (5.29–6.58 W)' : 'Stage 3 · 20.87 Ω 假负载 (5.29–6.58 W)'}</small>
        </div>
        <div className="kpi-card">
          <span className="kpi-label">{isEn ? 'Hardware Deadtime' : '实测硬件死区时间'}</span>
          <strong className="kpi-val text-blue">219.29 ns</strong>
          <small>{isEn ? 'Stage 2A · Theory 218.75 ns (+0.54 ns)' : 'Stage 2A · 理论 218.75 ns (误差 +0.54 ns)'}</small>
        </div>
        <div className="kpi-card">
          <span className="kpi-label">{isEn ? 'ADC Calibration Error' : 'ADC 电压校准精度'}</span>
          <strong className="kpi-val">&lt; 0.63%</strong>
          <small>{isEn ? 'V_BAT 4-pt (-0.48%..-0.63%), V_SOLAR -0.22%' : 'V_BAT 四点 -0.48%~-0.63% · V_SOLAR -0.22%'}</small>
        </div>
        <div className="kpi-card">
          <span className="kpi-label">{isEn ? 'Hard OV Latch Protection' : '硬过压锁存保护'}</span>
          <strong className="kpi-val text-amber">12.80 V</strong>
          <small>{isEn ? 'Stage 4 · T2A/T2B/T2C PASS + Reverse-Boost proof' : 'Stage 4 · 软退避/硬锁存全通 + 反向升压实证'}</small>
        </div>
      </div>

      {/* Stage 3 Chart + Table */}
      <div className="hw-split">
        <div className="chart-box">
          <div className="chart-title">
            <h3>{isEn ? 'Stage 3 Synchronous Buck Sweep (20.87 Ω Load)' : 'Stage 3 同步 Buck 四点效率与输出功率曲线'}</h3>
            <span>50 kHz · V_PV = 20.0 V</span>
          </div>
          <Chart option={effOption} height={255} label="Stage 3 Buck Efficiency Curve" />
        </div>

        <div className="chart-box">
          <div className="chart-title">
            <h3>{isEn ? 'Stage 3 Measured Operating Points (Board B)' : 'Stage 3 实测工况明细表（Board B）'}</h3>
            <span>run2.json</span>
          </div>
          <div className="table-wrap">
            <table className="ieee-table">
              <thead>
                <tr>
                  <th>{isEn ? 'Duty' : '占空比'}</th>
                  <th className="num">V_SOLAR</th>
                  <th className="num">V_BAT</th>
                  <th className="num">I_CH2</th>
                  <th className="num">P_in</th>
                  <th className="num">P_out</th>
                  <th className="num">η</th>
                </tr>
              </thead>
              <tbody>
                {stage3.map(r => (
                  <tr key={r.duty_permille}>
                    <td><strong>{(r.duty_permille / 10).toFixed(1)}%</strong></td>
                    <td className="num">{r.v_solar_v.toFixed(2)} V</td>
                    <td className="num">{r.v_bat_v.toFixed(2)} V</td>
                    <td className="num">{r.i_ch2_a.toFixed(3)} A</td>
                    <td className="num">{r.p_in_w.toFixed(2)} W</td>
                    <td className="num">{r.p_out_w.toFixed(2)} W</td>
                    <td className="num"><strong className="text-good">{r.eff_pct.toFixed(1)}%</strong></td>
                  </tr>
                ))}
              </tbody>
            </table>
          </div>
          <p className="caption-note">
            {isEn
              ? 'At all 4 active duty points, CH2 (10.50 V battery bus emulator) dropped to 0.000 A, confirming 100% load transfer to the synchronous Buck stage.'
              : '全部 4 个工况点下 CH2 电池母线电流均降为 0.000 A，证实负载功率 100% 由同步 Buck 功率级接管。'}
          </p>
        </div>
      </div>

      {/* Stage 4 Protection Matrix */}
      <div className="sub-section">
        <h3>{isEn ? 'Stage 4 Safety Protection Matrix & Empirical Reverse-Boost Finding' : 'Stage 4 安全保护验收矩阵与同步半桥反向升压实证'}</h3>
        <div className="table-wrap">
          <table className="ieee-table">
            <thead>
              <tr>
                <th>{isEn ? 'Test Case' : '测试项'}</th>
                <th>{isEn ? 'Stimulus' : '激励条件'}</th>
                <th>{isEn ? 'Observed Board Response' : '实测板端响应'}</th>
                <th>{isEn ? 'Outcome' : '判定'}</th>
              </tr>
            </thead>
            <tbody>
              {stage4.map(item => (
                <tr key={item.id}>
                  <td><strong>{item.id} · {isEn ? item.name_en : item.name_zh}</strong></td>
                  <td>{isEn ? item.stimulus_en : item.stimulus_zh}</td>
                  <td>{isEn ? item.response_en : item.response_zh}</td>
                  <td>
                    <span className={`pill ${item.status === 'PASS' ? 'badge-good' : 'badge-amber'}`}>
                      {item.status === 'PASS' ? 'PASS' : (isEn ? 'KEY FINDING' : '关键工程实证')}
                    </span>
                  </td>
                </tr>
              ))}
            </tbody>
          </table>
        </div>
      </div>

      {/* Dual-Board Progress Cards */}
      <div className="board-pair-grid">
        <article className="board-card">
          <div className="board-card-head">
            <h4>{isEn ? 'Board B (B_new) · Primary Power Node' : 'Board B（B_new）· 主功率验证板'}</h4>
            <span className="pill badge-good">Stage 0–4 PASS</span>
          </div>
          <ul>
            <li>{isEn ? 'Populated L1 (47 µH), C1 (1200 µF), C5 (820 µF), D7, C9; resolved U5-4 (BYP) short (TP9 = 3.30 V).' : '已焊齐 L1 (47 µH)、C1 (1200 µF)、C5 (820 µF)、D7、C9；已修复 U5-4 (BYP) 短地（TP9 = 3.30 V 稳态）。'}</li>
            <li>{isEn ? 'Stage 2B 12 V gate drive: 49.84 kHz, 11.2 V HS/LS drive, ~240 ns deadtime.' : 'Stage 2B 12 V 栅极驱动通过：49.84 kHz、11.2 V 驱动幅值、~240 ns 实测死区。'}</li>
            <li>{isEn ? 'Next: Capture single-channel SW_NODE & ripple scope traces; replace cracked R19 (10 kΩ) and install INA2181 (U6) + 3S BMS before real Li-ion cells.' : '下一步：补拍单通道 SW_NODE 与输出纹波波形；真锂电前更换 R19 (10 kΩ) 并装齐 INA2181 (U6) 与 3S BMS。'}</li>
          </ul>
        </article>
        <article className="board-card">
          <div className="board-card-head">
            <h4>{isEn ? 'Board A (A_old) · Secondary Microgrid Node' : 'Board A（A_old）· 双节点副板'}</h4>
            <span className="pill badge-blue">Step 1–2 PASS</span>
          </div>
          <ul>
            <li>{isEn ? 'Passed 12.00 V Step 2 rail validation: TP9 = 3.32 V steady @ 1.3 mA, power-on/off peak 3.40 / 3.44 V (< 3.60 V, zero overshoot).' : '已通过 12.00 V Step 2 电源轨验收：TP9 稳态 3.32 V / 1.3 mA，上下电峰值 3.40 / 3.44 V（< 3.60 V，零过冲）。'}</li>
            <li>{isEn ? 'Bad legacy U6 removed and pads cleaned; serves as screening jig for new INA2181 ICs in transit.' : '已拆除旧故障 U6 并清理焊盘，待快递到货后优先预筛新 INA2181 芯片。'}</li>
            <li>{isEn ? 'Next: Populate R22 (100 kΩ) + new STM32L072 (U2) and swap into Node 1 via identical 3-wire UEXT UART.' : '下一步：补焊 R22 (100 kΩ) 与新 STM32L072 (U2)，经相同 3 线 UEXT 串口无缝替换 HIL 节点 1。'}</li>
          </ul>
        </article>
      </div>
    </section>
  )
}
