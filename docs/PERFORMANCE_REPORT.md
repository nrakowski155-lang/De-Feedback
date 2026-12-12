# Performance Report

## Messung

Umgebung: Linux-VM, g++ 12, `-O2`, ein Kern, 48 kHz, Stereo, Block 512,
acht Sekunden Material mit drei aktiven Notches (Demo-Material mit Howls).

| Messgröße | Wert |
| --- | --- |
| Rechenzeit für 8 s Audio | 0,25 s |
| Echtzeitfaktor | **31,4×** |
| Zusätzliche Latenz im Live-Pfad | 0 Samples |
| Erste Schutzreaktion (geschlossener Kreis im Test) | **70 ms** |
| Loop-Pegel mit Plugin | 0,000 (ohne 0,252) |
| Spitze im geschlossenen Kreis | 1,06 (ohne Plugin 1,07) |
| Notch-Kapazität | 24 |

Der Wert liegt unter dem früheren (~45×), weil pro Kanal ein zweites
Analysespektrum und alle 16 Hops eine Fein-FFT laufen. Das ist der bewusste
Tausch: Fehlalarme kosten mehr als CPU.

## Echtzeitregeln (geprüft durch Code-Durchsicht)

* Keine Allokation, keine Sperre, keine Datei-/Netz-/Log-Operation im
  Audio-Callback.
* KI-Inferenz nur im Hintergrund-Thread; das Ergebnis kommt als Snapshot mit
  Revisionszähler (veraltete Ergebnisse werden verworfen).
* Denormals: Filterzustände werden über die Koeffizienten gedämpft; die
  NaN/Inf-Bereinigung läuft pro Block.

## Nicht gemessen

Apple Silicon (M-Serie), 32 parallele Instanzen, 24-Stunden-Lauf, Core-ML/p95
Inferenz. Dafür fehlt macOS-Hardware. Keine erfundenen Werte.
