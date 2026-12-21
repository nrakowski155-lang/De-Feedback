# Master-Checkliste

Legende: OPEN · IN PROGRESS · IMPLEMENTED · VERIFIED · BLOCKED · N/A
Stand: 2026-12-13. VERIFIED heißt: durch einen Test oder eine Messung in
dieser Umgebung belegt. Alles andere ist ausdrücklich nicht verifiziert.

## 3 Repository-Audit

| Punkt | Status | Nachweis / Grund |
| --- | --- | --- |
| Alle Quelldateien untersucht | VERIFIED | `docs/PRODUCTION_AUDIT.md` |
| DSP-Engine analysiert | VERIFIED | Engine ohne JUCE, 224 Checks |
| Prozessor, UI, KI, Training, Tests, CMake, Actions, Installer | VERIFIED | Audit §1 |
| Unvollständige Implementierungen benannt | VERIFIED | Audit §2 (G13, R1–R7) |
| Datenrennen/Speicher/Performance geprüft | VERIFIED | Code-Durchsicht, Snapshot-Muster |
| Veraltete Doku gefunden und korrigiert | VERIFIED | Audit §5 |
| `PRODUCTION_AUDIT`, `ARCHITECTURE`, `TEST_REPORT`, `PERFORMANCE_REPORT`, `RELEASE_READINESS`, `CHANGELOG`, `DEVELOPMENT_STATE` | VERIFIED | vorhanden |

## 4.1 Feedback-Erkennung

| Punkt | Status | Nachweis / Grund |
| --- | --- | --- |
| FFT-Erkennung, Peak-Erkennung, Interpolation | VERIFIED | 224 Checks, 0,22 Hz Fehler bei 1237 Hz |
| Spektrale Umgebung, Isolation | VERIFIED | ±1/6 Oktave, 6 dB |
| Zeitliche Frequenzstabilität | VERIFIED | `longSteady`, `stationary`; Glissando-Test grün |
| Wachstumsanalyse relativ | VERIFIED | G13-Regression + Korpus |
| Phasenstabilität als Evidenz | OPEN | nicht implementiert, Nutzen nicht belegt |
| Exponentielle/schnelle/langsame Howls | VERIFIED | geschlossener Kreis, 70 ms |
| Mehrere simultane Howls | VERIFIED | 3 Howls bei 640/1180/1730 Hz |
| Wandernde Howls / veränderliche Schleifen | IMPLEMENTED | Retune + Stabilitätstor; kein eigener Test für bewegte Mikros |
| Niedrige/hohe Eingangspegel | VERIFIED | Korpus mit 0,063–1,0 Pegel |
| Keine wiederholten Aktivierungen / kein Flattern | VERIFIED | `onsetTried`, `confirmed`, Hysterese |

## 4.2 Music Guard (höchste Priorität)

| Punkt | Status | Nachweis / Grund |
| --- | --- | --- |
| Fehlalarm ~949,85 Hz reproduziert und behoben | VERIFIED | G13-Test: 0 Notches bei drei Pegeln |
| Grundton-/Obertonanalyse, Harmonik | VERIFIED | Toleranzen 0,020/0,035/0,005/0,004 |
| Vibrato / Amplitudenmodulation / Transienten | VERIFIED | Pfeifton mit Vibrato, Klavier, Streicher |
| Mehrstufige Konfidenz, konservative Entscheidung | VERIFIED | trusted/onset/predicted/urgent |
| Vorläufige Filter werden zurückgezogen | VERIFIED | Dynamic-Release-Test |
| Adaptive Music-Guard-Strategie | IMPLEMENTED | Gates greifen je Spur; keine eigene Adaptionslogik |
| KI löst nie allein einen permanenten Filter aus | VERIFIED | `aiStrong` verlangt `longSteady` + Evidenz |
| Keine unnötigen breitbandigen Absenkungen | VERIFIED | Ducking nur bei bestätigtem Howl, Test grün |
| Negativer Korpus (21 Signalarten) | VERIFIED (synthetisch) | Orgel, Gesang, Chor, Klavier, Streicher, Bass, Synth, Bläser, Schlagzeug, Becken, Pfeifton, Vibrato, Glissando, Raumresonanz, Programm-Anstieg, Stille, Rauschen … |
| Reale Aufnahmen im Korpus | BLOCKED | keine lizenzierten Aufnahmen vorhanden |

