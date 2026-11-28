<div align="center">

# 🎙️ notbas

**Sanal Mikrofon Olmadan Gerçek Zamanlı Windows Ses & Bas Stüdyosu**

[![License: MIT](https://img.shields.io/badge/License-MIT-6366F1.svg)](LICENSE)
[![Platform: Windows 10/11 x64](https://img.shields.io/badge/Platform-Windows%2010%2F11%20x64-0EA5E9.svg)](#kurulum)
[![Language: C++](https://img.shields.io/badge/Language-Native%20C%2B%2B-10B981.svg)](#özellikler)

![notbas v2 Arayüz Önizleme](assets/preview.png)

</div>

---

## ✨ Özellikler

- **Sanal Mikrofon / VB-Cable Yok:** Harici sanal ses kablosu kurmaz; Windows ses motorunun kendi içinde gerçek mikrofonunuzu doğrudan gerçek zamanlı işler. Discord, oyunlar, OBS veya tarayıcılarda **normal mikrofonunuzu** seçili bırakmanız yeterlidir.
- **Sıfır Bağımlılık, Saf C++:** Python gerektirmez; tek tıkla kurulan native C++ masaüstü uygulaması ve yüksek performanslı gerçek zamanlı ses motoru.
- **8 Gerçek Zamanlı Ses Efekti:**
  - **Ses Seviyesi (Gain):** `0x – 50x` karesel ses güçlendirme
  - **Derin Bas (Bass Boost):** `110 Hz` low-shelf biquad filtre (`+0 – +30 dB`)
  - **Bozukluk (Distortion) & Kırılma (Clipping):** Yumuşak `tanh` doygunluk ve sert kırpma
  - **Limiter (Tavan):** Patlamaları önleyen tavan sınırlayıcı
  - **Noise Gate (Gürültü Kapısı):** Yumuşak atak/bırakma zarflı arka plan kesici
  - **Delay (Yankı):** Gecikme süresi & geri besleme kontrolü
  - **EQ Telsiz Efekti:** Polis / telsiz bandı frekans kesimi
- **Hazır Profiller + Özel Mod Kaydetme:** `Derin Bas`, `Ses Arttırma (Boost)`, `Kızarmış Mikrofon`, `Cinnet Modu (Earrape)`, `Telsiz / Polis`, `Yankılı Stüdyo` + kendi profillerinizi kaydetme.
- **Global Kısayol (`F6`) & Sistem Tepsisi:** Efektleri herhangi bir oyun içindeyken tek tuşla açıp kapatın. Pencereyi kapattığınızda sağ alt sistem tepsisinde arka planda çalışmaya devam eder.
- **Tek Tıkla Otomatik Kurulum (`NotBas_Kurulum.exe`):** Dosyaları `C:\Program Files\NotBas` altına kurar, Masaüstü / Başlat Menüsü kısayolu oluşturur, varsayılan mikrofona otomatik bağlanır ve Program Ekle/Kaldır üzerinden temiz kaldırma sunar.

---

## 🚀 Kurulum

### Seçenek 1 — Tek Dosya Kurulum (Önerilen)
1. [Releases](../../releases) sayfasından **`NotBas_Kurulum.exe`** dosyasını indirin ve çalıştırın.
2. **"✓ Kur ve Başlat"** butonuna tıklayın (tek seferlik yönetici izni sonrası dosyalar kurulur, mikrofonunuz otomatik bağlanır ve `notbas` açılır).
3. Discord, Steam, OBS veya oyunlarda giriş aygıtı olarak **kendi normal mikrofonunuzu** kullanmaya devam edin.

> **Discord İpucu:** Eğer Discord içindeyken ses değişmiyorsa ve `notbas` sarı uyarı gösteriyorsa Discord > **Ses ve Görüntü** ayarlarında Giriş Profilini **Özel** yapıp **Sistem Ses Girişi İşlemeyi Atla**'yı ve **Krisp**'i kapatın, en alttan **Ses Alt Sistemi → `Standard`** seçip Discord'u yeniden başlatın.

### Seçenek 2 — Kaynak Koddan Derleme
Gereksinim: **Visual Studio 2022** (veya Build Tools — MSVC x64 + Windows 10/11 SDK)

```bat
build.bat
```

Derleme sonunda kök dizinde şunlar oluşur:
- `NotBas_Kurulum.exe` — Tek dosyalı otomatik kurulum aracı
- `notbas.exe` — Masaüstü kontrol arayüzü
- `notbas_apo.dll` — Windows ses motoru eklentisi

Birim ve motor testlerini çalıştırmak için:
```bat
cd build
test_apo.exe
..\NotBas_Kurulum.exe --verify-pack
```

---

## 📁 Proje Yapısı

```text
notbas/
├── src/
│   ├── shared_state.h      # Bellek-eşlemeli ortak durum & telemetri yapısı
│   ├── notbas_apo.cpp      # Windows Audio Engine gerçek zamanlı DSP motoru
│   ├── notbas_apo.def      # DLL export tanımları
│   ├── notbas_app.cpp      # GDI+ masaüstü arayüzü, sistem tepsisi ve bağlayıcı
│   ├── notbas_setup.cpp    # Tek dosyalı kurulum / kaldırma sihirbazı
│   ├── notbas_setup.rc     # Gömülü kurulum kaynakları
│   └── test_apo.cpp        # COM Aggregation, format & DSP birim testleri
├── assets/
│   └── preview.png         # Uygulama arayüz önizlemesi
├── build.bat
├── NotBas_Baslat.bat
└── LICENSE                 # MIT Lisansı
```

---

## 📄 Lisans

Bu proje [MIT Lisansı](LICENSE) ile lisanslanmıştır. © 2026 [notemov](https://github.com/notemov)
