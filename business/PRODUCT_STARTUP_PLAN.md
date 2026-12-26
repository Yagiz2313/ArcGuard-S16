# ArcGuard S16 — Ürünleşme, Maliyet ve Sertifikasyon Planı

## 1. Hedeflenen Problem ve Pazar Boşluğu
Konut ve işyeri elektrik yangınlarının önemli bir kısmı gevşek priz/buat klemensleri, mobilya altında ezilen kablolar ve yalıtım aşınmasından doğan elektrik arklarından kaynaklanır.
- **Klasik MCB (Otomatik Sigorta):** Yalnızca kısa devre ve uzun süreli aşırı akımda (16 A üzeri) açar. 3–8 A seviyesindeki seri elektrik arkını normal yük gibi görür ve devreyi kesmez.
- **Klasik RCD (Kaçak Akım Rölesi):** Yalnızca faz-toprak kaçağını algılar. Seri ark ve faz-nötr paralel arkında $I_L = I_N$ olduğundan tepki vermez.
- **Mevcut AFDD Ürünleri (Siemens 5SV6 / Schneider Acti9 iARC):** Adet fiyatı **180–260 €** bandındadır; bulut/pano izleme, cihaz bazlı yük ayrıştırma ve gevşek klemens ön uyarısı sunmazlar.

**ArcGuard S16 Yaklaşımı:**
Tek bir 2-modül DIN gövdesinde **AFDD (IEC 62606) + Tip-A RCD + Hibrit Ark-Sız Kesici + 40 kHz Enerji Analizörü** özelliklerini **$89 hedef satış fiyatıyla** birleştirir.

---

## 2. Birim Ekonomi (Unit Economics) & BOM Maliyet Analizi

| Üretim Hacmi | Donanım + PCB + Kutu + Test COGS | Önerilen Satış Fiyatı (MSRP) | Brüt Donanım Marjı |
|---|---|---|---|
| **Prototip / Pilot (100 adet)** | **$46.79** (~1.640 TL) | $119 (Pilot B2B) | %60.7 |
| **Seri 1. Faz (1.000 adet)** | **$32.79** (~1.150 TL) | $99 (Perakende) | %66.9 |
| **Ölçekli Üretim (10.000 adet)** | **$23.25** (~815 TL) | $89 (Perakende) / $65 (Toptan) | **%73.9** (Perakende) |

### Tekrarlayan Gelir Modeli (Hardware + SaaS)
- **Temel Paket (Ücretsiz — Cihazla Ömür Boyu Dahil):** Yerel/bulut ark kesme, anlık mobil bildirim, günlük tüketim, uzaktan aç/kapa.
- **ArcGuard Pro / Filo SaaS ($4.99/ay konut veya $19/pano/ay KOBİ-Fabrika):**
  - Gevşek klemens & yalıtım bozulması **30 gün önceden kestirimci yangın uyarısı**
  - NILM cihaz bazlı tüketim + EPDK 3 zamanlı tarife optimizasyonu
  - Sigorta şirketleri için **Kara Kutu (Black-Box) Adli Dalga Formu Raporu** (PDF/API)
  - Çoklu şube/pano SCADA & MQTT/REST API entegrasyonu

---

## 3. Sertifikasyon & Uyumluluk Yol Haritası (Türkiye & AB Pazarı)

| Aşama | Standart / Test | Tahmini Süre | Tahmini Bütçe | Strateji |
|---|---|---|---|---|
| **Faz 1** | Ön-EMC (Pre-Compliance) + Hi-Pot 4kV + Ark Enjeksiyon Lab | 1–2 Ay | $3.500 | Üniversite / Teknopark EMC lab + yerel ark test düzeneği |
| **Faz 2** | CE — LVD (EN 60664-1) & EMC (EN 61000-6-1/3, RED Wi-Fi) | 2–3 Ay | $12.000 | Ön-sertifikalı ESP32-S3 modülü ile RF test maliyeti %60 düşer |
| **Faz 3** | **IEC 62606 (AFDD)** & **IEC 61009-1 (RCBO)** Tip Testi | 3–5 Ay | $28.000–$45.000 | Akredite laboratuvar (TSE / VDE / TÜV Rheinland); TÜBİTAK 1512/1507 hibe destekli |

> **Startup Hızlandırma Kısayolu (Go-To-Market v1):** İlk 6 ayda sertifikasyon maliyetini $12K seviyesinde tutmak için cihazın v1 sürümü mevcut MCB sigortanın arkasına seri bağlanan **"Akıllı Ark İzleme + Hibrit Kesme & Enerji Analizörü" (CE LVD/EMC/RED)** olarak B2B pilotlara çıkabilir; gelir + TÜBİTAK/yatırım ile IEC 62606 tam tip onayı tamamlanır.

---

## 4. Go-To-Market (İlk 1.000 Müşteri Stratejisi)
1. **Sigorta Şirketleri (B2B2C Kanalı):** Konut ve KOBİ yangın poliçelerinde ArcGuard S16 takılı binalara **%15–20 prim indirimi** sunularak cihaz maliyetinin 1.5 yılda geri dönmesi hedeflenir.
2. **Yüksek Riskli KOBİ'ler & Tarihi Yapılar:** Fırınlar, tekstil atölyeleri, veri/sunucu odaları, güneş enerjisi (PV) dağıtım panoları, EV şarj devreleri (yüksek sürekli akımda gevşeyen klemensler).
3. **Elektrik Müteahhitleri & Akıllı Ev Projeleri:** Yeni lüks konut projelerinde standart pano opsiyonu ("Yangın Korumalı Akıllı Pano").
