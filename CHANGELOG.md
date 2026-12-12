# Changelog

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
* KI-Evidenz kann eine Entscheidung beschleunigen, aber nicht mehr allein
  auslösen (`aiStrong` verlangt Stabilität und Evidenz).
* Rechenbudget: 31,4× Echtzeit (vorher ~45×) durch die zweite FFT-Stufe.

## 1.1.0
* Welle 1: LOCK/feste Filter, manuelle Filter, Zustandsspeicherung, 24 Filter,
  Q 8–80, Presets, EQ-Kurve, Tooltips.