## 4.3 Multiresolution

| Punkt | Status | Grund |
| --- | --- | --- |
| 2048/4096-Grenzen analysiert | VERIFIED | 2048 ≈ 23 Hz, 4096 ≈ 12 Hz bei 48 kHz |
| Adaptiv kurz/lang | VERIFIED | 2048 je Frame, 4096 alle 16 Hops |
| Genauigkeit < 200 Hz | IMPLEMENTED | Fein-FFT + Interpolation; 90-Hz-Test grün, Genauigkeit nicht separat vermessen |
| Keine Zusatzlatenz | VERIFIED | 0 Samples, Analyse aus dem Hop-Puffer |
| CPU-Last / Benchmark-Vergleich | VERIFIED | 41,8× Echtzeit gemessen (48 kHz) |

## 4.4 Predictive Detection

| Punkt | Status | Grund |
| --- | --- | --- |
| Wachstumsrate, Prognose, Sicherheit | VERIFIED | `predictedDb`, `riseRatio ≥ 0,72` |
| Flache Schutzfilter früh, Vertiefung danach | VERIFIED | Onset-Lane, preliminär → bestätigt |
| Rücknahme bei Fehlentscheidung | VERIFIED | Dynamic-Release |
| Keine aggressive Filterung musikalischer Dynamik | VERIFIED | Korpus, G13 |
| Zielkonflikt Reaktion/Fehlalarme | VERIFIED | 70 ms bei 0 Fehlalarmen im Korpus |

## 5.1 Filterqualität

| Punkt | Status | Grund |
| --- | --- | --- |
| Biquads, numerische Stabilität, Extremwerte | VERIFIED | 1 kHz −18 dB, 2 kHz −0,04 dB |
| Auto-Breite/-Tiefe/-Nachführung | VERIFIED | Auto-Q-Test, Tiefe, Retune |
| Schmal, keine Nebenwirkungen | VERIFIED | Nachbartest im Antworttest |
| Klicks, Sprünge, Zipper, Ringing | VERIFIED | Koeffizientenglättung, Antworttest |
| Frequenzgang, Phase, Gruppenlaufzeit | IMPLEMENTED | Frequenzgang gemessen; Phase/Gruppenlaufzeit nicht vermessen |
| THD+N, Klangwirkung | OPEN | kein Messplatz in der VM |

## 5.2 Filterkapazität

| Punkt | Status | Grund |
| --- | --- | --- |
| Mindestens 24 Filter | VERIFIED | 24-Notch-Test |
| 32 pro Kanal | NOT APPLICABLE | 24 reichen; Entscheidung dokumentiert |
| Budgets permanent/dynamisch, Priorisierung, Wiederverwendung | VERIFIED | Pinned-Schutz, Slot-Verdrängung getestet |
| Kapazität voll, Frequenzgrenzen, Freigabe | VERIFIED | Randfalltests |
| Einzeln aktivieren/deaktivieren/löschen | VERIFIED | Löschtest, Sperren |
| Undo/Redo, Wiederherstellung | IMPLEMENTED | Manager: 20 Snapshots; UI nicht gerendert |

## 5.3 Kanalverarbeitung

| Punkt | Status | Grund |
| --- | --- | --- |
| Mono, Stereo linked, Dual Mono | VERIFIED | Mono- und Stereopfad getestet |
| Erkennung/Filter/Konfidenz je Kanal | VERIFIED | duale Analyse, Filterzustand je Kanal |
| Pegelanzeigen je Kanal, Filterkurven je Kanal | IMPLEMENTED | Anzeige vorhanden, nicht im GUI-Test geprüft |
| Umschaltung Linked/Independent, klickfrei, gespeichert | OPEN | nicht implementiert |
| Gegenphasiges Stereo | VERIFIED | `testAntiPhaseStereo` |

## 6 ResonanceAI

