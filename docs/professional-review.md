# Profi-Review: De-Feedback gegen den Stand professioneller Feedback-Suppressor

Stand: 2026-12-13. Dieses Dokument ist die Arbeitsgrundlage für die nächsten
Ausbaustufen. Es vergleicht das Plugin mit etablierten Live- und
Installations-Produkten, nennt jede Lücke und ordnet sie nach Wirkung.

Quellen (Herstellerangaben):

* Waves X-FDBK / Feedback Hunter:
  <https://www.waves.com/plugins/feedback-hunter>,
  <https://assets.wavescdn.com/pdf/plugins/feedback-hunter.pdf>
* dbx AFS²: <https://dbxpro.com/en/products/afs2>
* Behringer FBQ2496: <https://www.behringer.com/en/products/0822-AAC>
* Klark Teknik DF1000: <https://www.klarkteknik.com/en/products/0822-AAG>
* DSPPA D6573/D6576: Datenblätter des Herstellers

---

## 1. Was die Referenzprodukte wirklich anders machen

| Produkt | Kernmodell | Filter | Modi | Bedienung |
|---|---|---|---|---|
| **Waves X-FDBK** | während der Show | einzelne Notches | live | Notch pro Frequenz, sofort |
| **Waves Feedback Hunter** | Setup-Analyse mit Rauschen | eine breite, berechnete EQ-Kurve | Setup / Detection / Show | Frequenz-Brackets, Depth, Headroom, Fortschritt |
| **dbx AFS²** | Live + Installation | bis **24 Filter pro Kanal**, Q bis **1/80 Oktave** | Stereo **oder dual unabhängig**, Live- und Fixed-Filter, Lift-Zeiten, Speech/Music-Profile | LCD, Wizard, Input- und Filter-Metering |
| **Behringer FBQ2496** | Live | **20 Filter pro Kanal**, 1/60 Oktave, 0…−36 dB | 20 Single-Shot (fixed) + 20 Auto (dynamic), LEARN/AUTOLEARN | Learn-Taste, Filter-LEDs |
| **Klark Teknik DF1000** | Installation | **32 Filter pro Kanal** | vollautomatisch | aktivieren, vergessen |
| **DSPPA D6573** | Installation | 12 Filter, Absenkung bis −48 dB | Einzelpunkt/manuell | Parameteranzeige, 10 Speicherplätze |

Die fünf wiederkehrenden Profi-Merkmale sind damit klar:

1. **Fixe und dynamische Filter im selben Gerät.** Ein eingerungenes Set wird
   festgeschrieben, neue Rückkopplungen werden weiter automatisch bekämpft.
2. **Deutlich mehr Filter und schmalere Q-Werte.** 20–32 Filter pro Kanal und
   Q bis 1/60…1/80 Oktave sind Standard, nicht 12 Filter mit Q 16–30.
3. **Getrennte Kanäle.** Dual-mono ist bei installierten Systemen die Regel.
4. **Sichtbare Filterverwaltung.** Liste, Anzahl, Tiefe, Q, Frequenz, Sperren,
   Löschen, teils Speicherplätze.
5. **Metering und Diagnose.** Eingangspegel, Filteraktivität, teils ein Wizard.

Waves Feedback Hunter löst ein anderes Problem (Raum-Einmessung mit Rauschen,
eine breite Korrekturkurve). Das ist für De-Feedback bewusst **kein** Vorbild:
De-Feedback soll während der Show jeden Howl einzeln und schmal entfernen, ohne
das Programm zu färben.

---

## 2. Ist-Stand von De-Feedback

Vorhanden und gut:

* 2048-FFT + 4096-Bestätigung, Peak-Picking, lokaler Spektralboden
* Schmalband-, Harmonischen- und Wachstumsprüfung mit Regression
* proaktive Spur, Onset-Spur, Schnellspur, Nachvertiefung
* Residual-Loop-Gain-Trimm als Garantie bei vollem Filterbudget
* adaptives Pegel-Gate, Music Guard, Auto-Q aus gemessener Breite
* 0 Latenz, bit-exakter Bypass, keine Allokation im Audio-Thread
* asynchrone ResonanceAI-Maske mit rein additiver Evidenz
* Installer, Deinstaller, Bootstrap mit Prüfsummen, Universal-Build
* 216 Checks inklusive geschlossenem Kreis, negativem Musik-Korpus, +15 dB Loop-Gain, Modell-Ablation, Hochrate, History/Filter-CSV und Allokationsfreiheit im Callback

