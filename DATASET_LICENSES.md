# Dataset Licenses

Stand: 2026-12-21.

## 1. Was im Repository tatsächlich verwendet wird

**Keine fremden Audiodateien.** Beide trainierten Netze (ResonanceNet-S und
NoiseNet-S) wurden ausschließlich auf synthetischen Daten trainiert, die von
Code in diesem Repository erzeugt werden:

| Quelle | Erzeugt durch | Lizenz |
| --- | --- | --- |
| 9-s-Programme, wachsende Resonanzen, harte Negative | `training/synthesize.py` | projektintern, keine Dritt-Relation |
| Geschlossene Rückkopplungsschleifen, Räume, RIR, Störgeräusche, Sprache/Gesang/Musik | `training/simulator.py` | projektintern, keine Dritt-Relation |
| Mischungen/Labels | `training/train_noise.py` | projektintern |

Damit entstehen aktuell **keine Attributions- oder Lizenzpflichten** aus
Trainingsdaten. Die erzeugten Gewichte (`Source/ai/NeuralWeights.h`,
`Source/ai/NoiseWeights.h`) sind eigene Trainingsergebnisse.

Die Lizenz des Plugins selbst (JUCE- und Projektlizenz) regelt `LICENSE` und
die JUCE-Lizenz; sie ist nicht Teil dieses Dokuments.

## 2. Kandidaten für reale Daten (nicht heruntergeladen, nicht enthalten)

Für einen belastbaren Feldeinsatz fehlen reale Raum-, Mikrofon-, Gesangs- und
Instrumentenaufnahmen. Diese öffentlichen Datensätze wurden als Kandidaten
geprüft. **Status: nur recherchiert, nicht in das Repository geladen.** Vor
einer Nutzung ist die Lizenz der konkreten Datei/Version erneut zu prüfen.

| Datensatz | Inhalt | Lizenz (Quelle) | Für kommerzielle Nutzung | Status |
| --- | --- | --- | --- | --- |
| MUSAN (OpenSLR 17) | Musik, Sprache, Rauschen | CC BY 4.0 (openslr.org/17) | ja, mit Attribution | Kandidat für Störgeräusche/Sprache |
| LibriSpeech (OpenSLR 12) | Englische Lesesprache | CC BY 4.0 (openslr.org/12) | ja, mit Attribution | Kandidat für Sprache |
| Slakh2100 | 2 100 synthetische Multitracks, 145 h | CC BY 4.0 (zenodo.org/records/4599666) | ja, mit Attribution | Kandidat für Musik/Instrumente |
| FSD50K | 51 197 Alltagssound-Clips | Pro Clip CC0/CC BY/CC BY-NC/CC Sampling+; Gesamtdatensatz CC BY 4.0 (zenodo.org/records/4060432) | nur der kommerziell bereinigte Teil (CC0/CC BY) | Kandidat; NC-Clips müssen gefiltert werden |
| ESC-50 | 50 Klassen Umgebungssound | CC BY-NC 3.0; ESC-10-Teil CC BY 3.0 (github.com/karolpiczak/ESC-50) | nein (außer ESC-10) | nicht für kommerzielle Trainings verwenden |
| MUSDB18 / MUSDB18-HQ | 150 Songs mit Stems | Nur für Bildung/Forschung, keine kommerzielle Nutzung (zenodo.org/records/1117372) | nein | für kommerzielle Nutzung ausgeschlossen |
| MedleyDB | 196 Multitracks | CC BY-NC-SA 4.0 | nein | ausgeschlossen |
| MoisesDB | 240 Songs mit Stems | CC BY-NC-SA 4.0 | nein | ausgeschlossen |

Nicht abschließend geprüft (Lizenz vor Nutzung klären): Raumimpulsantworten
von OpenSLR (z. B. SLR26/28), DEMAND (Umgebungslärm), VCTK (Sprache),
RAVDESS (emotionale Sprache). Diese stehen bewusst **nicht** in der Tabelle
als freigegeben, weil die Lizenzbedingungen hier nicht verifiziert wurden.

## 3. Regeln für die Aufnahme realer Daten

1. Lizenz pro Datei prüfen und in einer Manifestdatei (Quelle, URL, Lizenz,
   SHA-256) festhalten; nur Daten mit kommerziell zulässiger Lizenz aufnehmen.
2. Attribution sammeln und an der vorgesehenen Stelle (Dokumentation/About)
   veröffentlichen.
3. **Keine Data Leakage:** Splits nach Quelle, Sprecher, Song und
   Raumkonfiguration trennen, nicht zufällig über Patches desselben Ursprungs.
4. Reale Hold-out-Sets je Instrument und je Raum behalten; synthetische
   Ergebnisse nie als reale Testergebnisse ausgeben.
5. Datensätze nicht in das Git-Repository committen; Download-Skripte mit
   Prüfsummen und Opt-in getrennt halten.
6. PESQ und andere Metriken mit eigenen Lizenzbedingungen (z. B. ITU-T P.862)
   nur einsetzen, wenn die Lizenz geklärt ist; Alternativen wie SI-SDR, STOI
   und Bandmetriken bleiben lizenzfrei.

## 4. Fazit

Der aktuelle Entwicklungsstand ist lizenzrechtlich sauber, weil er vollständig
synthetisch ist. Das ist zugleich seine größte fachliche Grenze: Precision,
Recall und Klangwirkung auf realen Bühnen sind **nicht belegt**. Der nächste
sinnvolle Schritt ist ein kleines, kommerziell nutzbares reales Hold-out-Set
(z. B. MUSAN + Slakh2100 + eigene Loops) mit sauberer Quellentrennung.
