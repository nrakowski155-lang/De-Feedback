# Performance Report

## Messung

Umgebung: Linux-VM, g++ 13.3, `-O2`, ein Kern, 48 kHz, Stereo, Block 512,
acht Sekunden Material mit drei aktiven Notches (Demo-Material mit Howls).

| Messgröße | Wert |
| --- | --- |
| Rechenzeit für 8 s Audio | 0,19 s |
| Echtzeitfaktor | **41,8×** |
| Zusätzliche Latenz im Live-Pfad | 0 Samples |
| Erste Schutzreaktion (geschlossener Kreis im Test) | **70 ms** |
| Loop-Pegel mit Plugin | 0,000 (ohne 0,252) |
| Spitze im geschlossenen Kreis | 1,06 (ohne Plugin 1,07) |
| Notch-Kapazität | 24 |
| ResonanceNet-S Inferenz | **8,30 ms/Patch** (1 Thread, 2 vCPUs) |
| Modellparameter / Gewichte | 104 609 / ca. 0,42 MB float32 |
| AI-Analyse 96 kHz | **15,8× Echtzeit** (2 vCPUs, 4096-FFT) |
| AI-Analyse 192 kHz | **7,6× Echtzeit** (2 vCPUs, 8192-FFT) |

Der Wert liegt unter dem früheren (~45×), weil pro Kanal ein zweites
Analysespektrum und regelmäßig eine Fein-FFT laufen. Das ist der bewusste
Tausch: Fehlalarme kosten mehr als CPU. Die Modell-Inferenz läuft im
AI-Worker, nicht im Audio-Callback, und wird bei 85 ms Patch-Intervall nur
etwa alle 10 Blöcke fällig.

## Echtzeitregeln (geprüft durch Code-Durchsicht)

* Keine Allokation, keine Sperre, keine Datei-/Netz-/Log-Operation im
  Audio-Callback.
* KI-Inferenz nur im Hintergrund-Thread; das Ergebnis kommt als Snapshot mit
  Revisionszähler (veraltete Ergebnisse werden verworfen).
* Denormals: Filterzustände werden über die Koeffizienten gedämpft; die
  NaN/Inf-Bereinigung läuft pro Block.

## Nicht gemessen

Apple Silicon (M-Serie), 32 parallele Instanzen, 24-Stunden-Lauf, Core ML und
p95/p99 über lange Läufe. Die 8,30 ms sind ein Mittel über 50 Aufrufe auf
einem 2-Kern-VM-Prozessor, kein p95 auf Zielhardware. Dafür fehlt macOS.
Keine erfundenen Werte.