Die größten Abweichungen zum Profi-Standard:

| # | Lücke | Referenz | Wirkung |
|---|---|---|---|
| G1 | Keine fixen Filter, kein Sperren | dbx Fixed, Behringer Single-Shot | Ein eingerungenes Set kann bei neuen Howls verdrängt werden; nichts bleibt bewusst stehen |
| G2 | Keine manuelle Filterverwaltung | dbx/Behringer Filterliste | ✅ behoben: Manager-Panel mit Mehrfachauswahl, Duplizieren, Sperren, Gruppenlöschen, Undo/Redo und CSV-Import/Export. |
| G3 | Kein Speichern der gelernten Notches | Behringer/DSPPA Speicherplätze | Nach Projekt- oder Plugin-Neustart ist die Einringelung weg |
| G4 | Nur 12 Filter | 20–32 pro Kanal | ✅ behoben: 24 Filter, dynamische/permanente Budgets. |
| G5 | Auto-Q endet bei 30 (~1/21 Oktave) | 1/60…1/80 Oktave | Kerbe ist breiter als nötig und nimmt mehr Stimme mit |
| G6 | Stereo gekoppelt, kein dual-mono | dbx AFS² | Zwei getrennte Quellen brauchen zwei Instanzen |
| G7 | Keine Filterkurve im Display | alle Profi-Geräte | Man sieht nicht, was das Plugin dem Signal tatsächlich antut |
| G8 | Keine Metering-/Diagnosewerte | dbx Input + Filter-Metering | Pegel und Eingrifftiefe sind nicht ablesbar |
| G9 | Kein pluginval/VST3-Validator in CI | Plugin-Standard | Host-Kompatibilität wird über auval und pluginval geprüft (CI: Stufen 5–10 grün) |
| G10 | Keine Werkspresets | Standard | Kein schneller Start für Sprache, Monitor, Studio |
| G11 | Keine Trainings-/Modellvalidierung | ✅ teilweise behoben | ResonanceNet-S ist trainiert, eingebettet und auf 400 synthetischen Hold-out-Patches validiert (Band-F1 0,865). Echte Raumaufnahmen fehlen weiterhin. |
| G12 | Keine Signatur/Notarisierung | kommerzieller Standard | Gatekeeper-Warnung beim ersten Start |
| G13 | Eine musikalische Resonanz kann als Feedback bestätigt werden | ✅ behoben | Reproduziert (967,75 Hz im Demo-Bett) und behoben: Frequenz-Stabilitätstor (`longSteady`, `stationary`), relative Wachstumsbewertung, Isolation, Mindesthistorie, Warm-up. Regressionstest bei drei Pegeln: 0 Notches. |

Mit Welle 1 geschlossen: **G1–G5, G7, G9, G10** und das Datenrennen bei
CLEAR. **G11** ist für synthetische Daten geschlossen (trainiertes,
eingebettetes Modell mit Messlatte); die reale Validierung bleibt offen.
**G13** ist behoben. Offen bleiben **G6** (dual-mono), **G8** (Metering),
**G12** (Notarisierung) und die reale Modellvalidierung.

Zusätzlich fachlich:

* **Thread-Sicherheit:** `clearNotches()` schrieb bisher direkt aus dem
  Message-Thread in den Audio-Zustand. Das ist ein Datenrennen.
* **Zustand:** Notches waren nicht Teil des Host-Zustands. Ein Projekt lud
  Parameter, aber keine Filter.
* **Q-Bereich:** Der Parameter erlaubte 2–48, die Auto-Q-Logik nur 10–30.
  Die tatsächlich genutzte Kerbe war damit breiter als die beworbene
  „schmale“ Kerbe.
