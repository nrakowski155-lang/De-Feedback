# Release Readiness

Version 1.2.0, Kanal `latest` (Rolling-Release).

## Erfüllt

| Kriterium | Nachweis |
| --- | --- |
| DSP-Korpus ohne Fehler | 224 Checks, 0 Fehler |
| Netz B ohne Fehler | 33 Noise-Checks, 0 Fehler (Stimmschutz, Latenz-API, Reaktivierung, Allokation 0); CI führt `defb_noise_tests` aus |
| Bekannter Fehlalarm G13 | behoben, Regressionstest im Korpus |
| Geschlossener Kreis stabil | 0,000 vs. 0,252, Spitze nicht erhöht |
| Reaktion < 150 ms | 70 ms gemessen |
| Echtzeit-Regeln | Allokationstest im DSP-Korpus (22 Checks), Noise-Stufe (0 Allokationen), AudioProcessor-Stufe im State-Test und pluginval Stufe 9 (CI); keine Sperre im Callback |
| Zustand/Presets | pluginval State/State Restoration grün (CI), 18 Werkspresets (8 mit Netz B); 73 State-Checks (28 Codec + 45 AudioProcessor), 0 Fehler |
| Latenz-Sync | 0 ↔ 2047 Samples bei Modus-/dB-/Preset-Wechsel in `tests/state_test.cpp`; `processBlock` veröffentlicht nur lock-free, 25-ms-Message-Thread-Timer setzt `setLatencySamples` bei Änderung |
| GUI-Netz-B-Bedienung | Offscreen-Render in der Linux-VM (840×580, 672×464): DENOISE-Regler, SPEECH/VOCALS/MUSIC, Statuszeile mit +42,6 ms bzw. STANDBY |
| Neuronales Modell | trainiert, eingebettet, C++ = PyTorch (1,8e-7) |
| Modell-Ablation | F1 1,00 / FPR 0,00 auf 32 Engine-Patches (48 kHz) |
| KI bei 96/192 kHz | Patch 1,365 s und 42,7-ms-FFT normiert; F1 1,00 / FPR 0,00 auf 12 Patches je Rate |
| Filter Manager / Feedback History | implementiert; CSV-Roundtrip und History-Serializer getestet; GUI offscreen gerendert, nativer macOS-Test offen |
| Raumprofile | CSV-Dateien über EXP/IMP; keine Profilbibliothek |
| Installer/Uninstaller | vorhanden, in der CI gebaut (macOS) |

## Blocker (extern)

| Blocker | Wirkung | Nötig |
| --- | --- | --- |
| Kein macOS/Xcode in dieser Arbeitsumgebung | GUI-Test und Hörtest nicht ausgeführt; CI fährt Build, auval und pluginval 5–10 grün | macOS-Runner für den GUI-/Hörtest |
| Keine Zertifikate | keine Developer-ID-Signatur, keine Notarisierung | Apple-Zertifikat + Zugangsdaten |
| Keine Raumaufnahmen | Modell nur synthetisch validiert, keine Feld-FPR | lizenzierte Aufnahmen + Hold-out je Raum |
| Keine M3-Messung | Inferenz p95 auf Zielhardware unbekannt | M3/Mac-Runner |
| Kein Windows-Build | Windows-Installer, ASIO/WASAPI ungeprüft | Windows-Runner |

## Bewertung

Technisch release-fähig für den DSP-Kern und die macOS-Pipeline, **nicht**
als kommerziell freigegebenes Produkt: Signaturen, GUI-/Hörtest und reale
Praxisdaten fehlen. De-Feedback ist kein alleiniger Gehör- oder
Lautsprecherschutz.
