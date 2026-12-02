<div align="center">

<img src="assets/logo.png" alt="notbas logo" width="128" />

# notbas

**Sanal Mikrofon Olmadan Gerçek Zamanlı Windows Ses & Bas Stüdyosu**

[![License: MIT](https://img.shields.io/badge/License-MIT-6366F1.svg)](LICENSE)
[![Platform: Windows 10/11 x64](https://img.shields.io/badge/Platform-Windows%2010%2F11%20x64-0EA5E9.svg)](#-kurulum)
[![Download](https://img.shields.io/badge/İndir-NotBas__Kurulum.exe-10B981.svg)](https://github.com/notemov/notbas/releases/latest/download/NotBas_Kurulum.exe)
[![Build](https://github.com/notemov/notbas/actions/workflows/build.yml/badge.svg)](https://github.com/notemov/notbas/actions/workflows/build.yml)

![notbas v3 Arayüz Önizleme](assets/preview.png)

</div>

---

## 🚀 Tek Tıkla Kurulum

1. **[NotBas_Kurulum.exe (Son Sürüm)](https://github.com/notemov/notbas/releases/latest/download/NotBas_Kurulum.exe)** dosyasını indirin ve çalıştırın.
2. **"✓ Kur ve Başlat"** butonuna tıklayın (tek seferlik yönetici izni sonrası program `C:\Program Files\NotBas` konumuna kurulur, Masaüstü / Başlat Menüsü kısayolu oluşturulur, **bilgisayardaki tüm mikrofonlar otomatik bağlanır** ve `notbas` efektler açık şekilde başlar).
3. Discord, Steam, OBS veya oyunlarda giriş aygıtı olarak **kendi normal mikrofonunuzu** kullanmaya devam edin.

> **"Windows bilgisayarınızı korudu" mavi ekranı çıkarsa:** **Ek bilgi** → **Yine de çalıştır** deyin. Tarayıcı *"yaygın olarak indirilmiyor"* derse **Koru / Sakla** seçin. notbas ücretsiz ve açık kaynaklıdır; ücretli kod imzalama sertifikası olmadığı için Windows yeni sürümlerde bu uyarıyı gösterebilir. Dosya Microsoft Defender ile taranmış ve temizdir; kaynak kodun tamamı bu sayfadadır.
>
> **Bir sorun olursa:** `C:\ProgramData\NotBas\install_log.txt` dosyasını bir [Issue](https://github.com/notemov/notbas/issues) açarak ekleyin.

> **Discord İpucu:** Eğer Discord açıkken efekt duyulmazsa (`notbas` üst kartında sarı uyarı görünürse), Discord > **Ses ve Görüntü** ayarlarında Giriş Profilini **Özel** yapıp **Sistem Ses Girişi İşlemeyi Atla**'yı ve **Krisp**'i kapatın, en alttan **Ses Alt Sistemi → `Standard`** seçip Discord'u yeniden başlatın.

---

## ✨ Özellikler

- **Sanal Mikrofon / VB-Cable Yok:** Harici sanal kablo kurmadan Windows ses motoru içinde gerçek mikrofonunuzu doğrudan işler.
- **Gerçek Uygulama Deneyimi:** Tek dosya kurulum sihirbazı, Windows **Program Ekle/Kaldır** desteği, Masaüstü & Başlat Menüsü kısayolları ve **Windows açılışında sistem tepsisinde otomatik başlatma**.
- **10 Gerçek Zamanlı Efekt:** `Gain (0–50x)`, `Bass Boost (+0–30 dB)`, `Distortion`, `Clipping`, `Limiter`, `Noise Gate`, `Delay (Yankı)`, `EQ Telsiz Efekti` ve v3 ile gelen **`Ses Değiştirici (±12 yarım ton)`** ile **`Robot Ses`**.
- **11 Hazır Mod:** Temiz Ses, Derin Bas, Boost, Kızarmış Mikrofon, Cinnet Modu, Telsiz, Yankılı Stüdyo + yeni **Dev Sesi**, **Sincap Sesi**, **Robot Ses** ve **Şeytan Modu**.
- **Global Kısayol (`F6`) & Özel Profiller:** Oyun içindeyken tek tuşla efekt aç/kapat; aç/kapat yumuşak geçişlidir (tık sesi yok).
- **Canlı Telemetri:** Giriş/çıkış seviyesi, motor sürümü ve DSP yükü arayüzde anlık görünür; eski motor tespit edilirse uyarı verir.
- **Otomatik Güncelleme Bildirimi:** Yeni sürüm çıktığında başlıkta "⬆ mevcut" butonu belirir.

## 🆕 v3'te Neler Değişti?

**Yeni ses motoru (`src/notbas_dsp.h`)**
- Tüm parametreler örnek bazında yumuşatılır: slider oynatırken veya mod değiştirirken **cızırtı / tık sesi yok**.
- **Anti-aliasing (ADAA) distortion:** dijital "kumlanma" yaklaşık **8 dB daha az**.
- Limiter artık zincirin en sonunda, örnek-doğru (sample-accurate) **tavan** olarak çalışır; delay geri beslemesi dahil hiçbir koşulda eşiği aşmaz.
- Histerezisli & hold süreli noise gate, sönümlü (damped) delay, 2. derece telsiz band-geçiren filtresi.
- NaN / Inf / denormal koruması; 44.1 – 192 kHz ve 8 kanala kadar her format.
- Tüm efektler açıkken bile **tek çekirdeğin ~%1'i** (48 kHz stereo).

**Uygulama**
- Mikrofona bağlama / kaldırma artık **arka planda** yapılır: pencere donmaz, ilerleme animasyonu gösterilir.
- **Yüksek DPI** desteği (125% / 150% / 200% ekranlarda keskin arayüz).
- Slider üzerinde **fare tekerleği = ince ayar**, **çift tık / sağ tık = varsayılana dön**.
- Kaldırma işlemi tüm mikrofonları tek seferde temizler ve Windows ses koruma ayarını **orijinal haline geri yükler**.

**Kurulum**
- Kurulum arka planda çalışır, mevcut sürümü algılar ve **"Yükselt"** moduna geçer; ayarlarınız korunur.
- Program Ekle/Kaldır'da doğru sürüm ve boyut bilgisi.

---

## 🛠️ Kaynak Koddan Derleme

Gereksinim: **Visual Studio 2022** veya **Build Tools 2022** (MSVC x64 + Windows 10/11 SDK). `build.bat` derleyiciyi `vswhere` ile otomatik bulur.

```bat
build.bat          :: derle
build.bat test     :: derle + 71 kontrollük motor/DSP test paketini çalıştır
```

Ek kurulum paketi testleri:
```bat
NotBas_Kurulum.exe --verify-pack
```

Her `push` işleminde GitHub Actions projeyi derler ve test paketini çalıştırır.

---

## 📁 Proje Yapısı

```text
notbas/
├── src/
│   ├── version.h           # Tek sürüm kaynağı (uygulama, motor, kurulum, VERSIONINFO)
│   ├── shared_state.h      # Ortak ses durumu & telemetri yapısı (v3, v2 ile ikili uyumlu)
│   ├── notbas_dsp.h        # Gerçek zamanlı DSP zinciri (pitch, robot, ADAA, limiter...)
│   ├── notbas_apo.cpp      # Windows Audio Processing Object (COM) — DSP zincirini barındırır
│   ├── notbas_apo.def      # DLL export tanımları
│   ├── notbas_app.cpp      # GDI+ masaüstü arayüzü, sistem tepsisi ve bağlayıcı
│   ├── notbas_app.rc       # Uygulama ikonu, gömülü logo & VERSIONINFO
│   ├── notbas_setup.cpp    # Tek dosyalı kurulum / kaldırma sihirbazı
│   ├── notbas_setup.rc     # Kurulum gömülü kaynakları & VERSIONINFO
│   └── test_apo.cpp        # COM sözleşmesi, APOProcess entegrasyonu, DSP kalite & performans testleri
├── assets/
│   ├── logo.png            # Tam notbas logosu
│   ├── logo_mark.png       # Pencere içi amblem
│   ├── notbas.ico          # Çoklu çözünürlüklü Windows uygulama ikonu
│   └── preview.png         # Uygulama arayüz önizlemesi
├── .github/workflows/build.yml   # CI: derleme + test
├── build.bat
├── NotBas_Baslat.bat
└── LICENSE                 # MIT Lisansı
```

---

## 📄 Lisans

Bu proje [MIT Lisansı](LICENSE) ile lisanslanmıştır. © 2026 [notemov](https://github.com/notemov)