* **Skalierung:** Das Display zeichnete alle Notches als volle senkrechte
  Linien, ohne Tiefe, ohne Summenkurve, ohne Interaktion.

---

## 3. Sehr ausführliche Checkliste

Legende: ✅ vorhanden · 🟡 teilweise · ❌ offen · ⏭ bewusst nicht geplant.
P0 = muss für „professionell“ jetzt passieren, P1 = nächste Stufe,
P2 = Ausbau/Nische.

### A. Erkennung und DSP

| ID | Punkt | Prio | Status | Anmerkung |
|---|---|---|---|---|
| A01 | Automatische Notch-Erkennung | P0 | ✅ | 2048-FFT, 5,33 ms Hop |
| A02 | Proaktive Erkennung vor Hörbarkeit | P0 | ✅ | Vorhersage 90 ms, Onset-Spur |
| A03 | Bestätigung durch 4096-FFT | P0 | ✅ | Frequenz und Breite |
| A04 | Auto-Q aus gemessener Breite | P0 | ✅ | 8–80, WIDTH ist die Obergrenze (Welle 1) |
| A05 | Sehr schmale Kerben (1/60…1/80 Oktave) | P0 | ✅ | Q 80 ≈ 1/55 Oktave, über WIDTH erreichbar; Auto startet breiter |
| A06 | Feste Filter (Fixed/Single-Shot) | P0 | ✅ | LOCK pinnt Filter (Welle 1) |
| A07 | Gemischter Betrieb fix + dynamisch | P0 | ✅ | LOCK friert das aktuelle Set ein, neue Howls bleiben dynamisch |
| A08 | Filter manuell hinzufügen | P0 | ✅ | Doppelklick ins Spektrum (Welle 1) |
| A09 | Filter manuell verschieben/vertiefen | P0 | ✅ | Ziehen im Spektrum (Welle 1) |
| A10 | Filter manuell in Q ändern | P1 | ✅ | Mausrad über dem Filter (Welle 1) |
| A11 | Filter einzeln löschen | P0 | ✅ | Rechtsklick (Welle 1) |
| A12 | Filteranzahl 20–32 | P0 | ✅ | 24 (Welle 1) |
| A13 | Tiefe bis −36 dB | P0 | ✅ | adaptiv, max. 36 |
| A14 | Tiefe bis −48 dB | P2 | ❌ | Nur nötig für extrem laute Installationen |
| A15 | Frequenzbereich pro Filter | P1 | ❌ | Globale Low/High-Grenzen vorhanden |
| A16 | Harmonischen-Test | P0 | ✅ | f/2, f/3, 2f, 3f |
| A17 | Wachstums-Test per Regression | P0 | ✅ | 9 Frames, riseRatio |
| A18 | Adaptive Pegelschwelle | P0 | ✅ | Gate relativ zum Programm |
| A19 | Residual-Loop-Gain-Trimm | P0 | ✅ | max. 6 dB, nur bei bestätigtem Howl |
| A20 | Notch-Retune bei driftendem Howl | P0 | ✅ | langsam, klickfrei |
| A21 | Notch-Nachvertiefung | P0 | ✅ | erster Ordnung, kein Windup |
| A22 | Stereo gekoppelte Filter | P0 | ✅ | Stimme/Mikrofon Standard |
| A23 | Dual-mono / unabhängige Kanäle | P2 | ❌ | Großer Eingriff; zwei Instanzen sind der Workaround |
| A24 | 0 Latenz | P0 | ✅ | kein Lookahead |
| A25 | Bit-exakter Bypass | P0 | ✅ | Modus OFF |
| A26 | Klickfreies Ein-/Ausblenden | P0 | ✅ | 3/80 ms, 16-Sample-Raster |
| A27 | Keine Allokation im Audio-Thread | P0 | ✅ | Seqlock, SPSC, feste Arrays |
| A28 | Denormals aus | P0 | ✅ | ScopedNoDenormals |
| A29 | Stabilität bei 96 kHz und Extremwerten | P0 | ✅ | Test vorhanden |
| A30 | Sehr tiefe Frequenzen (30–60 Hz) | P1 | 🟡 | Bereich erlaubt 30 Hz; Auflösung dort grob |
| A31 | Frequenzauflösung < 1 Hz bei 100 Hz | P2 | ❌ | 4096-FFT löst dort ~11,7 Hz auf |
| A32 | THD/Klangtest der Filter | P1 | ❌ | Biquads sind linear; Messung fehlt |
| A33 | Frequenzverschiebung als Notfallmittel | ⏭ | ❌ | Verändert die Tonhöhe, für Gesang ungeeignet |
| A34 | Lookahead | ⏭ | ❌ | Widerspricht 0 Latenz |
| A35 | KI-Maske nur als zusätzliche Evidenz | P0 | ✅ | kein Veto |
| A36 | KI-Fallback ohne Modell | P0 | ✅ | Built-in-Scorer |
| A37 | KI-Modell trainiert und validiert | P1 | 🟡 | trainiert/validiert auf synthetischen Daten; echte Raumaufnahmen offen |
| A38 | KI-Modellversion im Zustand | P2 | 🟡 | Nur Modellkennung, keine Version |
| A39 | Mehr als 2 Kanäle | ⏭ | ❌ | Insert-Effekt, nicht benötigt |
| A40 | Eingangslimiter | ⏭ | ❌ | Nicht Aufgabe eines Suppressors |
| A41 | Kein Notch auf einem Peak weit unter dem Programm | P0 | ✅ | konservativeres Gate in Welle 1 (nur bei hörbarem Risiko oder KI-Vertrauen) |
| A42 | Musik-Resonanz wird nicht als Feedback bestätigt | P1 | ✅ | G13 behoben, 21 Signalarten im negativen Korpus |

