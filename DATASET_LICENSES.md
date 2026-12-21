# Dataset Licenses

Stand: 2026-12-21.

## 1. Was im Repository tatsächlich verwendet wird

### 1.1 LibriSpeech Mini (echte Sprache, neu für NoiseNet-S v2)

Für Training, Validierung und Test von NoiseNet-S v2 wird echte englische
Lesesprache aus **LibriSpeech Mini** verwendet (OpenSLR SLR31, Subsets
`train-clean-5` und `dev-clean-2`).

| Feld | Wert |
| --- | --- |
| Quelle | https://www.openslr.org/31 (Mini LibriSpeech ASR corpus) |
| Inhalt | `train-clean-5.tar.gz` (332 MB, 28 Sprecher, 5,31 h), `dev-clean-2.tar.gz` (126 MB, 26 Sprecher, 2,04 h), 16 kHz FLAC |
| Lizenz | **CC BY 4.0** (https://creativecommons.org/licenses/by/4.0/) |
| Kommerzielle Nutzung | erlaubt, mit Namensnennung |
| Attribution | „LibriSpeech (c) 2014 by Vassil Panayotov, licensed under CC BY 4.0; Mini LibriSpeech via OpenSLR SLR31“ |
| Prüfsummen (MD5, offiziell) | `train-clean-5.tar.gz`: `5df7d4e78065366204ca6845bb08f490`; `dev-clean-2.tar.gz`: `6d7ab67ac6a1d2c993d050e16d61080d` |
| Ablage | **nicht im Git**; `training/prepare_speech.py` lädt die Archive nach `training/dataset/real/librispeech/` (gitignored) und prüft die MD5-Summen |
| Splits | Training: 28 Sprecher aus `train-clean-5`; Validierung/Test: 26 Sprecher aus `dev-clean-2`, nach Sprechern in zwei disjunkte Hälften geteilt (13/13). Keine Überschneidung mit dem Training. |

Verwendung in `training/noise_data.py` / `training/train_noise.py`: Die
Sprachsegmente werden auf 48 kHz gebracht, mit synthetischem Raum und
zusätzlicher hochfrequenter „Luft“ angereichert und mit synthetischen
Störgeräuschen bei bekannten SNR-Werten gemischt. Die Band-Labels stammen aus
dem bekannten sauberen Signal und dem bekannten Rauschsignal.

### 1.2 Synthetische Daten (repo-intern)

| Quelle | Erzeugt durch | Lizenz |
| --- | --- | --- |
| 9-s-Programme, wachsende Resonanzen, harte Negative (ResonanceNet-S) | `training/synthesize.py` | projektintern |
| Geschlossene Rückkopplungsschleifen, Räume, RIR, Störgeräusche, synthetische Sprache/Gesang/Musik | `training/simulator.py` | projektintern |
| 4-s-Szenen, Rauschen, Labels, Real-Sprach-Augmentierung | `training/noise_data.py` | projektintern; enthält LibriSpeech-Anteile (siehe 1.1) |
| Mischungen/Labels | `training/train_noise.py`, `training/train_neural.py` | projektintern |

Es werden **keine** fremden Störgeräusch-, Musik- oder Gesangsaufnahmen
verwendet. Die erzeugten Gewichte (`Source/ai/NoiseWeights.h` mit
LibriSpeech-trainierten Anteilen, `Source/ai/NeuralWeights.h` rein synthetisch)
sind eigene Trainingsergebnisse. Für eine Weitergabe des Plugins mit
NoiseNet-S v2 ist die LibriSpeech-Attribution oben in die Dokumentation bzw.
die „About“-Hinweise aufzunehmen.

## 2. Kandidaten für weitere reale Daten (nicht heruntergeladen, nicht enthalten)

Für einen belastbaren Feldeinsatz fehlen weiterhin echte Raum-, Mikrofon-,
Gesangs- und Instrumentenaufnahmen sowie echte Live-Rückkopplungen. Diese
öffentlichen Datensätze wurden als Kandidaten geprüft. **Status: nur
recherchiert, nicht im Repository.** Vor Nutzung ist die Lizenz der konkreten
Datei/Version erneut zu prüfen.

| Datensatz | Inhalt | Lizenz (Quelle) | Für kommerzielle Nutzung | Status |
| --- | --- | --- | --- | --- |
| MUSAN (OpenSLR 17) | Musik, Sprache, Rauschen | CC BY 4.0 (openslr.org/17) | ja, mit Attribution | Kandidat für Störgeräusche/Sprache |
| Slakh2100 | 2 100 synthetische Multitracks, 145 h | CC BY 4.0 (zenodo.org/records/4599666) | ja, mit Attribution | Kandidat für Musik/Instrumente |
| FSD50K | 51 197 Alltagssound-Clips | Pro Clip CC0/CC BY/CC BY-NC/CC Sampling+; Gesamtdatensatz CC BY 4.0 (zenodo.org/records/4060432) | nur der kommerziell bereinigte Teil (CC0/CC BY) | Kandidat; NC-Clips müssen gefiltert werden |
| ESC-50 | 50 Klassen Umgebungssound | CC BY-NC 3.0; ESC-10-Teil CC BY 3.0 (github.com/karolpiczak/ESC-50) | nein (außer ESC-10) | nicht für kommerzielle Trainings verwenden |
| MUSDB18 / MUSDB18-HQ | 150 Songs mit Stems | Nur für Bildung/Forschung, keine kommerzielle Nutzung (zenodo.org/records/1117372) | nein | ausgeschlossen |
| MedleyDB | 196 Multitracks | CC BY-NC-SA 4.0 | nein | ausgeschlossen |
| MoisesDB | 240 Songs mit Stems | CC BY-NC-SA 4.0 | nein | ausgeschlossen |

Nicht abschließend geprüft (Lizenz vor Nutzung klären): Raumimpulsantworten
von OpenSLR (z. B. SLR26/28), DEMAND (Umgebungslärm), VCTK (Sprache),
RAVDESS (emotionale Sprache). Diese stehen bewusst **nicht** in der Tabelle
als freigegeben.

## 3. Regeln für die Aufnahme weiterer realer Daten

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
   (pystoi, MIT) und Bandmetriken bleiben lizenzfrei.

## 4. Fazit

Die Trainingsdaten sind jetzt zur Hälfte echt: **reine Sprache** kommt aus
LibriSpeech (CC BY 4.0), Rauschen, Räume, Musik und Labels sind synthetisch.
Damit ist die Generalisierung auf echte Sprecher messbar; die Testdaten sind
dennoch keine echten Live-Bühnenaufnahmen. Precision, Recall und Klangwirkung
in realen Räumen mit echten Mikrofonen, Lautsprechern und Rückkopplungen sind
weiterhin **nicht belegt**. Nächster sinnvoller Schritt: eigene, lizenzierte
Live-Aufnahmen (Sprache, Gesang, Instrumente, reale Störgeräusche) mit
getrennten Splits je Raum und Gerät sowie Hörtests.
