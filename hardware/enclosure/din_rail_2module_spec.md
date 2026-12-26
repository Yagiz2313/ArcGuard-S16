# ArcGuard S16 — Mekanik ve 2-Modül DIN Rayı Kutu Tasarımı (IEC 60715)

- **Standart Form Faktörü:** 2-Modül (2TE) DIN 43880 / EN 60715 (35 mm şapka rayına tırnaklı montaj)
- **Dış Boyutlar:** Genişlik **36.0 mm** × Yükseklik **90.0 mm** × Derinlik **66.0 mm** (standart ev/endüstriyel sigorta panolarına 1:1 uyumlu, mevcut sigorta kutusunu değiştirmeden tak-çalıştır!)
- **Kutu Malzemesi:** Alev yürütmez polikarbonat (PC), **UL94 V-0** (850 °C kızgın tel testi / IEC 60695-2-11 uyumlu)
- **Koruma Sınıfı:** Ön panel IP40, klemens bölgeleri IP20 (parmak temas korumalı yükselen kelepçeli pirinç klemensler, 1.5–10 mm² bakır kablo uyumu, 2.0 N·m sıkma torku)
- **Ön Yüz Ergonomisi:**
  1. **0.91" Monokrom OLED Ekran:** Gerçek zamanlı `230.4V | 4.8A | 1.1kW` ve kesme durumunda arıza kodu (`TRIP: SERI ARK 9ms`) gösterir.
  2. **RGB Işık Borusu (Lightpipe):** Yeşil (Güvenli), Kehribar Yanıp Sönen (Gevşek Klemens / Erken Uyarı), Kırmızı Sabit (Ark/Kaçak Kesmesi).
  3. **Mekanik/Elektronik Test & Reset Butonu (IEC 62606 §9.16 Zorunlu):** Tek basışta dahili ark/RCD kendini test etme devresini tetikler; 3 saniye basılı tutunca BLE eşleştirme moduna geçer.
  4. **Manuel Kesici Mandal:** Bakım anında fiziksel kilitleme (LOTO uyumlu).
- **Anten Yerleşimi:** ESP32-S3 PCB anteni, metal DIN rayı ve 230 V bakır baralardan en uzak nokta olan **üst-ön pencere** içine konumlandırılmıştır (>15 mm metal temizlik mesafesi; pano kapağı kapalıyken dahi -68 dBm Wi-Fi RSSI hedeflenir).