### B. Workflow und Oberfläche

| ID | Punkt | Prio | Status | Anmerkung |
|---|---|---|---|---|
| B01 | Live-Spektrum | P0 | ✅ | geglättet, 30 Hz |
| B02 | Spektralboden sichtbar | P1 | 🟡 | Welle 1 zeichnet ihn |
| B03 | Summenkurve der Filter | P0 | ✅ | Welle 1 |
| B04 | Notch-Marker mit Frequenz | P0 | ✅ | kollisionsfrei (Welle 1) |
| B05 | Notch-Tiefe sichtbar | P0 | ✅ | Linie bis zur tatsächlichen Absenkung (Welle 1) |
| B06 | Ausgewählter Notch hervorgehoben | P0 | ✅ | Welle 1 |
| B07 | Filterliste/Tabelle | P1 | ✅ | Manager-Panel mit Mehrfachauswahl; GUI nicht gerendert |
| B08 | LOCK/Filter einfrieren | P0 | ✅ | Button (Welle 1) |
| B09 | CLEAR | P0 | ✅ | Fade, kein Klick |
| B10 | Werkspresets | P1 | ✅ | 18 Presets |
| B11 | Preset speichern/laden über Host | P0 | ✅ | Host-Presets über Zustand |
| B12 | Notches im Projektzustand | P0 | ✅ | nur gesperrte Filter (Welle 1) |
| B13 | A/B-Vergleich | P2 | ❌ | Kein Muss für Live |
| B14 | Undo für CLEAR | P2 | ❌ | Host-Undo deckt Parameter, nicht Notches |
| B15 | Tooltips | P1 | ✅ | Welle 1 |
| B16 | Bedienung per Tastatur | P1 | 🟡 | Buttons ja, Spektrum nein |
| B17 | Screenreader-Beschriftungen | P2 | ❌ | JUCE-Titel vorhanden, keine Beschreibungen |
| B18 | Größenänderung | P0 | ✅ | 672×464 bis 1680×1160 |
| B19 | HiDPI | P0 | ✅ | JUCE-Skalierung |
| B20 | Eingangspegel-Meter | P1 | ❌ | Keine Anzeige |
| B21 | Gain-Reduction-Meter | P1 | ❌ | Tiefe ist pro Notch sichtbar |
| B22 | Feedback-Risikoanzeige | P2 | ❌ | Kein belastbares Maß |
| B23 | Wizard/Setup-Assistent | ⏭ | ❌ | Automatischer Betrieb ist der Assistent |
| B24 | Rauschgenerator zum Einmessen | ⏭ | ❌ | Anderes Produkt (Feedback Hunter) |
| B25 | Frequenz-Brackets | P1 | 🟡 | Low/High-Regler begrenzen den Bereich |
| B26 | Kanalbezogene Anzeige | P2 | ❌ | Nur gekoppelt |
| B27 | Statuszeile mit Filteranzahl | P0 | ✅ | plus AI-Status |
| B28 | Diagnose bei fehlendem Audio | P1 | 🟡 | „LISTENING“ |
| B29 | Hilfetext im Plugin | P1 | 🟡 | Tooltips, README |
| B30 | Sprachumschaltung | P2 | ❌ | Englische UI, deutsche Doku |

