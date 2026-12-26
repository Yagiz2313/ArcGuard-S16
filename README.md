# ArcGuard S16 — Ark Koruma Rölesi (IEC 62606 AFDD), Tip-A RCD ve 40 kHz Enerji Analizörü

**ArcGuard S16**, klasik otomatik sigortaların (MCB) ve kaçak akım rölelerinin (RCD) algılayamadığı **seri ve paralel elektrik arklarını** milisaniyeler içinde kesen, gevşek klemens ön-arklarını erken bildiren ve tek akım trafosu üzerinden yük ayrıştırması (NILM) yapan **2-modül (36 mm) DIN rayı** koruma cihazı projesidir.

## Proje Yapısı

| Katman | Dosyalar | Özet |
|---|---|---|
| **Donanım Tasarımı** | `hardware/HARDWARE_DESIGN.md`, `hardware/kicad/arcguard_s16.kicad_sch`, `hardware/kicad/arcguard_s16.net`, `hardware/enclosure/din_rail_2module_spec.md` | 4 katman PCB, CAT III 300V 7.0 mm hava + 2 mm yarık, hibrit TRIAC + 40 A latching röle |
| **SPICE AFE Modeli** | `hardware/spice/afe_arc_filter.cir`, `hardware/spice/run_spice_validation.py` | LF LPF `8495 Hz`, HF ark bandı `2.39–18.04 kHz`, 50 Hz bastırma `96.29 dB` |
| **Malzeme Listesi** | `hardware/bom.csv` | Gerçek üretici parça kodları, 100 / 1k / 10k birim maliyet hesabı (`$23.25` @ 10k) |
| **ESP32-S3 Firmware (C++17)** | `firmware/platformio.ini`, `firmware/include/*`, `firmware/src/*` | 40 kHz DMA, 1.–31. harmonik DFT, 512-nokta FFT, ark sınıflandırıcı, NILM ve hibrit kesici |
| **İzleme & Test Paneli** | `web/server.js`, `web/public/*` | Derlenmiş C++17 motorunu canlı çalıştıran 40 kHz osiloskop, arıza testi ve olay kayıt arayüzü |
| **Ürün & Maliyet Planı** | `business/PRODUCT_STARTUP_PLAN.md` | Birim ekonomi, IEC 62606 / CE / TSE test takvimi ve pazara çıkış planı |

## Kurulum ve Doğrulama

```bash
# 1. SPICE analog ön uç frekans tepkisi ve ADC dinamik aralık kontrolü
npm run verify:spice

# 2. C++17 DSP + koruma yazılımı IEC 62606 / IEC 61009 test paketi (14 senaryo)
npm run test:iec62606

# 3. Canlı test motorunu derle ve izleme panelini başlat
npm run build:firmware
npm start
```

## IEC 62606 & IEC 61009 Test Sonuçları

| Senaryo | Standart Eşiği | Ölçülen | Sonuç |
|---|---|---|---|
| Normal Yükler (Kettle + Buzdolabı + SMPS) | Hatalı kesme yok | Kesme yok | Geçti |
| TRIAC Faz Kontrollü Dimmer | Hatalı kesme yok | Kesme yok | Geçti |
| Fırçalı Elektrikli Süpürge / Matkap | Hatalı kesme yok | Kesme yok | Geçti |
| Gevşek Klemens (Aralıklı Ön-Ark) | Kesmeden erken uyarı | Uyarı aktif | Geçti |
| Seri Ark 2.5 A | ≤ 1000 ms | 411.4 ms | Geçti |
| Seri Ark 5.0 A | ≤ 500 ms | 271.4 ms | Geçti |
| Seri Ark 10.0 A | ≤ 250 ms | 171.4 ms | Geçti |
| Paralel Faz-Nötr Ark 42 A | ≤ 120 ms | 51.4 ms | Geçti |
| Tip-A Toprak Kaçağı 38 mA | ≤ 40 ms | 31.4 ms | Geçti |
| 268 V Aşırı Gerilim / 28 A Termal I²t | Kontrollü kesme | 91.4 ms / 651.4 ms | Geçti |