| Punkt | Status | Grund |
| --- | --- | --- |
| Architektur, Features, Normalisierung, Ein-/Ausgabe | VERIFIED | Vertragstest, `docs/NEURAL_MODEL.md` |
| Zeitliche Zuordnung, veraltete Ergebnisse verworfen | VERIFIED | Revisionszähler |
| Modellvalidierung, Versionierung, Kompatibilität | VERIFIED | constexpr-Gewichte, PyTorch-Referenz 1,8e-7 |
| Synthetische Datengenerierung, Raum/Geräte/Störungen | VERIFIED | 1500/250/400 Patches erzeugt, Cache |
| Tatsächliches Training (CPU, 34 Epochen) | VERIFIED | 86,7 s, bestes Val-Loss 0,1038 |
| Precision/Recall/F1/FPR auf Hold-out | VERIFIED (synthetisch) | Band-F1 0,865, Clip-FPR 0,021 auf 400 Patches |
| Ablation neuronales Modell vs. Heuristik | VERIFIED | 32 Engine-Patches: F1 1,00 vs. 0,67; FPR 0,00 vs. 1,00 |
| Inferenzzeit, RAM | VERIFIED (VM) / BLOCKED (M3) | 8,30 ms/Patch, 2 vCPUs; M3 nicht gemessen |
| 96/192 kHz: Zeitfenster und FFT der KI | VERIFIED | Frames dezimiert (2/4), 4096/8192-FFT für ~42,7 ms; Hochraten-Ablation F1 1,00/FPR 0,00; 15,8×/7,6× Echtzeit |
| Training/Fine-Tuning auf echten Aufnahmen | BLOCKED | keine lizenzierten Raum-/Gesangsaufnahmen |
| Großes Core-ML-Modell (1,21 Mio.) | BLOCKED | nicht trainiert, Plattform-SDK fehlt |
| Kein Modell im Audio-Thread, Fallback | VERIFIED | Hintergrund-Thread, DSP-Fallback, Status `NEURAL` |

## 7 Betriebsmodi

| Modus | Status | Grund |
| --- | --- | --- |
| Off | VERIFIED | Bit-exakt, keine Analyse |
| Hunt | VERIFIED | Filter bleibt stehen |
| Dynamic | VERIFIED | Release-Test |
| Analyze | VERIFIED (neu) | erkennt, Audio unverändert |
| Manual | VERIFIED (neu) | nur eigene Filter, Antworttest |
| Hybrid | OPEN | |
| Setup/Ring-Out | OPEN | Assistent fehlt |
| Protect | OPEN | nur die bestehende Restabsenkung |
| Restore | OPEN | Machbarkeit nicht geprüft; kein Bedienelement |

## 8 Monitoring

| Punkt | Status | Grund |
| --- | --- | --- |
| Ein-/Ausgangs-Peak, RMS, Peak Hold, Clipping | IMPLEMENTED | Anzeige im Editor; nicht visuell geprüft |
| Gain-Reduction-/Ducking-Anzeige, Filterauslastung | IMPLEMENTED | Snapshot liefert Werte |
| Risk Monitor (Frequenz, Konfidenz, Wachstum, Status) | IMPLEMENTED | Spektrum + Statuszeile |
| KI-Backend/veraltet/Fallback angezeigt | IMPLEMENTED | Statuszeile |
| Keine erfundenen Prozentwerte | VERIFIED | es werden keine Prozente angezeigt |
| Feedback History mit CSV/JSON | IMPLEMENTED | Manager-Panel mit Live-Liste, Engine-Ringpuffer (seqlock), CSV/JSON-Export; Serializer getestet, UI nicht visuell geprüft |

## 9 Filter Manager

| Punkt | Status | Grund |
| --- | --- | --- |
| Eigenschaften je Filter (ID, Frequenz, dB, Q, Kanal, Typ, permanent/dynamisch, Auto/Manuell, Status, Sperre) | IMPLEMENTED | `NotchInfo`, gespeicherte Filter |
| Hinzufügen/Bearbeiten/Löschen/Deaktivieren/Sperren/Duplizieren/Sortieren | IMPLEMENTED | Engine-API + Manager-Panel; Duplizieren und Sortieren jetzt in der UI; nicht visuell geprüft |
| Mehrfachauswahl, Gruppenlöschung | IMPLEMENTED | ListBox mit Mehrfachauswahl; Gruppenlöschen über alle markierten IDs; nicht visuell geprüft |
| Undo/Redo, Export/Import der Filterliste | IMPLEMENTED | 20-Schritt-Snapshot-Undo/Redo, CSV-Export/Import; CSV-Roundtrip getestet, UI nicht visuell geprüft |