### C. Host- und Plugin-Standard

| ID | Punkt | Prio | Status | Anmerkung |
|---|---|---|---|---|
| C01 | AU + VST3 + Standalone | P0 | ✅ | |
| C02 | Universal Binary | P0 | ✅ | arm64 + x86_64 |
| C03 | auval | P0 | ✅ | CI, diagnostisch |
| C04 | VST3-Validator | P1 | ✅ | pluginval bringt ihn mit (Welle 1) |
| C05 | pluginval | P1 | ✅ | CI Stufen 5–10 grün; Stufe 9 prüft die Allokation im Callback, Stufe 10 hat in beta3 keinen weiteren Test |
| C06 | Parameter-Automation | P0 | ✅ | APVTS |
| C07 | Parameterbereiche geclamped | P0 | ✅ | Engine clamp |
| C08 | Zustand versioniert | P1 | ✅ | `stateVersion` (Welle 1) |
| C09 | Zustand alter Versionen ladbar | P0 | ✅ | fehlende Notchliste = leer |
| C10 | Latenz gemeldet | P0 | ✅ | 0 |
| C11 | Tail Length | P0 | ✅ | 0 |
| C12 | Mono und Stereo | P0 | ✅ | in == out |
| C13 | Mono→Stereo | ⏭ | ❌ | Nicht nötig |
| C14 | Kanalwechsel zur Laufzeit | P1 | 🟡 | JUCE-Standard, nicht getestet |
| C15 | Sample-Rate-Wechsel | P0 | ✅ | prepare setzt neu auf |
| C16 | Thread-Sicherheit UI/Audio | P0 | ✅ | Kommando-Queue (Welle 1) |
| C17 | Kein Lock im Audio-Thread | P0 | ✅ | Producer-Mutex nur UI |
| C18 | Realtime-Sicherheit | P0 | ✅ | Audits + Tests |
| C19 | CPU-Budget | P1 | 🟡 | DSP 41,8× Echtzeit bei 48 kHz; 15,8×/7,6× bei 96/192 kHz; Plugin im Host nicht gemessen |
| C20 | Speicherbudget | P1 | 🟡 | feste Arrays, kein Limit gemessen |
| C21 | Ad-hoc-Signatur | P0 | ✅ | CI |
| C22 | Notarisierung | P1 | ❌ | Zertifikat nötig |
| C23 | Installer/Deinstaller | P0 | ✅ | |
| C24 | Bootstrap mit Prüfsummen | P0 | ✅ | fail closed |
| C25 | Release-Rolling + Versionstag | P0 | ✅ | |
| C26 | Reproduzierbarer Build | P1 | 🟡 | JUCE gepinnt, kein Hash-Lock |
| C27 | Sanitizer-Lauf | P1 | ❌ | Welle 2 |
| C28 | Fuzzing | P2 | ❌ | DSP ist deterministisch |
| C29 | Crash-/Support-Log | P2 | ❌ | Kein Log-Export |
| C30 | Telemetrie | ⏭ | ❌ | bewusst keine |
| C31 | Lizenz | P0 | ✅ | MIT; JUCE-Hinweis |
| C32 | Changelog | P1 | ❌ | Welle 2 |
| C33 | README aktuell | P0 | ✅ | wird mitgezogen |
| C34 | Profi-Checkliste | P0 | ✅ | dieses Dokument |
| C35 | Tests für Notch-Verwaltung | P0 | ✅ | Welle 1 |
| C36 | Tests für Zustand | P1 | ❌ | Braucht JUCE-Test |
| C37 | GUI-Renderingtest | P1 | ❌ | Nur auf macOS möglich |
| C38 | Hörprobe auf Hardware | P0 | ❌ | In dieser Umgebung nicht möglich |

