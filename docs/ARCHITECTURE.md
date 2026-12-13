# Architektur

## Schichten

```
Host / Standalone
   │
   ├── PluginProcessor  (JUCE, Parameter, Zustand, Snapshot-Anzeige)
   │        │  setParameters (struct, POD)      getSnapshot (lockfrei)
   │        │  64×256-Patch (Seqlock) ─► AI-Worker ─► Maske (SPSC)
   │        ▼                                   ▲
   └── defb::Engine (kein JUCE, reine C++20-DSP)
            ├── Analyse: 2048-FFT, 10,7 ms Hop, dual (L/R getrennt)
            ├── Bestätigung: 4096-FFT alle 2 Hops
            ├── AI-Eingang: Frame-Dezimierung 1/2/4, AI-FFT 2048/4096/8192
            ├── Tracker: bis 24 Spuren, Historie (Level, Frequenz, relative Steigung)
            ├── Entscheidung: Music Guard, Prädiktion, Onset, KI-Evidenz
            ├── Filter: 24 Biquads, geglättete Koeffizienten, Auto-Q/Tiefe
            ├── History: 256 Ereignisse, Seqlock, CSV/JSON-Export
            └── Schutz: breitbandige Restabsenkung, NaN/Inf-Bereinigung

AI-Worker (eigener Thread, nie im Audio-Callback)
   ├── ResonanceNet-S: Conv1d 2→16→16, GRU 32, zwei Köpfe
   │     Gewichte: Source/ai/NeuralWeights.h (constexpr, 104 609 float32)
   ├── optional: Core ML (großes CNN+GRU, 1,21 Mio.)
   └── Fallback: Built-in-Heuristik (Schmalbandigkeit + Wachstum)
```

## Datenfluss im Audio-Callback

1. Eingang kopieren, NaN/Inf bereinigen.
2. Hop-Puffer füllen; alle 256 Samples einen Analyseframe rechnen.
3. Spektrum je Kanal, binweises Maximum, fraktional-oktavischer Boden.
4. Peak-Liste (160 Peaks, 2,5 dB Schwelle), Harmonik- und Isolationstest.
5. Spuren nachführen; alle 2 Frames Fein-FFT zur Bestätigung.
6. Entscheidung je Spur (keine Allokation, keine Sperre).
7. Filter anwenden (Koeffizienten geglättet, Zustand je Kanal).
8. Snapshot veröffentlichen (Revision, lockfrei lesbar).
9. Parallel: Patch veröffentlichen, Netz im Worker rechnen, Maske
   zurückgeben; die Engine liest sie im nächsten Analyseframe. Bei 96/192 kHz
   wird der AI-Patch zeitlich dezimiert und mit einer längeren AI-FFT gebildet.

## UI-Daten

Das MANAGER-Panel liest dieselben Snapshots wie das Spektrum. Filteraktionen
laufen über die vorhandene Kommando-Queue, die History über einen zweiten
Seqlock. Export/Import und Undo/Redo arbeiten auf `SavedNotch`-Listen und
berühren den Audio-Thread nicht direkt. Die Geometrie liegt framework-frei in
`Source/ManagerLayout.h` und wird im DSP-Testtarget geprüft.

## Betriebsmodi

| Modus | Erkennung | Filter | Absenkung |
| --- | --- | --- | --- |
| Off | nein | keine | nein |
| Hunt | ja | ja, bleibt stehen | ja |
| Dynamic | ja | ja, wird freigegeben | ja |
| Analyze | ja | keine | nein |
| Manual | nein | nur manuelle Filter | nein |

`Off` und `Analyze` verändern das Audio nicht. `Manual` verarbeitet nur die
vom Nutzer gesetzten Filter.

## Entscheidungsregeln (Music Guard)

Eine Spur wird nur dann bestätigt, wenn alle zutreffen:

* `stationary`: Frequenzspreizung < 3,5 % über ≥ 12 Frames (kein Glissando).
* `longSteady`: Spreizung < 3 % über die lange Historie.
* nicht harmonisch: Grundton/Oberton-Muster der Peak-Liste (Toleranzen
  0,020 / 0,035 / 0,005 / 0,004).
* Isolation: Nachbarn ±1/6 Oktave mindestens 6 dB darunter.
* Pegel: relativ zum Programm (≥ −6 dB) und absolut ≥ −72 dBFS.
* Wachstum: relative Steigung gegen den Programmpegel, nicht absolut.
* KI: nur als Zusatz Evidenz, nie als alleinige Entscheidung.

Schnelle Wege: `urgent` (dominant, steigend, ~21 ms) und `predictedHit`
(Hochrechnung über 120 ms). Beide verlangen dieselben Stabilitäts- und
Harmoniktests.
