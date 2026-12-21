# Changelog

## Unreleased

### Behoben
* **Noise-Stufe in der Oberfläche und am Host (2026-12-21):**
  * `SliderAttachment` (JUCE 8) überschreibt `textFromValueFunction`; die
    kompakte Anzeige wird jetzt danach installiert. Vorher zeigten WIDTH,
    ATTACK, RELEASE, LOW und HIGH Rohwerte wie „24.0000038“ oder „1000.0007324“.
  * UTF-8-Literal „·“ in `drawText` wird über `String::fromUTF8` gesetzt;
    vorher erschien „Â·“ in Untertitel und Spektrum-Hinweis.
  * Beim Moduswechsel Hunt → Analyze → Hunt wurde der STFT-Puffer der
    Noise-Stufe nicht geleert; die Stufe setzt ihn jetzt beim Ein-/Ausstieg
    zurück und liefert kein altes Audio.
  * Das Pegel-Gate der Noise-Stufe nutzte den Bandpegel; Nachbarbänder einer
    schmalbandigen Rauschlinie bekamen fast 0 dB, und die 3-Band-Glättung
    verdünnte die Absenkung (7,5 kHz → −9 dB, 12 kHz → −6 dB statt −12 dB).
    Das Gate nutzt jetzt den lautesten Bin des Frames: 7,5 und 12 kHz →
    −12,00 dB. Der DENOISE-Parameter hat 1-dB-Schritte, damit Anzeige und
    Audio-Wert übereinstimmen; der AI-Worker und die Engine nutzen dieselbe
    Regel `Engine::isNoiseStageActive(Parameters)`.
* **Sample-Rate-Lücke von ResonanceNet-S:** Bei 96/192 kHz schrumpfte das
  64-Frame-Fenster auf ein Drittel bzw. ein Viertel der Trainingszeit. Die
  Engine dezimiert AI-Frames jetzt (1/2/4) und nutzt eine rate-abhängige
  AI-FFT (2048/4096/8192). Patch-Fenster 1,365 s und FFT ~42,7 ms bleiben
  konstant; Hochraten-Ablation F1 1,00/FPR 0,00, 15,8×/7,6× Echtzeit.

### Hinzugefügt
* **Netz B – NoiseNet-S und hybrider NoiseSuppressor (2026-12-21):** Ein
  trainiertes, eingebettetes Netz (104 609 Parameter, C++ = PyTorch 2,38e-7)
  erkennt je Band, ob eine gewollte Quelle vorhanden ist; die neue DSP-Stufe
  (`Source/dsp/NoiseSuppressor`) senkt nur Bänder ohne Quelle mit geglätteten
  Band-Gains ab, inklusive klassischem Fallback ohne KI-Maske. Modi
  Speech/Vocals/Music mit weicher Stimmschutz-Kurve
  (`(1 − clamp(presence/Schwelle, 0, 1))²`; Schwellen Speech 0,85 / Vocals
  0,50 / Music 0,25), 0 dB Bypass (0 Samples Latenz), aktiv 2047 Samples
  Latenz. Plugin-Parameter `noiseReduction`/`noiseMode`, Worker-Aufruf und
  Latenzmeldung ergänzt.
* **Netz B im Editor und in den Presets (2026-12-21):** 7. Hauptregler
  **DENOISE** (0–24 dB, „OFF“ bei 0), Tasten **SPEECH / VOCALS / MUSIC** in der
  unteren Reihe, Statuszeile über dem Footer mit dB, Modus und wirksamer
  Latenz („DENOISE 18 dB SPEECH +42.6 ms · -6.2 dB NN“ bzw. „STANDBY“),
  Tooltips und Untertitel „NOISE AI“. Die Live-Absenkung mit NN/DSP-Kennzeichnung
  integriert den parallelen Editor-Commit `ad05366` auf `main`. Acht der 18
  Werkspresets aktivieren Netz B (Studio
  Dynamic 12/Vocals, Speech 12/Speech, Full Band 6/Music, Choir & Ensemble
  6/Music, Worship 6/Music, Conference 12/Speech, Podcast Studio 18/Speech,
  Singer-Songwriter 9/Vocals); die übrigen bleiben bei 0 dB/Speech.