### D. Release und Betrieb

| ID | Punkt | Prio | Status |
|---|---|---|---|
| D01 | Rolling Release `latest` | P0 | ✅ |
| D02 | Versioniertes Release per Tag | P0 | ✅ |
| D03 | SHA256SUMS | P0 | ✅ |
| D04 | Release-Notizen mit Commit | P0 | ✅ |
| D05 | Download-Link-Prüfung | P0 | ✅ |
| D06 | Bootstrap-Installation getestet | P0 | ✅ |
| D07 | Deinstallation getestet | P0 | ✅ |
| D08 | Rollback über alten Tag | P1 | 🟡 | Tags möglich, keine Automatik |
| D09 | Datenschutzerklärung | ⏭ | — | keine Datenerhebung |
| D10 | Support-Handbuch | P1 | 🟡 | README |

---

## 4. Reflexion: Was zuerst, was bewusst nicht

Die größte Lücke ist **nicht** ein weiterer Detektionsalgorithmus. Der DSP ist
bereits stärker als das, was die meisten Hardware-Geräte tun. Die Lücke ist der
**Betrieb**: Ein Profi muss das Ergebnis sehen, eingreifen, festhalten und beim
nächsten Öffnen wiederfinden können. Ein Suppressor, der nach dem Neustart des
Projekts wieder bei null anfängt, ist im Live-Betrieb nicht brauchbar.

Deshalb ist Welle 1 bewusst eine **Betriebs- und Filterverwaltungs-Welle**:

1. feste Filter (LOCK) statt nur „Hunt hält irgendwann“
2. manuelles Setzen, Verschieben, Vertiefen, Q-Ändern und Löschen
3. Speichern der gesperrten Filter im Host-Zustand
4. 24 statt 12 Filter
5. Q bis 80 statt 30
6. sichtbare Filterkurve, Tiefe, Spektralboden und ausgewählter Filter
7. Werkspresets und Tooltips
8. Datenrennen bei CLEAR beseitigt

Nicht in Welle 1, mit Begründung:

* **Dual-mono:** erfordert zwei komplette Analyse- und Filterpfade. Der Nutzen
  ist real, aber der Eingriff ist groß. Zwei Instanzen leisten dasselbe.
* **Filterliste:** Das Spektrum ist bei 24 Filtern die bessere Oberfläche.
  Eine Tabelle wäre auf 840×580 px nur ein weiteres Bedienelement ohne Platz.
* **Notarisierung:** braucht ein Apple-Developer-Zertifikat, das hier nicht
  vorliegt.
* **Reale Modellvalidierung:** Das eingebettete Netz ist auf synthetischen
  Daten trainiert. Für eine kommerzielle Freigabe fehlen echte Loops,
  Gesangs- und Raummessungen; bis dahin bleibt die KI zusätzliche Evidenz.
* **Frequenzverschiebung:** verändert die Tonhöhe und ist für Gesang falsch.
* **Lookahead:** würde die 0-Latenz-Eigenschaft zerstören.

Die Reihenfolge folgt dem Grundsatz: **erst nichts kaputt machen, dann
beherrschbar machen, dann messbar machen.** Deshalb zuerst Thread-Sicherheit
und Zustand, danach die sichtbaren Funktionen, danach CI-Härtung.

---

## 5. Wellenplan

### Welle 1 — in diesem Commit

* [x] Kommando-Queue UI → Audio (kein Datenrennen)
* [x] `LOCK`: aktuelle Filter festschreiben, neue bleiben dynamisch
* [x] Notch-IDs in der Snapshot-Schnittstelle
* [x] manuelles Hinzufügen (Doppelklick), Verschieben/Vertiefen (Ziehen),
      Q (Mausrad), Löschen (Rechtsklick)
