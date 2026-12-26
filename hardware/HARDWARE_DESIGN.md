# ArcGuard AI — Donanım Mimarisi & Elektrik-Elektronik Tasarım Dokümanı (Rev 1.0)

**Ürün Adı:** ArcGuard AI-16B / AI-16C (2-Modül DIN Rayı Akıllı AFDD + RCD + Enerji Analizörü)  
**Hedef Standartlar:** IEC 62606 (AFDD), IEC 60898-1 (MCB), IEC 61009-1 (RCBO Tip A), IEC 60664-1 (CAT III 300V İzolasyon), CE (LVD 2014/35/EU & EMC 2014/30/EU)  
**Nominal Çalışma:** 230 V AC (±15%, 195–265 V), 50/60 Hz, Maks. Sürekli Akım 16 A (32 A versiyon opsiyonel)

---

## 1. Sistem Blok Şeması

```
                         YÜKSEK GERİLİM / ŞEBEKE BÖLGESİ (230V AC CAT III)
 ┌──────────────────────────────────────────────────────────────────────────────────────────┐
 │ L_IN ──► [MOV 431K + NTC] ──► [Termal/Manyetik Yedek Sigorta] ──► [Hibrit Kesici Katı]   │
 │                                                                     ├─ SSR/TRIAC (BTA41) │
 │                                                                     └─ Latching Röle 40A │
 │                                                                              │           │
 │           ┌───► [İzole AC-DC SMPS 12V/5V] ──(3kVrms İzolasyon)──┐            ▼           │
 │           │                                                     │   [Akım Trafosu CT1]   │
 │ L_IN/N_IN ┼───► [Gerilim Bölücü + AMC1301 İzole Amfi] ──────────┼── [RCD ZCT Toroid CT2] │
 │           │                                                     │            │           │
 │ N_IN ─────┴─────────────────────────────────────────────────────┴───► N_OUT  ▼  L_OUT    │
 └──────────────────────────────────────────────────────────────────────────────────────────┘
                                   ═══ 6.4 mm Hava/Yüzey İzolasyon Yarığı (PCB Slot) ═══
                         DÜŞÜK GERİLİM / DİJİTAL BÖLGE (3.3V SELV)
 ┌──────────────────────────────────────────────────────────────────────────────────────────┐
 │  [LF AFE Kanalı]  CT1 ──► Burden 10Ω ──► 2. Derece Sallen-Key LPF (fc=8.5kHz) ──► ADC_I  │
 │  [HF Ark Kanalı]  CT1 ──► Aktif HPF (fc=2.4kHz, 40dB/dec) ──► Kazanç + Zarf ───► ADC_HF  │
 │  [Gerilim Kanalı] AMC1301 Diff Out ──► Diferansiyel-Tek Uçlu Op-Amp (OPA2376) ─► ADC_V   │
 │  [Kaçak Kanalı]   ZCT Toroid ──► Hassas Transimpedans Amfi (0-100mA) ──────────► ADC_RCD │
 │  [Zero-Cross]     Optokuplör H11AA1 ──► Schmitt Trigger ──► GPIO_ZCD (Harici Kesme ISR)  │
 │                                                                                          │
 │                  ┌──────────────────────────────────────────────┐                        │
 │                  │          ESP32-S3-WROOM-1 (N16R8)            │                        │
 │                  │  Core 1: 40 kHz DMA ADC + FFT + Edge-AI MLP  │◄──► OLED / LED / TEST  │
 │                  │  Core 0: Wi-Fi 2.4GHz / BLE / MQTT / TLS OTA │◄──► RS-485 Modbus Ops. │
 │                  └──────────────────────────────────────────────┘                        │
 └──────────────────────────────────────────────────────────────────────────────────────────┘
```

---

## 2. Analog Ön Uç (AFE) Mühendislik Hesaplamaları