* **Latenz-Synchronisation zur Laufzeit:** `Engine::isNoiseStageActive()` und
  `getNoiseLatencySamples()` liefern 0 außer in Hunt/Dynamic mit Reduktion
  > 0,05 dB. Das Plugin setzt die Latenz in `prepareToPlay()`; ändert sie sich
  zur Laufzeit (Modus, Reduktion, Preset, Host-State), veröffentlicht
  `processBlock()` sie nur lock-free und ein 25-ms-Timer auf dem Message-Thread
  ruft `setLatencySamples()` bei Änderung – kein Host-Aufruf im Audio-Callback.
  Der AI-Worker läuft für Netz B nur bei aktiver Stufe.
* `tests/noise_test.cpp` um Stimmschutz-, Latenz-API- und
  Reaktivierungs-Checks erweitert (33 Checks); `tests/state_test.cpp` prüft
  Latenz 0 ↔ 2047, alle 18 Presets und die neuen Parameter im Roundtrip
  (73 Checks: 28 Codec + 45 AudioProcessor). Die macOS-CI führt jetzt auch
  `defb_noise_tests` aus (Schritt „Run noise tests“).
* **Closed-Loop-Simulator** (`training/simulator.py`): rekursive
  Rückkopplungsschleife über Raumimpulsantworten, 6 Raumtypen, Mikrofonbewegung,
  8 Störgeräusche, Sprache/Gesang/Musik.
* **Trainingswerkzeuge** `training/train_noise.py` (mit `--resume`) und
  `training/optimize_noise.py` (Pruning-/INT8-Studie).
* **Projektdokumente:** `AI_ARCHITECTURE.md`, `TRAINING_GUIDE.md`,
  `DATASET_LICENSES.md`, `BENCHMARKS.md`, `DEVELOPMENT_PROGRESS.md`,
  `MODEL_REGISTRY.md`, `LIVE_TEST_PLAN.md`.
* **Host-State-Roundtrip-Test** (`tests/state_test.cpp`, CMake-Ziel
  `defb_state_tests`): Parameter, Preset-Index und gespeicherte feste Filter
  werden gespeichert, verändert und wieder geladen; fremde oder unlesbare
  Zustände bleiben wirkungslos. 28 Codec-Checks und 45 Checks gegen den echten
  `DeFeedbackAudioProcessor` (zusammen 73) laufen lokal in der Linux-VM mit
  JUCE 8.0.9 und in der macOS-CI.
* **Filter Manager** im neuen MANAGER-Panel: Liste mit ID, Frequenz, Tiefe,
  Q und Typ, Mehrfachauswahl, Duplizieren, Sperren, Gruppenlöschen,
  Sortieren, CSV-Import/Export und 20-Schritt-Undo/Redo.
* **Raumprofile**: EXP/IMP im Manager speichert die festen Filter als CSV;
  der Dateiname ist der Profilname, der Import setzt die Filter wieder fest.
* **Feedback History**: Erkennungen, Onset-Cuts, Releases, manuelle Edits,
  Sperren, CLEAR und Restore werden mit Engine-Zeit aufgezeichnet. Export als
  CSV oder JSON; Live-Ansicht im Manager-Panel.
* Tests für Hochrate, Patch-Fenster, History-Serialisierung,
  Filter-CSV-Roundtrip, Phantom-Release und Manager-Geometrie; Gesamtzahl
  damals 202 Checks. Das Inferenz-Timing misst CPU-Zeit statt Wanduhr, damit
  Lastspitzen des CI-Runners den 10-ms-Gate nicht fälschlich auslösen.
* **Echtzeit-Allokationstest:** Der DSP-Korpus misst jetzt den globalen
  Allokator während `process()`, mit Positivkontrolle. 44,1/48/96 kHz, alle
  pluginval-Blockgrößen 64–1024, ein manueller Filter, ein Host-State-Restore
  und ein aktiver Auto-Notch kommen ohne Allokation aus; 22 neue Checks,
  Gesamtzahl 224. Die AudioProcessor-Stufe prüft dasselbe am echten
  `processBlock`, pluginval Stufe 9 am gebauten VST3.
* pluginval 2.0.0-beta3 prüft die VST3 in der CI schrittweise auf Stufe 5–10;
  auval und die Installer-Tests bleiben grün.