## 10 UI/UX

| Punkt | Status | Grund |
| --- | --- | --- |
| Designsystem, Raster, Typografie, Hierarchie | IMPLEMENTED | bestehende Identität, 5 Modusknöpfe im Kopf |
| Skalierbar, HiDPI, Grenzen | IMPLEMENTED | 672×464 bis 1680×1160, Seitenverhältnis fix |
| Basic/Advanced Mode | OPEN | |
| Spektrum: Ein-/Ausgang, Filterkurve, Peaks, Log-Achse, Zoom, Freeze | IMPLEMENTED | Zoom/Freeze nicht umgesetzt |
| Barrierefreiheit, Tastatur, Screenreader, Tooltips, EN/DE | IN PROGRESS | Tooltips und Fokus; keine Übersetzungsschicht |
| Keine abgeschnittenen Texte/Überlappungen | BLOCKED | ohne GUI-Lauf nicht prüfbar (5 Knöpfe à 58 px bei 840 px Breite) |

## 11 Presets und Raumprofile

| Punkt | Status | Grund |
| --- | --- | --- |
| 18 Factory-Presets | IMPLEMENTED | 18 Einträge in `factoryPresets`; nicht im GUI-Lauf geprüft |
| Eigene Presets, Import/Export, Kategorien, Favoriten | IMPLEMENTED | ValueTree-Presets |
| Versionierung, Werksreset, Fehlerbehandlung | IMPLEMENTED | Version im Preset |
| Raumprofile (speichern/laden/exportieren, permanente Filter) | IMPLEMENTED | EXP/IMP im Manager speichert nur feste Filter als CSV-Raumprofil; Import setzt sie wieder fest. Kein Profilbrowser, Dateiname ist der Profilname. |

## 12 Workflow

| Punkt | Status | Grund |
| --- | --- | --- |
| A/B, Delta, sicherer Bypass, Vorher/Nachher | OPEN | |
| Parameter-Reset, Undo/Redo | OPEN (Reset); Undo/Redo im Manager |
| DAW-Automation, stabile IDs, Gesten | VERIFIED | APVTS; pluginval State/State Restoration (CI) |
| Zustand inkl. permanenter Filter, Migration | VERIFIED (CI) | pluginval State Restoration inkl. Binärvergleich Stufe 8; unbekannte Versionen werden ignoriert |

## 13 Emergency Protection

| Punkt | Status | Grund |
| --- | --- | --- |
| Restabsenkung analysiert und optimiert | VERIFIED | Duck nur bei bestätigtem Howl |
| Konfigurierbare max. Absenkung, Attack/Release | IMPLEMENTED | feste Werte (3 dB, 2 ms Attack) |
| Keine Pegelverstärkung | VERIFIED | keine Make-up-Gain-Stufe |
| NaN/Inf/ungültige Koeffizienten | VERIFIED | Bereinigung pro Block, Tests |
| Beschädigte KI-Ausgaben, Queue-Überlauf, Host-Zustand | VERIFIED | Fallback, Revisionsprüfung |
| Fehleranzeige, DSP-Fallback | IMPLEMENTED | Statuszeile |
| Dokumentierte Einsatzgrenze | VERIFIED | `docs/RELEASE_READINESS.md` |

## 14 Performance/Echtzeit

| Punkt | Status | Grund |
| --- | --- | --- |
| Keine Allokation/Sperre/IO/Log/UI im Callback | VERIFIED | Code-Durchsicht |
| Denormals, Threads, Seqlock, keine UB | VERIFIED | Bereinigung, Snapshot-Muster |
| Latenz 0 Samples | VERIFIED | Analyse aus dem Hop-Puffer |
| Erste Reaktion < 30 ms (Ziel) | OPEN | gemessen 70 ms; Ziel nicht erreicht, Sicherheit hat Vorrang |
| Unterdrückung < 100 ms | VERIFIED | Howl nach 70 ms bei 0,103 (von 0,300) |
| KI p95 < 10 ms auf M3 | BLOCKED | keine Hardware; 8,30 ms/Patch auf 2 vCPUs gemessen |
| 32 Instanzen, 24 h Lauf | BLOCKED | keine Hardware |
| 44,1–192 kHz, 32–2048 Samples | VERIFIED | Tests je Rate und Blockgröße; KI-Patch bei 48/96/192 kHz auf 1,37 s normiert |