### 2.1. Akım Ölçüm Kanalı (LF Hassas + HF Ark Bandı)
Seri elektrik arkları 2.5 A gibi düşük akımlarda bile oluşabilirken, motor kalkış akımları (inrush) veya paralel arklar 60–100 A tepe değerlerine çıkabilir. Tek bir düşük dinamik aralıklı ADC kanalı hem 300 mA çözünürlüğü hem de yüksek frekanslı (2–20 kHz) ark gürültüsünü yakalayamaz. Bu nedenle **çift yollu (Dual-Path) AFE** tasarlanmıştır:

- **Akım Trafosu (CT1):** 1000:1 sarım oranlı, geniş bantlı (50 Hz – 50 kHz doğrusal) MnZn ferrit çekirdekli akım trafosu (`Talema AC1020` veya `Coilcraft CST2010`).
- **Yük Direnci (Burden Resistor):**
  - Maksimum ölçüm tepe akımı: $I_{peak,max} = 70\text{ A}$ ($49.5\text{ A}_{rms}$, nominal 16 A hattın >3× kalkış marjı).
  - Sekonder tepe akımı: $I_{sec,max} = \frac{70\text{ A}}{1000} = 70\text{ mA}$.
  - ADC tam ölçek aralığı: $V_{REF} = 3.3\text{ V}$, orta nokta ofseti $V_{MID} = 1.65\text{ V}$, kullanılabilir salınım $\pm 1.40\text{ V}$.
  - Burden direnci: $R_{burden} = \frac{1.40\text{ V}}{70\text{ mA}} = 20\ \Omega$ (hassas %0.1, 0.5W metal film — 2× 10 Ω seri diferansiyel).
  - 12-bit ADC + 4× oversampling (efektif 13-bit = 8192 adım) ile çözünürlük: $\Delta I = \frac{140\text{ A}}{8192} \approx 17.1\text{ mA/LSB}$ (NILM cihaz tanıma için yeterli).
