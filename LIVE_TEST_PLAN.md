# Live Test Plan – De-Feedback

Stand: 2026-12-21. Dieser Plan beschreibt reale Tests an einer
Beschallungsanlage. **Er wurde nicht ausgeführt.** Synthetische Testergebnisse
aus `BENCHMARKS.md` sind kein Nachweis für einen bestandenen Live-Test.

## 1. Ziel

Sicher und reproduzierbar messen, ob De-Feedback im realen Betrieb

1. Rückkopplungen früh erkennt und stabil unterdrückt,
2. Sprache, Gesang und Musik natürlich erhält,
3. bei wechselnden Räumen, Pegeln und Geräten stabil bleibt,
4. keine hörbaren Artefakte, Aussetzer oder Abstürze erzeugt.

## 2. Sicherheit (vor dem ersten Test)

* Gehörschutz für alle Beteiligten tragen; Abstand zu Lautsprechern halten.
* Pegelbegrenzer (Limiter) und Not-Aus am Mischpult vorbereiten; Startpegel
  mindestens 20 dB unter dem erwarteten Feedback-Punkt.
* Maximale Lautstärke vorher festlegen und am Pult begrenzen (z. B. 85 dB(A)
  am FOH-Platz, nie über die zulässigen Arbeitsplatzgrenzwerte).
* Testmikrofone nicht auf Monitoring-Lautsprecher richten; Kabelwege sichern.
* Notfallplan: Bei unkontrolliertem Rückkopplungsanstieg sofort Master-Fader
  schließen oder Pult stummschalten; das Plugin ist eine Hilfe, kein Ersatz
  für den Menschen am Pult.
* Vor dem Test prüfen: Bypass funktioniert hörbar, Host-Latenz wird korrekt
  angezeigt, kein Warnsymbol/Absturz.

## 3. Testumgebung

| Element | Anforderung |
| --- | --- |
| Host | Logic Pro (AU) und ein VST3-Host (z. B. Reaper), aktuelles macOS |
| Plugin | Release-Build, AU/VST3; Konsolen-/Host-Log für Abstürze mitschneiden |
| Interface | Pro Tools/Interface mit mindestens 48 kHz, Puffer 64/128/256 |
| Mikrofone | mindestens zwei Typen (dynamisch, Kondensator), Monitor- und Handmikrofon |
| Lautsprecher | mindestens eine Monitorbox und ein PA-Top |
| Raum | mindestens zwei Räume (trocken/klein und nachhallreich) |
| Messung | SPL-Meter, Pegelanzeige im Host, Aufnahme der Plugin-Ausgabe (vor/nach), Uhr für Reaktionszeiten |
| Testsignale | Sprache (live und Aufnahme), Gesang, Akustikgitarre, Klavier, Playback mit Gesamtmix |

## 4. Testdurchführung (je Raum)

### 4.1 Vorbereitung

1. Plugin in den Insert-Kanal laden, Modus `Analyze` (keine Bearbeitung),
  `Noise Reduction = 0` (Bypass). Signalweg prüfen.
2. 5 Minuten Programm fahren, Pegel notieren, keine Fehlauslösung im
  Feedback-History-Log erwarten (bei Musik/Sprache).
3. Bypass-Vergleich aufnehmen: identisches Signal mit/ohne Plugin.

### 4.2 Rückkopplungsgrenze (Ring-Out, kontrolliert)

1. Mikrofon in realistische Position bringen, alle Türen/Fenster wie im Einsatz.
2. Verstärkung langsam in 1-dB-Schritten erhöhen, bis ein schmalbandiger
   Ton einsetzt (Feedback-Punkt). **Sofort** stoppen und Fader zurück.
3. Vorgang dreimal wiederholen: Feedback-Frequenz, Einsatzpegel, Zeit bis zur
   ersten hörbaren Reaktion notieren.
4. Plugin auf `Hunt`, `Noise Reduction = 0`. Verstärkung erneut bis knapp unter
   den Feedback-Punkt fahren; dann in 1-dB-Schritten bis zur neuen Grenze.
   Erwartet: Erkennung im History-Log, Notch sitzt auf der Frequenz,
   keine Fehlauslösung auf Programm.
5. Zusätzliche stabile Verstärkung in dB notieren (Zielgröße).

### 4.3 Betriebsmodi

Falls die Modi als Presets/Parameterkombinationen vorliegen, jeden Modus mit
passendem Material testen:

| Modus | Material | Prüfung |
| --- | --- | --- |
| Live Speech | Sprache live | Verständlichkeit, keine abgeschnittenen Konsonanten |
| Live Vocals | Gesang mit Monitor | Sustain bleibt, keine Pumpen/Notches auf Harmonischen |
| Live Music | Playback/Instrumente | Klangbild, keine Fehlnotches |
| Conference | Sprache im Raum | Rauschunterdrückung, Natürlichkeit |
| Studio | Sprache/Gesang, Dynamic-Modus | Notches werden nach Ende freigegeben |
| Ultra Low Latency | Sprache/Monitor | Host-Latenz 0 Samples Zusatz, kein Knacken |
| Maximum Quality | Sprache/Gesang | Noise-Modus Speech/Vocals, Latenz wird korrekt gemeldet |