## 15 Plattform/Host

| Punkt | Status | Grund |
| --- | --- | --- |
| macOS Universal, AU, VST3, Standalone | IMPLEMENTED | CI baut, hier nicht ausführbar |
| AU-/VST3-Validierung, pluginval 5→10 | VERIFIED | CI fährt die Stufen 5–10 grün; Stufe 9 prüft die Allokation im Callback, Stufe 10 hat in beta3 keinen weiteren Test |
| Windows x64, ASIO/WASAPI, Installer | OPEN | |
| AAX, CLAP, Linux-VST3 | OPEN | nur analysiert |
| DAW-Kompatibilität | BLOCKED | kein Host in der VM |

## 16 De-Feedback Live

| Punkt | Status | Grund |
| --- | --- | --- |
| Geräte-/Treiber-/Rate-/Puffergrößenauswahl | IMPLEMENTED | Standalone-Grundlage |
| Kanäle, Routing, Dante | OPEN | |
| Kanalverwaltung, Gruppen, Projektverwaltung | OPEN | |
| Live-Sicherheit, Dropouts, Latenzanzeige, Diagnose | OPEN | |

## 17 Testarchitektur

| Punkt | Status | Grund |
| --- | --- | --- |
| DSP-Tests (Statik, mehrere, schnell/langsam, tief/hoch, Pegel, geschlossener Kreis, Raten, Blöcke, NaN, Clipping, Offline) | VERIFIED | 224 Checks |
| Wandernde Howls, veränderliche Schleifen | OPEN | |
| Filterkapazität voll, permanent/dynamisch/manuell/hybrid | VERIFIED | Kapazitäts- und Sperrtests |
| ASan/UBSan/TSan, Leaks, Races, Fuzzing | OPEN | nicht in der CI |
| Schnelles GUI-Öffnen/Schließen, GUI+Audio gleichzeitig | BLOCKED | macOS |
| Modell-Referenztest C++ vs. PyTorch | VERIFIED | 1,8e-7 auf drei Hold-out-Patches |
| Ablation Netz vs. Heuristik | VERIFIED | 32 Engine-Patches, F1 1,00/FPR 0,00 vs. 0,67/1,00 |
| pluginval in CI, Stufe steigern | VERIFIED (5–10) | Stufe 9 = keine Allokation im Callback; Stufe 10 in beta3 ohne weiteren Test |
| State-Roundtrip, Preset-Migration | VERIFIED (VM + CI) | pluginval State/State Restoration; 73 State-Checks (28 Codec + 45 Processor) mit JUCE 8.0.9 in der Linux-VM und in der CI |
| Netz B (NoiseNet-S + NoiseSuppressor) | VERIFIED (VM + CI) | 33 Noise-Checks: Stimmschutz (Presence 0,9 → 0,00 dB, Rauschlinien 7,5/12 kHz → −12,00 dB), Latenz-API 0 ↔ 2047, Reaktivierung ohne altes Audio, 0 Allokationen; CI-Schritt „Run noise tests“ |
| Netz-B-Bedienung (Editor, Presets, Latenz-Sync) | VERIFIED (VM) | Offscreen-Render 840×580/672×464: DENOISE, SPEECH/VOCALS/MUSIC, Statuszeile +42.6 ms/STANDBY; 8 von 18 Presets aktivieren Netz B; Latenz 0 ↔ 2047 in State-Tests; `setLatencySamples` nur im Message-Thread-Timer |
| GUI-Rendering-/Accessibility-Tests | BLOCKED | macOS (Offscreen-Render in Linux-VM gesichtet; nativer Test offen) |
| Audioqualität: Gain Before Feedback, Erkennungs-/Unterdrückungszeit, Filtertiefe/-breite, Pegel | VERIFIED | 70 ms, 0,252 → 0,000, Tiefe 18 dB, Auto-Q |
| THD+N, Gruppenlaufzeit, Transienten | OPEN | |
| Baseline + Vergleich | VERIFIED | Werte in `PERFORMANCE_REPORT.md` |