- **LF Anti-Aliasing Filtresi:** 2. derece Sallen-Key alçak geçiren filtre, kesim frekansı $f_{c,LPF} = 8.5\text{ kHz}$ ($f_s = 40\text{ kHz}$ için Nyquist = 20 kHz'de >15 dB zayıflatma). 1.–31. harmoniklerin tamamı (50 Hz – 1550 Hz) <0.05 dB faz/genlik hatasıyla geçer.
- **HF Ark İmza Kanalı (2.4 kHz – 18 kHz Bant Geçiren):**
  - 50 Hz şebeke temel bileşenini **>55 dB** bastıran 2. derece aktif yüksek geçiren (Sallen-Key HPF, $f_{c1} = 2.4\text{ kHz}$) + 18 kHz alçak geçiren + $G = 18\times$ (+25.1 dB) kazanç katı.
  - **Kritik avantaj:** 16 A normal yük akımında HF kanal neredeyse sessizdir (~15 mVpp), ancak 2.5 A'lik gevşek klemens seri arkında oluşan kaotik yüksek frekanslı plazma akım patlamaları HF kanalda 800–2500 mVpp genliğe ulaşarak **>34 dB SNR** sağlar!

### 2.2. İzole Şebeke Gerilim Ölçümü
- **İzolasyon Yükselticisi:** Texas Instruments `AMC1301DWVR` (Reinforced Isolation: 5 kVrms / 7 kVpk, sabit kazanç $G = 8.2$, giriş aralığı $\pm 250\text{ mV}$).
- **Gerilim Bölücü:** 230 Vrms (325 Vpk), 300 Vrms (424 Vpk) dalgalanma payı ile:
  - Üst kol: 4 adet seri `250 kΩ` (%0.5, 1206 yüksek gerilim direnci, toplam $R_{top} = 1.0\text{ M}\Omega$, direnç başına <110 Vpk stres — IEC 60664 uyumlu).
  - Alt kol: $R_{bot} = 510\ \Omega$ (%0.1).
  - Bölme oranı: $k_V = \frac{510}{1{,}000{,}510} = 5.097 \times 10^{-4}$.
  - 424 Vpk girişte AMC1301 girişi: $424 \times 5.097 \times 10^{-4} = 216.1\text{ mVpk} < 250\text{ mV}$ (doyuma girmeden %15 marj).
  - AMC1301 diferansiyel çıkışı ($G = 8.2$): $\pm 1.77\text{ V}$, `OPA2376` diferansiyel-tek uçlu yükseltici ($G = 0.75$, ofset $1.65\text{ V}$) ile ADC girişine $1.65\text{ V} \pm 1.33\text{ V}$ olarak verilir.

### 2.3. Tip-A Toprak Kaçağı (RCD — 30 mA) Kanalı
- **ZCT (Zero-Sequence Current Transformer):** Faz (`L`) ve Nötr (`N`) iletkenlerinin her ikisi de yüksek geçirgenlikli nanokristalin çekirdekten (`Vacuumschmelze T60006` veya muadili 1000:1 ZCT) geçer.
- Normal dengeli akımda $I_L - I_N = 0$. 30 mA kaçak akımda sekonderde $30\ \mu\text{A}$ indüklenir.
- `OPA2376` (ultra düşük ofset 5 µV) transimpedans yükseltici ($R_f = 10\text{ k}\Omega$ + 2. kat $G=5$) ile $30\text{ mA} \rightarrow 1.5\text{ V}_{rms}$ çıkış elde edilir. Hem sinüsoidal AC hem de doğrultulmuş darbeli DC (Tip-A) kaçaklar <25 ms içinde tespit edilir.

---

## 3. Hibrit Ark-Sız (Arcless) Kesici Mimarisi & Zamanlama

Klasik mekanik röleler 16 A endüktif yük altında açıldığında kontaklarda kıvılcım oluşur ve 5.000–10.000 çevrimde kontaklar kaynar. Öte yandan tek başına TRIAC/MOSFET kullanmak, kapalı durumda **galvanik izolasyon sağlamadığı** için IEC 62606 / IEC 60898 standartlarından geçemez.

**ArcGuard AI Çift Aşamalı Hibrit Kesici:**
1. **Normal İletim Modu:** Yalnızca 40 A yüksek güçlü **Latching Röle** (`Omron G9KA-1A-E` veya `Hongfa HFE20-1`, kontak direnci $R_{on} \le 1.5\text{ m}\Omega$) kapalıdır.
   - 16 A sürekli akımda güç kaybı: $P_{loss} = I^2 R_{on} = 16^2 \times 0.0015 = 0.384\text{ W}$! (Isınma neredeyse sıfır, soğutucu gerekmez, bobin sürekli enerji çekmez!)
2. **Arıza/Ark Tespit Edildiğinde Kesme Dizisi ($t = 0\text{ ms}$):**
   - **$t = 0.0\text{ ms}$:** MCU paralel bağlı `BTA41-800BRG` TRIAC'ı opto-izole `MOC3023M` üzerinden ateşler (anlık geçiş akımını üzerine alır).
   - **$t = 0.5\text{ ms}$:** Latching röle "RESET" bobinine 12 V / 15 ms darbe verilir. Röle kontakları ~4–6 ms içinde **sıfır ark (arcless)** ile ayrılır çünkü kontak uçlarındaki gerilim TRIAC tarafından ~1.2 V'ta kenetlenmiştir.
   - **$t = 8.0\text{ ms}$:** MCU TRIAC kapı sinyalini keser. TRIAC bir sonraki doğal akım sıfır-geçişinde (en fazla 10 ms içinde, ortalama 5 ms) kendiliğinden söner.
   - **$t = 12\text{–}18\text{ ms}$:** Devre tam galvanik izolasyonla (>3 mm hava aralığı, >4 kV dayanım) ve kontak aşınması olmadan kesilmiştir!
   - **Donanımsal Güvenlik Yedeği:** MCU kilitlense bile harici pencere watchdog (`TPS3823`) ve seri bağlı standart termal-manyetik sigorta elemanı kısa devre anında (6 kA kesme kapasitesi) fiziksel korumayı garanti eder.

---

## 4. 4-Katmanlı PCB Yığını ve IEC 60664-1 İzolasyon Kuralları

| Katman | Görev | Bakır Kalınlığı | Notlar |
|---|---|---|---|
| **L1 (Top)** | Yüksek gerilim bara (L/N) + MCU/AFE sinyal yönlendirme | 2 oz (70 µm) | 16 A güç izi min. 4.5 mm genişlik (+ alt katman dikişli via) |
| **L2 (Inner 1)** | SELV Dijital/Analog GND düzlemi (HV tarafı TAMAMEN BOŞ) | 1 oz (35 µm) | HV-SELV sınırında kesintisiz 7.0 mm bakırsız bölge |
| **L3 (Inner 2)** | +3.3V_DIG, +3.3V_ANA, +12V_ISO güç adaları | 1 oz (35 µm) | Analog ve dijital 3.3V ferrit boncukla (`BLM18PG121`) ayrılır |
| **L4 (Bottom)** | Yüksek gerilim paralel bara + termal pedler + izole SMPS | 2 oz (70 µm) | 2 oz çift katman ile toplam 140 µm kesit, ΔT < 18 °C @ 16 A |

- **Reinforced Isolation (Güçlendirilmiş İzolasyon):** 230 Vrms CAT III, Kirlilik Derecesi 2 (PD2), Malzeme Grubu IIIa (FR-4 CTI ≥ 400):
  - Minimum Hava Aralığı (Clearance): **5.5 mm** → Tasarımda **7.0 mm** uygulandı.
  - Minimum Yüzeysel Kaçak Mesafesi (Creepage): **6.4 mm** → PCB üzerinde **2.0 mm frezeli hava yarığı (milled air slot)** ile efektif creepage > 10 mm'ye çıkarıldı.
- **EMC / EMI Koruması:** Girişte `MOV-14D431K` (430 V varistör) + ortak mod şoku + X2 100 nF kapasitör ile IEC 61000-4-5 (2 kV/4 kV Surge) ve CISPR 32 Sınıf B uyumluluğu hedeflenir.

---

## 5. Güç Bütçesi ve Termal Analiz

| Alt Sistem | Voltaj | Ortalama Akım | Güç (W) |
|---|---|---|---|
| ESP32-S3 (Wi-Fi aktif + Dual-Core 240 MHz) | 3.3 V | 145 mA | 0.48 W |
| Analog Ön Uç (AMC1301 + 2× OPA2376 + ZCD) | 3.3 V / 5 V | 28 mA | 0.11 W |
| OLED Ekran + Durum LED'leri | 3.3 V | 22 mA | 0.07 W |
| İzole AC-DC SMPS Kaybı (η = %78) | 230 V AC | — | 0.19 W |
| Latching Röle İletim Kaybı @ 16 A ($1.5\text{ m}\Omega$) | — | 16 A AC | 0.38 W |
| PCB Bakır İz & Klemens Kaybı @ 16 A (~4 mΩ) | — | 16 A AC | 1.02 W |
| **TOPLAM SÜREKLİ ISI YÜKÜ (@ 16 A Tam Yük)** | | | **2.25 W** |

2-modül DIN kutu yüzey alanı (~180 cm²) için doğal konveksiyon ısıl direnci $R_{\theta JA} \approx 14\ ^\circ\text{C/W}$ olduğundan, 16 A tam yükte dahi kutu içi sıcaklık artışı yalnızca $\Delta T \approx 2.25 \times 14 = 31.5\ ^\circ\text{C}$ (25 °C ortamda 56.5 °C < 85 °C endüstriyel limit) seviyesinde kalır.