### 4.4 Noise-Reduction (Netz B)

1. Regler `DENOISE` auf `OFF` (0 dB): Referenz aufnehmen; Statuszeile zeigt
   keine Denoise-Angabe, Host-Latenz 0 Samples.
2. `DENOISE` auf 8 / 12 / 18 dB, Modus-Tasten `SPEECH`, `VOCALS`, `MUSIC`
   (Presets: Podcast Studio 18/Speech, Studio Dynamic 12/Vocals, Full Band
   6/Music).
3. Mit Lüfter/Klimaanlage/Rauschen im Raum: Rauschpegel und Nutzsignal
   vergleichen (Pegel, Spektrogramm, subjektiver Höreindruck); Statuszeile
   muss z. B. „DENOISE 12 dB SPEECH +42,7 ms“ zeigen.
4. Mit Gesang/Musik prüfen, dass Sustain und Höhen erhalten bleiben (Speech:
   Presence ≥ 0,85, Vocals ≥ 0,50, Music ≥ 0,25 schützt ein Band vollständig);
   Host-Latenzanzeige mit 2047 Samples bei 48 kHz vergleichen. Bei Wechsel auf
   `ANALYZE`/`MANUAL` muss die Statuszeile `STANDBY` zeigen und die gemeldete
   Latenz auf 0 Samples zurückgehen.
5. Abbruch, falls hörbares Pumpen, verschluckte Silben oder ein zu hoher
   Latenzeindruck beim Monitoring auftritt; Parameter reduzieren.

### 4.5 Stabilität und Mehrfachbetrieb

* 30 Minuten Dauerbetrieb mit wechselndem Programm, Moduswechsel, Presetwechsel.
* Host-Projekt speichern/laden: fester Notch-Satz und Parameter müssen
  wiederhergestellt werden.
* Zwei Plugin-Instanzen (Monitor und FOH) gleichzeitig betreiben; CPU und
  Speicher beobachten, auf Dropouts achten.
* Abtastraten 44,1/48/96 kHz und Puffer 64/128/256/512 mindestens einmal laden
  und auf Knackser prüfen.

## 5. Abbruchkriterien

Sofort stoppen und Fader schließen bei:

* anhaltendem oder eskalierendem Rückkopplungston,
* sichtbarem/ hörbarem Clipping oder Schmerzpegel,
* hörbarem Knacken, Pumpen, starkem Klangverlust über die gewählte Einstellung,
* Plugin-Absturz, Audioaussetzern, Host-Warnung oder Latenzfehlanzeige,
* unerwarteter Fehlauslösung auf gehaltenen Gesangs-/Instrumententönen.

Nach einem Abbruch: Parameter und Log sichern, Ursache dokumentieren, nicht
sofort mit höherem Pegel wiederholen.

## 6. Protokoll (Vorlage)

| Feld | Eintrag |
| --- | --- |
| Datum / Raum / Geräte | |
| Host, macOS, Plugin-Version | |
| Abtastrate / Puffer | |
| Feedback-Frequenz(en) ohne Plugin | |
| Feedback-Punkt ohne Plugin (dB) | |
| Feedback-Punkt mit Plugin (dB) | |
| Zusätzliche Verstärkung (dB) | |
| Reaktionszeit bis erste Absenkung (ms, geschätzt/aufgenommen) | |
| Fehlnotches auf Programm (Anzahl, Frequenz) | |
| Noise-Reduction: Einstellung, Pegelunterschied, Klangeindruck | |
| Gemeldete Latenz / gefühlte Latenz | |
| CPU-Auslastung (Host), Speicher | |
| Dropouts / Abstürze / Artefakte | |
| Hörurteil (Sprache, Gesang, Musik) | |
| Auffälligkeiten, Screenshots/Logs | |

## 7. Ergebnisbewertung

* Ein Test gilt als **bestanden**, wenn keine Abbruchkriterien auftraten, der
  Feedback-Punkt messbar stieg, Sprache/Gesang/Musik im Blindvergleich nicht
  deutlich verschlechtert wurden und Latenz/Aussetzer im Rahmen blieben.
* Ergebnisse gehören mit Datum, Geräten und Aufnahmen in ein Testprotokoll;
  erst dann dürfen sie in `BENCHMARKS.md` als reale Messung bezeichnet werden.
* Bis dahin gilt: Die Engine ist auf synthetischen Daten und im Offline-Betrieb
  geprüft; reale Bühnenvalidierung steht aus.
