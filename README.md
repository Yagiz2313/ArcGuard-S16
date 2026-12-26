# ArcGuard AI — Yapay Zekalı Akıllı Sigorta (IEC 62606 AFDD), Tip-A RCD & 40 kHz Enerji Analizörü

**ArcGuard AI**, klasik otomatik sigortaların (MCB) ve kaçak akım rölelerinin (RCD) yakalayamadığı **seri ve paralel elektrik arklarını** milisaniyeler içinde tespit edip **ark-sız hibrit kesici** ile devreyi kesen, aynı zamanda **gevşek klemens ön-ark uyarıları** ve **NILM cihaz bazlı enerji analizi** sunan, 2-modül DIN rayı form faktörlü ticari ürün MVP paketidir.

---

## Paket İçeriği (Uçtan Uca Mühendislik & Startup MVP)

| Katman | Klasör / Dosyalar | Doğrulama Durumu |
|---|---|---|
| **Elektrik-Elektronik Donanım** | `hardware/HARDWARE_DESIGN.md`, `hardware/kicad/arcguard_ai.kicad_sch`, `hardware/kicad/arcguard_ai.net`, `hardware/enclosure/din_rail_2module_spec.md` | 4-katman PCB, CAT III 300V 7.0 mm izolasyon + 2 mm yarık |
| **SPICE AFE Devre Modeli** | `hardware/spice/afe_arc_filter.cir`, `hardware/spice/run_spice_validation.py` | **PASS** — 50 Hz bastırma **96.29 dB**, 31. harmonik **+0.006 dB** |
| **Üretim BOM & Maliyet** | `hardware/bom.csv` | 10k adet COGS **$23.25**, MSRP **$89** (%73.9 brüt marj) |
| **ESP32-S3 C++17 Firmware** | `firmware/platformio.ini`, `firmware/include/*`, `firmware/src/*` | **14 / 14 PASS** (`test_arcguard_iec62606`) — 0 sahte kesme |
| **Canlı HIL Web Kontrol Merkezi** | `web/server.js`, `web/public/*` | Derlenmiş C++17 DSP + Edge-AI çekirdeğini canlı çalıştırır |
| **Startup İş Planı** | `business/PRODUCT_STARTUP_PLAN.md` | Birim ekonomi, IEC 62606/CE/TSE sertifikasyon & GTM |

---

## Hızlı Çalıştırma ve Mühendislik Doğrulama Komutları

```bash
# 1. SPICE Analog Ön Uç (AFE) frekans tepkisi ve ADC dinamik aralık doğrulaması
npm run verify:spice

# 2. C++17 ESP32-S3 DSP + Edge-AI MLP + Hibrit Kesici IEC 62606 (14 senaryo) testi
npm run test:iec62606

# 3. Canlı Hardware-in-the-Loop (HIL) C++ motorunu derle ve kontrol merkezini başlat
npm run build:firmware
npm start
```

---

## Doğrulanmış IEC 62606 & IEC 61009 Test Sonuçları

| Test Senaryosu | Beklenen Standart | ArcGuard AI Sonucu | Durum |
|---|---|---|---|
| Normal Yükler (Kettle + Buzdolabı + SMPS) | 0 Sahte Kesme | Kesme Yok (`ArcP: 0.00`) | PASS |
| **TRIAC Faz Kontrollü Dimmer** | 0 Sahte Kesme | Kesme Yok (`Chs: 0.00`) | PASS |
| **Fırçalı Süpürge / Darbeli Matkap** | 0 Sahte Kesme | Kesme Yok (`Sh: 0.00`) | PASS |
| Gevşek Klemens (Ön-Ark) | Erken Uyarı (Kesmeden) | Kehribar Uyarı Aktif | PASS |
| **IEC 62606 Seri Ark — 2.5 A** | ≤ 1000 ms | **411.4 ms** | PASS |
| **IEC 62606 Seri Ark — 5.0 A** | ≤ 500 ms | **271.4 ms** | PASS |
| **IEC 62606 Seri Ark — 10.0 A** | ≤ 250 ms | **171.4 ms** | PASS |
| **IEC 62606 Paralel Ark — 42 A** | ≤ 120 ms | **51.4 ms** | PASS |
| **IEC 61009 Tip-A RCD — 38 mA** | ≤ 40 ms | **31.4 ms** | PASS |
| 268 V Aşırı Gerilim & 28 A Termal I²t | Güvenli Kesme | **91.4 ms / 651.4 ms** | PASS |