### Geändert
* `restoreNotches` erhält jetzt die gespeicherten Sperr-/Manuell-Flags, damit
  Undo und Import den Filterzustand exakt wiederherstellen.
* Dokumentation auf 224 Checks und den neuen Manager-Stand aktualisiert.
* `AudioParameterBool` durch zweistufige `AudioParameterChoice`-Parameter
  ersetzt: Ein roher Host-Wert wie 0,81 wird jetzt auf 0/1 geschnappt und
  besteht die State-Restoration auf Stufe 8.

## 1.2.0 — 2026-12-12

### Behoben
* Fehlalarm G13: musikalische Resonanzen (u. a. 967,75 Hz im Demo-Material)
  werden nicht mehr als Feedback bestätigt. Neue Tore: Frequenzstabilität
  (`longSteady`, `stationary`), relative Wachstumsbewertung, Isolation
  ±1/6 Oktave, Mindesthistorie.
* Glissando, gehaltener Ton unter dem Programm und Pfeifton mit Vibrato lösen
  keinen Filter mehr aus.
* Gegenphasige Stereo-Signale werden erkannt (Analyse je Kanal, binweises
  Maximum statt Mono-Summe).
* Start-Transient des Streams wird nicht mehr als Wachstum gedeutet
  (Warm-up von ~53 ms).

### Hinzugefügt
* **ResonanceNet-S**: echtes, trainiertes kausales CNN+GRU mit 104 609
  Parametern, als float32 in `Source/ai/NeuralWeights.h` eingebettet und in
  C++ (`NeuralMaskModel.cpp`) ausgeführt. Kein Core ML nötig, offline, ohne
  zusätzliche Latenz. Hold-out (400 synthetische Patches): Band-F1 0,865,
  Clip-FPR 0,021; Ablation im DSP-Pfad: F1 1,00/FPR 0,00 gegen 0,67/1,00 der
  Heuristik. C++-Inferenz = PyTorch bis 1,8e-7, 8,30 ms/Patch auf 2 vCPUs.
* Reproduzierbare Trainingspipeline `training/train_neural.py` inklusive
  synthetischem Datensatz, harten Negativen, Cache, Metriken und Export.
* 18 Werkspresets statt fünf (u. a. Chor, Gitarre, Drums, Klavier, Bläser,
  Streicher, Worship, Theater, Konferenz, Podcast, Ring-Out).
* `docs/NEURAL_MODEL.md` mit Architektur, Trainingsdaten, Messwerten,
  Integration, Reproduktion und Grenzen.
* Betriebsmodi **Analyze** (erkennen und anzeigen, Audio unverändert) und
  **Manual** (nur eigene Filter, keine Erkennung). Bestehende Parameterwerte
  0–2 bleiben gültig.
* Negativer Testkorpus (Orgel, Gesang, Klavier, Streicher, Glissando, Vibrato,
  Raumresonanz, Programm-Anstieg, gehaltener Ton, Stille, Rauschen).
* Robustheitstests für 44,1–192 kHz, Blockgrößen 1–2048, NaN/Inf, Stille.
* Dokumentation: `docs/PRODUCTION_AUDIT.md`, `docs/MASTER_CHECKLIST.md`,
  `docs/ARCHITECTURE.md`, `docs/TEST_REPORT.md`, `docs/PERFORMANCE_REPORT.md`,
  `docs/RELEASE_READINESS.md`, `docs/DEVELOPMENT_STATE.md`.

### Geändert
* Modellwahl: installiertes Core ML → eingebettetes ResonanceNet-S →
  Built-in-Heuristik. Die Statuszeile zeigt `NEURAL`, `CORE ML` oder `BUILTIN`.
* KI-Evidenz kann eine Entscheidung beschleunigen, aber nicht mehr allein
  auslösen (`aiStrong` verlangt Stabilität und Evidenz).
* Rechenbudget: 31,4× Echtzeit (vorher ~45×) durch die zweite FFT-Stufe.

## 1.1.0
* Welle 1: LOCK/feste Filter, manuelle Filter, Zustandsspeicherung, 24 Filter,
  Q 8–80, Presets, EQ-Kurve, Tooltips.
