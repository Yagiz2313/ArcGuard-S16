'use strict';

(() => {
  // === Localized Labels ===
  const REASON_TR = {
    NONE: 'Yok',
    SERIES_ARC: 'Seri Elektrik Arkı (IEC 62606)',
    PARALLEL_ARC: 'Paralel Faz-Nötr Arkı (IEC 62606)',
    RCD_EARTH_LEAKAGE: '30mA Toprak Kaçağı (IEC 61009)',
    OVERCURRENT_THERMAL: 'Termal Aşırı Akım (I²t)',
    SHORT_CIRCUIT_MAGNETIC: 'Manyetik Kısa Devre',
    OVERVOLTAGE_SURGE: 'Şebeke Aşırı Gerilim (>258V)',
    UNDERVOLTAGE_BROWNOUT: 'Düşük Gerilim Koruması',
    MANUAL_REMOTE_OFF: 'Manuel / Uzaktan Açma',
    SELF_TEST_TRIP: 'IEC 62606 Kendi Kendini Test'
  };

  const DIAG_TR = {
    CLEAN_GRID: 'Temiz Şebeke',
    NO_LOAD_STANDBY: 'Yüksüz Bekleme',
    IMMUNE_PHASE_DIMMER: 'TRIAC Dimmer Tanındı — Kesme Bastırıldı',
    IMMUNE_BRUSHED_MOTOR: 'Fırçalı Motor Kıvılcımı Filtrelendi',
    IMMUNE_SMPS_NONLINEAR: 'SMPS Harmonik Yükü — Güvenli',
    PRE_ARC_LOOSE_TERMINAL: 'Gevşek Klemens Ön-Ark Uyarısı!',
    SERIES_ARC_DETECTED: 'SERİ ELEKTRİK ARKI TESPİT EDİLDİ!',
    PARALLEL_ARC_FLASHOVER: 'PARALEL ARK ATLAMASI TESPİT EDİLDİ!'
  };

  // === Client State ===
  let latestFrame = null;
  let scopeFrozen = false;
  let incidents = [];
  let selectedIncidentId = null;
  let hwMeta = null;
  let econVolume = 10000;
  let econMsrp = 89;

  // === DOM Helpers ===
  const $ = (id) => document.getElementById(id);

  async function sendCommand(payload) {
    try {
      await fetch('/api/command', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify(payload)
      });
    } catch (err) {
      console.error('Command error:', err);
    }
  }

  // === Tab Navigation ===
  document.querySelectorAll('.tab-btn').forEach((btn) => {
    btn.addEventListener('click', () => {
      const target = btn.dataset.tab;
      document.querySelectorAll('.tab-btn').forEach((b) => b.classList.toggle('active', b === btn));
      document.querySelectorAll('.tab-panel').forEach((p) => p.classList.toggle('active', p.id === `tab-${target}`));
      if (target === 'forensics' && selectedIncidentId != null) {
        const inc = incidents.find((x) => x.incident_id === selectedIncidentId);
        if (inc) renderBlackBoxDetail(inc);
      }
    });
  });

  // === Interactive DIN Twin & Controls ===
  const toggleBreaker = () => {
    if (!latestFrame) return;
    if (latestFrame.breaker.state === 'CLOSED') {
      sendCommand({ cmd: 'open_breaker' });
    } else {
      sendCommand({ cmd: 'close_breaker' });
    }
  };

  $('svg-toggle-group').addEventListener('click', toggleBreaker);
  $('svg-toggle-group').addEventListener('keydown', (e) => {
    if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); toggleBreaker(); }
  });
  $('svg-test-btn').addEventListener('click', () => sendCommand({ cmd: 'self_test' }));
  $('btn-close-breaker').addEventListener('click', () => sendCommand({ cmd: 'close_breaker' }));
  $('btn-open-breaker').addEventListener('click', () => sendCommand({ cmd: 'open_breaker' }));
  $('btn-banner-reset').addEventListener('click', () => sendCommand({ cmd: 'close_breaker' }));
  $('btn-banner-clear').addEventListener('click', () => sendCommand({ cmd: 'clear_fault' }));
  $('btn-clear-all-faults').addEventListener('click', () => sendCommand({ cmd: 'clear_fault' }));

  $('btn-scope-freeze').addEventListener('click', () => {
    scopeFrozen = !scopeFrozen;
    $('btn-scope-freeze').textContent = scopeFrozen ? 'Devam Et' : 'Dondur';
  });

  // Config inputs
  const pushConfig = () => {
    const sens = Number($('cfg-sens').value);
    $('cfg-sens-val').textContent = `${sens.toFixed(2)}×`;
    sendCommand({
      cmd: 'set_config',
      curve: $('cfg-curve').value,
      afdd_enabled: $('cfg-afdd').checked,
      rcd_enabled: $('cfg-rcd').checked,
      auto_trip_enabled: $('cfg-autotrip').checked,
      afdd_sensitivity: sens
    });
  };
  ['cfg-curve', 'cfg-afdd', 'cfg-rcd', 'cfg-autotrip', 'cfg-sens'].forEach((id) => {
    $(id).addEventListener('change', pushConfig);
    if (id === 'cfg-sens') $(id).addEventListener('input', pushConfig);
  });

  // Fault Injection Buttons
  document.querySelectorAll('.fault-btn').forEach((btn) => {
    btn.addEventListener('click', () => {
      const f = btn.dataset.fault;
      const isActive = latestFrame && latestFrame.fault === f;
      if (isActive) {
        sendCommand({ cmd: 'clear_fault' });
      } else {
        // Auto-close breaker if tripped so user can immediately watch the newly injected fault!
        if (latestFrame && latestFrame.breaker.state !== 'CLOSED') {
          sendCommand({ cmd: 'close_breaker' });
          setTimeout(() => sendCommand({ cmd: 'set_fault', fault: f }), 80);
        } else {
          sendCommand({ cmd: 'set_fault', fault: f });
        }
      }
    });
  });

  // Load Switch Buttons
  document.querySelectorAll('.load-btn').forEach((btn) => {
    btn.addEventListener('click', () => {
      const loadKey = btn.dataset.load;
      const nextVal = !(latestFrame && latestFrame.loads && latestFrame.loads[loadKey]);
      sendCommand({ cmd: 'set_loads', [loadKey]: nextVal });
    });
  });

  // === Oscilloscope Renderer (60fps crisp HiDPI Canvas) ===
  function drawOscilloscope(canvas, vArr, iArr, hfArr, opts = {}) {
    if (!canvas || !vArr || !iArr || !hfArr) return;
    const ctx = canvas.getContext('2d');
    const w = canvas.width;
    const h = canvas.height;
    const midY = h / 2;

    ctx.fillStyle = '#0a0d11';
    ctx.fillRect(0, 0, w, h);

    // Subtle instrument graticule (10 horizontal divisions = 2ms/div, 6 vertical)
    ctx.strokeStyle = '#19202b';
    ctx.lineWidth = 1;
    for (let gx = 1; gx < 10; gx++) {
      const x = (gx / 10) * w;
      ctx.beginPath();
      ctx.moveTo(x, 0);
      ctx.lineTo(x, h);
      ctx.stroke();
    }
    for (let gy = 1; gy < 6; gy++) {
      const y = (gy / 6) * h;
      ctx.beginPath();
      ctx.moveTo(0, y);
      ctx.lineTo(w, y);
      ctx.stroke();
    }
    // Zero axis
    ctx.strokeStyle = '#2c3545';
    ctx.beginPath();
    ctx.moveTo(0, midY);
    ctx.lineTo(w, midY);
    ctx.stroke();

    const showV = opts.showV !== undefined ? opts.showV : $('chk-trace-v').checked;
    const showI = opts.showI !== undefined ? opts.showI : $('chk-trace-i').checked;
    const showHf = opts.showHf !== undefined ? opts.showHf : $('chk-trace-hf').checked;

    const maxV = Math.max(360, ...vArr.map((x) => Math.abs(x)));
    const peakI = Math.max(12, ...iArr.map((x) => Math.abs(x))) * 1.12;
    const peakHf = Math.max(1.6, ...hfArr.map((x) => Math.abs(x))) * 1.15;

    const plotLine = (arr, scale, color, width) => {
      ctx.strokeStyle = color;
      ctx.lineWidth = width;
      ctx.beginPath();
      const len = arr.length;
      for (let k = 0; k < len; k++) {
        const x = (k / (len - 1)) * w;
        const y = midY - (arr[k] / scale) * (h * 0.43);
        if (k === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      }
      ctx.stroke();
    };

    if (showV) plotLine(vArr, maxV, 'rgba(56, 189, 248, 0.72)', 1.5);
    if (showHf) plotLine(hfArr, peakHf, 'rgba(251, 113, 133, 0.88)', 1.35);
    if (showI) plotLine(iArr, peakI, '#fbbf24', 2.2);

    // Corner scale annotations
    ctx.font = '11px "IBM Plex Mono", monospace';
    ctx.fillStyle = '#687385';
    ctx.fillText('2.0 ms/div · 40 kSPS', 10, 16);
    ctx.fillStyle = '#fbbf24';
    ctx.fillText(`I: ±${peakI.toFixed(1)}A`, w - 190, 16);
    ctx.fillStyle = '#fb7185';
    ctx.fillText(`HF: ±${peakHf.toFixed(1)}A`, w - 96, 16);
  }

  // === FFT Harmonic Spectrum Renderer (1..31st Harmonics) ===
  function drawHarmonics(harmonics) {
    const canvas = $('fft-canvas');
    if (!canvas || !harmonics || harmonics.length === 0) return;
    const ctx = canvas.getContext('2d');
    const w = canvas.width;
    const h = canvas.height;
    const padB = 24;
    const padT = 18;
    const plotH = h - padB - padT;

    ctx.fillStyle = '#0a0d11';
    ctx.fillRect(0, 0, w, h);

    // IEEE 519 reference gridlines (25%, 50%, 75%, 100% of fundamental)
    ctx.strokeStyle = '#19202b';
    ctx.lineWidth = 1;
    [0.25, 0.5, 0.75].forEach((f) => {
      const y = padT + plotH * (1 - f);
      ctx.beginPath();
      ctx.moveTo(0, y);
      ctx.lineTo(w, y);
      ctx.stroke();
    });

    const h1 = Math.max(0.25, harmonics[0]);
    const count = Math.min(25, harmonics.length); // Display H1..H25 cleanly
    const stepW = (w - 20) / count;

    for (let k = 0; k < count; k++) {
      const pct = Math.min(1.0, harmonics[k] / h1);
      const barH = Math.max(2, pct * plotH);
      const x = 12 + k * stepW;
      const y = padT + (plotH - barH);

      if (k === 0) ctx.fillStyle = '#38bdf8';
      else if (k % 2 === 1 && pct > 0.08) ctx.fillStyle = '#fb7185'; // Even harmonic asymmetry!
      else if (pct > 0.12) ctx.fillStyle = '#f59e0b';
      else ctx.fillStyle = '#475569';

      ctx.fillRect(x, y, Math.max(4, stepW - 5), barH);

      if (k === 0 || (k + 1) % 2 === 1 && (k + 1) <= 15 || k + 1 === 25) {
        ctx.fillStyle = '#687385';
        ctx.font = '10px "IBM Plex Mono", monospace';
        ctx.fillText(`H${k + 1}`, x, h - 7);
      }
    }
  }

  // === Update DIN Hardware Digital Twin SVG ===
  function updateHardwareTwin(frame) {
    const { metrics: m, ai, breaker: b, config } = frame;
    const isClosed = b.state === 'CLOSED';
    const isTripped = b.state === 'TRIPPED_LOCKOUT';
    const isWarn = isClosed && ai.early_warning;

    // Lever slides DOWN (+24px) when OPEN or TRIPPED
    $('svg-lever-handle').setAttribute('transform', isClosed ? 'translate(0, 0)' : 'translate(0, 24)');

    // Lightpipe color & status text
    let color = '#10b981';
    let word = 'ARMED';
    if (isTripped) { color = '#ef4444'; word = 'TRIP!'; }
    else if (!isClosed) { color = '#687385'; word = 'OPEN'; }
    else if (isWarn) { color = '#f59e0b'; word = 'WARN'; }

    $('svg-lightpipe').setAttribute('fill', color);
    $('svg-status-word').setAttribute('fill', color);
    $('svg-status-word').textContent = word;
    $('svg-rating-label').textContent = `${config.curve} · 230V~ 50Hz · 30mA`;

    // Live 0.91" OLED text
    if (isTripped) {
      $('oled-line-1').textContent = `TRIP: ${b.last_trip_reason.slice(0, 11)}`;
      $('oled-line-2').textContent = `${b.last_trip_latency_ms.toFixed(1)}ms | RESET?`;
    } else if (!isClosed) {
      $('oled-line-1').textContent = `${m.v_rms.toFixed(1)}V  DEVRE AÇIK`;
      $('oled-line-2').textContent = `0 W · İZOLE EDİLDİ`;
    } else {
      $('oled-line-1').textContent = `${m.v_rms.toFixed(1)}V  ${m.i_rms.toFixed(2).padStart(5, ' ')}A`;
      $('oled-line-2').textContent = `${Math.round(m.p_active_w)}W · ARK:${Math.round(ai.arc_risk_score * 100)}%`;
    }

    $('stat-temp').textContent = `${b.estimated_temp_c.toFixed(1)} °C`;
    $('stat-i2t').textContent = `${b.thermal_i2t_pct.toFixed(1)} %`;
    $('stat-latency').textContent = b.last_trip_latency_ms > 0 ? `${b.last_trip_latency_ms.toFixed(1)} ms` : '—';
    $('stat-arcless').textContent = String(b.arcless_cycles_saved);
  }

  // === Update Alert Banner ===
  function updateAlertBanner(frame) {
    const banner = $('alert-banner');
    const { breaker: b, ai, nilm } = frame;

    if (b.state === 'TRIPPED_LOCKOUT') {
      banner.className = 'alert-banner danger';
      $('alert-title').textContent = `HİBRİT KESİCİ ATTI (${b.last_trip_latency_ms.toFixed(1)} ms)`;
      $('alert-desc').textContent = `${REASON_TR[b.last_trip_reason] || b.last_trip_reason} — Devre ark-sız olarak galvanik izole edildi ve Kara Kutu kaydı donduruldu.`;
      $('btn-banner-reset').classList.remove('hidden');
      return;
    }

    if (ai.early_warning) {
      banner.className = 'alert-banner warning';
      $('alert-title').textContent = 'KESTİRİMCİ YANGIN ERKEN UYARISI';
      $('alert-desc').textContent = 'Gevşek klemens / aralıklı mikro-ark tespit edildi. Yangına dönüşmeden önce klemens bağlantısını kontrol edin.';
      $('btn-banner-reset').classList.add('hidden');
      return;
    }

    if (nilm && nilm.motor_health_alert) {
      banner.className = 'alert-banner warning';
      $('alert-title').textContent = 'NILM MOTOR SAĞLIK UYARISI';
      $('alert-desc').textContent = 'Buzdolabı kompresöründe anormal reaktif akım ve kilitli rotor imzası tespit edildi.';
      $('btn-banner-reset').classList.add('hidden');
      return;
    }

    banner.className = 'alert-banner hidden';
  }

  // === Update NILM & Smart Panel Tab ===
  function updateEnergyTab(frame) {
    const { metrics: m, tariffs, nilm, panel_fleet: fleet, breaker: b, ai } = frame;
    if (tariffs) {
      $('en-hourly-try').textContent = tariffs.current_hourly_try.toFixed(2);
      $('en-kwh').textContent = (m.energy_kwh || 0).toFixed(3);
      $('en-session-try').textContent = `${tariffs.session_try.toFixed(2)} TL`;
      $('en-monthly-try').textContent = String(tariffs.projected_monthly_try);
      $('en-co2').textContent = tariffs.co2_daily_kg.toFixed(2);
    }

    // NILM appliance list
    const listEl = $('nilm-list');
    const apps = (nilm && nilm.appliances) ? nilm.appliances : [];
    if (apps.length === 0) {
      listEl.innerHTML = '<p class="empty-state">Devrede aktif cihaz tespit edilmedi (devre açık veya yüksüz).</p>';
    } else {
      const totalW = Math.max(1, apps.reduce((s, a) => s + a.watts, 0));
      listEl.innerHTML = apps.map((a) => {
        const share = Math.round((a.watts / totalW) * 100);
        return `<div class="nilm-card ${a.anomaly ? 'anomaly' : ''}">
          <div class="nilm-top">
            <span class="nilm-name">${a.name}</span>
            <span class="nilm-watts">${Math.round(a.watts)} W <small style="color:var(--text-muted);font-weight:400">(${share}%)</small></span>
          </div>
          <div class="bar-track"><div class="bar-fill ${a.anomaly ? 'crimson' : 'emerald'}" style="width:${share}%"></div></div>
          <div class="nilm-meta">
            <span>${a.note}</span>
            <span>Güven: %${Math.round(a.confidence * 100)}</span>
          </div>
        </div>`;
      }).join('');
    }

    // 4-Channel Smart Distribution Board Fleet Table
    const ch1Status = b.state === 'CLOSED'
      ? (ai.early_warning ? '<span class="pill warn">ERKEN UYARI</span>' : '<span class="pill safe">GÜVENLİ</span>')
      : '<span class="pill danger">KESTİ</span>';

    const rows = [
      `<tr>
        <td class="mono-meta"><strong>CH-01</strong></td>
        <td><strong>Ana Priz &amp; Aydınlatma (Canlı)</strong></td>
        <td class="mono-meta">${frame.config.curve} AFDD+RCD</td>
        <td>${ch1Status}</td>
        <td class="mono-meta">${m.i_rms.toFixed(2)} A</td>
        <td class="mono-meta">${Math.round(m.p_active_w)} W</td>
        <td class="mono-meta">${b.estimated_temp_c.toFixed(1)} °C</td>
      </tr>`
    ];
    (fleet || []).forEach((c) => {
      rows.push(`<tr>
        <td class="mono-meta">${c.id}</td>
        <td>${c.name}</td>
        <td class="mono-meta">${c.rating}</td>
        <td><span class="pill safe">GÜVENLİ</span></td>
        <td class="mono-meta">${c.i_rms.toFixed(2)} A</td>
        <td class="mono-meta">${c.p_w} W</td>
        <td class="mono-meta">${c.temp_c.toFixed(1)} °C</td>
      </tr>`);
    });
    $('fleet-tbody').innerHTML = rows.join('');
  }

  // === Forensics Archive & Inspector ===
  function renderIncidentList() {
    $('incident-count').textContent = String(incidents.length);
    const listEl = $('incident-list');
    if (incidents.length === 0) return;

    listEl.innerHTML = incidents.map((inc) => {
      const ts = new Date(inc.timestamp).toLocaleTimeString('tr-TR');
      const active = inc.incident_id === selectedIncidentId ? 'active' : '';
      return `<button class="incident-item ${active}" data-inc-id="${inc.incident_id}">
        <div class="inc-head">
          <span>#${inc.incident_id} · ${REASON_TR[inc.reason] || inc.reason}</span>
          <span class="pill danger">${inc.trip_time_ms.toFixed(1)} ms</span>
        </div>
        <div class="inc-sub">${ts} · I_rms: ${inc.rms_current_a.toFixed(2)}A · I_pk: ${inc.peak_current_a.toFixed(1)}A · Ark: %${Math.round(inc.arc_confidence * 100)}</div>
      </button>`;
    }).join('');

    listEl.querySelectorAll('.incident-item').forEach((btn) => {
      btn.addEventListener('click', () => {
        const id = Number(btn.dataset.incId);
        const found = incidents.find((x) => x.incident_id === id);
        if (found) renderBlackBoxDetail(found);
      });
    });
  }

  function renderBlackBoxDetail(inc) {
    selectedIncidentId = inc.incident_id;
    renderIncidentList();
    $('bb-detail-empty').classList.add('hidden');
    $('bb-detail-body').classList.remove('hidden');
    $('bb-title').textContent = `Kara Kutu Kaydı #${inc.incident_id} — Kesme Anı`;

    const link = $('bb-report-link');
    link.href = `/api/incidents/${inc.incident_id}/report`;
    link.classList.remove('hidden');

    $('bb-reason').textContent = REASON_TR[inc.reason] || inc.reason;
    $('bb-time').textContent = `${inc.trip_time_ms.toFixed(1)} ms`;
    $('bb-current').textContent = `${inc.peak_current_a.toFixed(1)} / ${inc.rms_current_a.toFixed(2)} A`;
    $('bb-conf').textContent = `%${(inc.arc_confidence * 100).toFixed(1)}`;
    $('bb-sh').textContent = `%${(inc.shoulder_flatness * 100).toFixed(0)}`;
    $('bb-chs').textContent = `%${(inc.cycle_chaos * 100).toFixed(0)}`;
    $('bb-hf').textContent = inc.hf_energy_ratio.toFixed(3);
    $('bb-rcd').textContent = `${inc.rcd_ma.toFixed(1)} mA`;

    drawOscilloscope($('bb-canvas'), inc.v, inc.i, inc.hf, { showV: true, showI: true, showHf: true });
  }

  // === Apply Live Frame ===
  function applyFrame(frame) {
    latestFrame = frame;
    const { metrics: m, ai, breaker: b, waveform: wf } = frame;

    // KPIs
    $('kpi-vrms').textContent = m.v_rms.toFixed(1);
    $('kpi-vmeta').textContent = `${m.frequency_hz.toFixed(1)} Hz · THD-V ${m.thd_v_pct.toFixed(1)}%`;
    $('kpi-irms').textContent = m.i_rms.toFixed(2);
    $('kpi-ipeak').textContent = `Tepe: ${m.i_peak.toFixed(1)} A`;
    $('kpi-power').textContent = String(Math.round(m.p_active_w));
    $('kpi-pf').textContent = `cos φ: ${m.power_factor.toFixed(2)} · ${Math.round(m.q_reactive_var)} VAR`;
    $('kpi-rcd').textContent = m.rcd_ma.toFixed(1);
    $('kpi-rcd').className = m.rcd_ma >= 20 ? 'text-crimson' : '';

    const riskPct = Math.round(ai.arc_risk_score * 100);
    $('kpi-arcrisk').textContent = String(riskPct);
    $('kpi-arcrisk').className = riskPct >= 60 ? 'text-crimson' : (riskPct >= 25 ? 'text-amber' : 'text-emerald');
    $('kpi-aitag').textContent = DIAG_TR[ai.diagnostic_tag] || ai.diagnostic_tag;

    // Button active states
    document.querySelectorAll('.fault-btn').forEach((btn) => {
      btn.classList.toggle('active', frame.fault === btn.dataset.fault);
    });
    document.querySelectorAll('.load-btn').forEach((btn) => {
      const k = btn.dataset.load;
      btn.classList.toggle('active', Boolean(frame.loads && frame.loads[k]));
    });

    // Scope & FFT
    if (!scopeFrozen && wf) {
      drawOscilloscope($('scope-canvas'), wf.v, wf.i, wf.hf);
    }
    $('thd-badge').textContent = `THD-I: ${m.thd_i_pct.toFixed(1)}%`;
    drawHarmonics(frame.harmonics);

    // Edge-AI Bars & Features
    $('ai-class-label').textContent = ai.predicted_class;
    const setBar = (barId, valId, p) => {
      const pct = Math.round((p || 0) * 100);
      $(barId).style.width = `${pct}%`;
      $(valId).textContent = `${pct}%`;
    };
    setBar('bar-normal', 'val-normal', ai.prob_normal);
    setBar('bar-loose', 'val-loose', ai.prob_loose_terminal);
    setBar('bar-series', 'val-series', ai.prob_series_arc);
    setBar('bar-parallel', 'val-parallel', ai.prob_parallel_arc);

    $('feat-shoulder').textContent = `${Math.round(m.shoulder_flatness * 100)}%`;
    $('feat-chaos').textContent = `${Math.round(m.cycle_chaos_index * 100)}%`;
    $('feat-entropy').textContent = `${Math.round(m.hf_spectral_entropy * 100)}%`;
    $('feat-hfratio').textContent = m.hf_energy_ratio.toFixed(2);
    $('feat-didt').textContent = `${Math.round(m.di_dt_impulse * 100)}%`;
    $('feat-bucket').textContent = `${Math.round(ai.iec_accumulator * 100)}%`;

    updateHardwareTwin(frame);
    updateAlertBanner(frame);
    updateEnergyTab(frame);

    if (frame.new_incident) {
      const exists = incidents.some((x) => x.incident_id === frame.new_incident.incident_id);
      if (!exists) {
        incidents.unshift(frame.new_incident);
        renderIncidentList();
        renderBlackBoxDetail(frame.new_incident);
      }
    }
  }

  // === Hardware & Economics Tab Loader ===
  function updateEconomics() {
    if (!hwMeta) return;
    const b = hwMeta.business;
    const cogs = econVolume === 100 ? b.cogs_100 : econVolume === 1000 ? b.cogs_1k : b.cogs_10k;
    const profit = econMsrp - cogs;
    const margin = (profit / econMsrp) * 100;
    const adv = ((b.competitor_avg_usd - econMsrp) / b.competitor_avg_usd) * 100;

    $('msrp-val').textContent = `$${econMsrp}`;
    $('ec-cogs').textContent = `$${cogs.toFixed(2)}`;
    $('ec-margin').textContent = `%${margin.toFixed(1)}`;
    $('ec-profit').textContent = `$${profit.toFixed(2)}`;
    $('ec-adv').textContent = `%${Math.round(adv)} Daha Ucuz`;
  }

  document.querySelectorAll('.vol-btn').forEach((btn) => {
    btn.addEventListener('click', () => {
      econVolume = Number(btn.dataset.vol);
      document.querySelectorAll('.vol-btn').forEach((b) => b.classList.toggle('active', b === btn));
      updateEconomics();
    });
  });

  $('msrp-slider').addEventListener('input', (e) => {
    econMsrp = Number(e.target.value);
    updateEconomics();
  });

  async function loadHardwareMeta() {
    try {
      const res = await fetch('/api/hardware-meta');
      hwMeta = await res.json();
      updateEconomics();
      const tbody = $('bom-tbody');
      tbody.innerHTML = (hwMeta.bom || []).map((r) => {
        const isSum = r.RefDes === 'TOTAL';
        return `<tr class="${isSum ? 'summary-row' : ''}">
          <td class="mono-meta">${r.RefDes}</td>
          <td>${r.Category}</td>
          <td>${r.PartDescription}</td>
          <td class="mono-meta">${r.Manufacturer ? `${r.Manufacturer} · ` : ''}${r.MPN}</td>
          <td class="mono-meta">${r.Qty || '—'}</td>
          <td class="mono-meta">$${r.UnitPrice_100_USD}</td>
          <td class="mono-meta">$${r.UnitPrice_1k_USD}</td>
          <td class="mono-meta">$${r.UnitPrice_10k_USD}</td>
        </tr>`;
      }).join('');
    } catch (err) {
      console.error('Failed to load BOM:', err);
    }
  }

  // === Connect Real-Time Telemetry Stream (SSE with Polling Fallback) ===
  function connectStream() {
    const es = new EventSource('/api/stream');
    es.onopen = () => {
      $('conn-dot').classList.add('live');
      $('conn-label').textContent = 'Canlı 40 kHz';
    };
    es.onmessage = (ev) => {
      try {
        const frame = JSON.parse(ev.data);
        applyFrame(frame);
      } catch (_) {}
    };
    es.onerror = () => {
      $('conn-dot').classList.remove('live');
      $('conn-label').textContent = 'Yeniden bağlanıyor...';
    };
  }

  // Hydrate initial state + incidents + BOM immediately
  fetch('/api/state')
    .then((r) => r.json())
    .then((data) => {
      if (data.incidents && data.incidents.length) {
        incidents = data.incidents;
        renderIncidentList();
        renderBlackBoxDetail(incidents[0]);
      }
      if (data.frame) applyFrame(data.frame);
    })
    .catch(() => {});

  loadHardwareMeta();
  connectStream();
})();