* [x] gesperrte Filter im Host-Zustand speichern und wiederherstellen
* [x] 24 Filter, Q bis 80, Auto-Q 8–80
* [x] Summenkurve, Spektralboden, Tiefe, Auswahl, kollisionsfreie Labels
* [x] LOCK-Button, Tooltips
* [x] 5 Werkspresets
* [x] DSP-Tests für Verwaltung, Sperren, Wiederherstellen, 24 Filter
* [x] dieses Dokument

### Welle 2 — Host-Härtung und Diagnose

* [x] pluginval von Stufe 5 auf 10 anheben (CI-Stufen 5–10 grün; Stufe 9 = Allokation im Callback)
* [ ] AU mit pluginval gegen einen Runner mit Audio-Session prüfen
* [ ] VST3-Validator in CI
* [ ] ASan/UBSan-Lauf der DSP-Tests
* [x] Frequenz-Stabilitätstor und negativer Musik-Korpus gegen G13
* [ ] Dynamischer Release zusätzlich pegelbasiert prüfen (nicht nur `lastSeen`)
* [x] Lokaler JUCE-State-Roundtrip als Codec-Test; der Processor-Teil läuft in der CI
* [ ] Eingangs- und Gain-Reduction-Meter
* [ ] Changelog
* [ ] `BYPASS`-Parameter mit kurzem Crossfade (host-automatisierbar)
* [ ] GUI-Renderingtest auf macOS

### Welle 3 — Ausbau

* [ ] dual-mono (zwei unabhängige Kanäle)
* [ ] Filterliste mit Einzelbearbeitung
* [ ] A/B und Undo
* [ ] Notarisierung
* [x] trainiertes ResonanceAI-Modell mit Messlatte (synthetisch)
* [ ] Fine-Tuning und Validierung auf echten Raum-/Gesangsaufnahmen
* [ ] Support-Log-Export

### Bewusst nicht geplant

* Rauschgenerator und breite Einmess-EQ-Kurve (anderes Produkt)
* Frequenzverschiebung
* Lookahead
* Telemetrie

---

## 6. Prüfkriterien für Welle 1

| Kriterium | Nachweis |
|---|---|
| Kein Datenrennen bei CLEAR und Notch-Bearbeitung | Kommandos werden nur im Audio-Thread angewendet |
| LOCK hält Filter | Test: zwei gesperrte Filter, neuer Howl, Filter bleiben |
| Zustand enthält Filter | `NOTCHES`-Kind im XML mit Frequenz, Q, Tiefe, Flags |
| 24 Filter | `kMaxNotches == 24`, Test |
| Q bis 80 | Auto-Q-Test akzeptiert 8–80, Extremtest mit Q 80 |
| Manuelle Filter | Test: add/update/remove/restore |
| DSP bleibt stabil | bestehender geschlossener Kreis und +15-dB-Test |
| Keine Regression | alle bisherigen Checks weiter grün |

Die genauen Ergebnisse stehen am Ende von `README.md` und im CI-Lauf.

### Ergebnis Welle 1 (2026-12-12)

* DSP- und Modelltests: **202 Checks, 0 Fehler** (vorher 54).
* 24 Filter, Auto-Q 8–80 mit WIDTH als Obergrenze.
* LOCK, manuelle Filter, Projektzustand und Werkspresets sind umgesetzt.
* Demo neu gerendert: 12,6 / 18,7 / 18,1 dB bei 640 / 1180 / 1730 Hz.
* macOS-CI **#29** (Commit `5155339`): Universal-Build, damals 72 DSP-Checks,
  pluginval VST3 Stufe 5, Installer/Deinstaller/Bootstrap und Rolling-Release
  grün. Alle fünf Release-Assets gegen `SHA256SUMS` geprüft: OK.
* auval läuft auf dem headless Runner nur diagnostisch und blockiert nicht;
  ein echter AU-Test bleibt ein Punkt für einen Runner mit Audio-Session.
* **G13 behoben**: im Demo-Bett ohne Howls entsteht kein Notch mehr
  (0 bei 1,0 / 0,25 / 0,063 Pegel); mit Howls werden 640/1180/1730 Hz erkannt.
