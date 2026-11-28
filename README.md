<div align="center">

<img src="assets/logo.png" alt="notbas logo" width="128" />

# notbas

**Sanal Mikrofon Olmadan Gerçek Zamanlı Windows Ses & Bas Stüdyosu**

[![License: MIT](https://img.shields.io/badge/License-MIT-6366F1.svg)](LICENSE)
[![Platform: Windows 10/11 x64](https://img.shields.io/badge/Platform-Windows%2010%2F11%20x64-0EA5E9.svg)](#-kurulum)
[![Download](https://img.shields.io/badge/İndir-NotBas__Kurulum.exe-10B981.svg)](https://github.com/notemov/notbas/releases/latest/download/NotBas_Kurulum.exe)

![notbas v2 Arayüz Önizleme](assets/preview.png)

</div>

---

## 🚀 Tek Tıkla Kurulum

1. **[NotBas_Kurulum.exe (Son Sürüm)](https://github.com/notemov/notbas/releases/latest/download/NotBas_Kurulum.exe)** dosyasını indirin ve çalıştırın.
2. **"✓ Kur ve Başlat"** butonuna tıklayın (tek seferlik yönetici izni sonrası program `C:\Program Files\NotBas` konumuna kurulur, Masaüstü / Başlat Menüsü kısayolu oluşturulur, varsayılan mikrofonunuz bağlanır ve `notbas` açılır).
3. Discord, Steam, OBS veya oyunlarda giriş aygıtı olarak **kendi normal mikrofonunuzu** kullanmaya devam edin.

> **Discord İpucu:** Eğer Discord açıkken efekt duyulmazsa (`notbas` üst kartında sarı uyarı görünürse), Discord > **Ses ve Görüntü** ayarlarında Giriş Profilini **Özel** yapıp **Sistem Ses Girişi İşlemeyi Atla**'yı ve **Krisp**'i kapatın, en alttan **Ses Alt Sistemi → `Standard`** seçip Discord'u yeniden başlatın.

---

## ✨ Özellikler

- **Sanal Mikrofon / VB-Cable Yok:** Harici sanal kablo kurmadan Windows ses motoru içinde gerçek mikrofonunuzu doğrudan işler.
- **Gerçek Uygulama Deneyimi:** Tek dosya kurulum sihirbazı, Windows **Program Ekle/Kaldır** desteği, Masaüstü & Başlat Menüsü kısayolları ve **Windows açılışında sistem tepsisinde otomatik başlatma**.
- **8 Gerçek Zamanlı Efekt:** `Gain (0–50x)`, `Bass Boost (+0–30 dB)`, `Distortion`, `Clipping`, `Limiter`, `Noise Gate`, `Delay (Yankı)`, `EQ Telsiz Efekti`.
- **Global Kısayol (`F6`) & Hazır Modlar:** Oyun içindeyken tek tuşla efekt aç/kapat ve özel profil kaydetme.

---

## 🛠️ Kaynak Koddan Derleme

Gereksinim: **Visual Studio 2022** (MSVC x64 + Windows 10/11 SDK)

```bat
build.bat
```

Derleme testleri:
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
│   ├── shared_state.h      # Ortak ses durumu & telemetri yapısı
│   ├── notbas_apo.cpp      # Windows Audio Engine gerçek zamanlı DSP motoru
│   ├── notbas_apo.def      # DLL export tanımları
│   ├── notbas_app.cpp      # GDI+ masaüstü arayüzü, sistem tepsisi ve bağlayıcı
│   ├── notbas_app.rc       # Uygulama ikonu, gömülü logo & VERSIONINFO
│   ├── notbas_setup.cpp    # Tek dosyalı kurulum / kaldırma sihirbazı
│   ├── notbas_setup.rc     # Kurulum gömülü kaynakları & VERSIONINFO
│   └── test_apo.cpp        # COM Aggregation, format & DSP birim testleri
├── assets/
│   ├── logo.png            # Tam notbas logosu
│   ├── logo_mark.png       # Pencere içi amblem
│   ├── notbas.ico          # Çoklu çözünürlüklü Windows uygulama ikonu
│   └── preview.png         # Uygulama arayüz önizlemesi
├── build.bat
├── NotBas_Baslat.bat
└── LICENSE                 # MIT Lisansı
```

---

## 📄 Lisans

Bu proje [MIT Lisansı](LICENSE) ile lisanslanmıştır. © 2026 [notemov](https://github.com/notemov)