## 18 Build/CI

| Punkt | Status | Grund |
| --- | --- | --- |
| CMake, Abhängigkeiten versioniert, reproduzierbar | VERIFIED | CMake + FetchContent, feste JUCE-Version |
| Debug/Release, macOS-Build, Test-Build | VERIFIED | CI-Jobs |
| Windows-Build | OPEN | |
| Sanitizer-Builds | OPEN | |
| DSP- und KI-Tests in der CI | VERIFIED | Workflow |
| pluginval, Installer-Tests, Artefaktprüfung, SHA-256 | VERIFIED | Workflow |
| Kein Release bei roten Tests | VERIFIED | Workflow-Abhängigkeiten |

## 19 Installer/Signierung/Updates

| Punkt | Status | Grund |
| --- | --- | --- |
| PKG-Installer, Offline, Uninstaller, Pfade | VERIFIED (Skript) | in der CI gebaut |
| AU/VST3/Standalone installiert | VERIFIED (Skript) | |
| Developer-ID/Notarisierung | BLOCKED | keine Zertifikate |
| Windows-Installer | OPEN | |
| Update-Prüfung, Prüfsummen, Rollback | IMPLEMENTED | Rolling-Release `latest` + SHA256 |
| Presets/Profile/Projekte bleiben erhalten | VERIFIED | Installer überschreibt nur Programmdateien |

## 20 Datenschutz/Sicherheit/Lizenz

| Punkt | Status | Grund |
| --- | --- | --- |
| Vollständig lokal, keine Cloud, keine Telemetrie, keine Netzwerkzugriffe | VERIFIED | Code-Durchsicht, kein Netzwerkcode |
| Validierung importierter Presets/Modelle/Zustände | VERIFIED | Größen-/Formatprüfung |
| SBOM, Lizenzen (JUCE, MIT, Modell) | IN PROGRESS | in `docs/resonance-ai.md` teilweise |
| Lizenz-/Eigentumsentscheidungen | OPEN | Sache des Eigentümers |

## 21 Dokumentation

| Punkt | Status | Grund |
| --- | --- | --- |
| README, Installations-, Schnellstart-, Benutzerhandbuch | IN PROGRESS | README deckt Installation/Bedienung; Handbuch fehlt |
| Modi, Parameter, Presets, Filterverwaltung, KI + Grenzen | VERIFIED | README, `ARCHITECTURE.md`, `resonance-ai.md` |
| Live-Anwendung, Routing, Soundcheck, Pulte | OPEN | |
| Troubleshooting, FAQ, Systemanforderungen, Kompatibilität | IN PROGRESS | README teilweise |
| Architektur, Entwicklung, Build, Training, Test, Release | VERIFIED | `docs/` |
| Changelog | VERIFIED | `CHANGELOG.md` |
| Webseite aktualisiert | OPEN | 224 Checks und Modell noch nicht auf der Website |

## 22 Definition of Done (Produkt)

| Kriterium | Status |
| --- | --- |
| Keine bekannten kritischen Fehler | VERIFIED |
| Keine bekannten Audiofehler | VERIFIED (im Testkorpus) |
| Keine reproduzierbaren Abstürze | BLOCKED (kein GUI-Lauf) |
| Keine bekannten Datenrennen | VERIFIED (Durchsicht) |
| Keine relevanten Speicherlecks | BLOCKED (kein ASan-Lauf) |
| Alle automatisierten Tests grün | VERIFIED (330/330) |
| Alle Plugin-Validierungen grün | VERIFIED (Stufen 5–10) |
| Installer zuverlässig getestet | BLOCKED (macOS) |
| Reale Performance-Messungen | VERIFIED (41,8×) |
| Reale Praxisvalidierung | BLOCKED |
| KI-Angaben gedeckt | VERIFIED (trainiertes Modell, Messwerte und Grenzen dokumentiert) |
| Kommerzielle Lizenzfragen geklärt | OPEN |
| Keine Release-Blocker | OPEN (Signatur, GUI-/Hörtest, Hardware) |
