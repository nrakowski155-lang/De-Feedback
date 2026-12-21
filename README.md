# De-Feedback

**Produktwebseite:** [de-feedback.web.app](https://de-feedback.web.app/) —
Installer, Uninstaller und Produktinformationen. Websitequellen und gezielter
Firebase-Hosting-Workflow: [website/README.md](website/README.md).

Adaptive Rückkopplungs-Unterdrückung („De-Feedback") als **Audio Unit (AU)** für
Logic Pro, plus VST3 und Standalone-App. Das Plugin hört dem Signal zu, erkennt
pfeifende Koppelfrequenzen und setzt genau dort schmale, tiefe Kerbfilter – ohne
den Rest des Programms anzufassen.

Vorbild ist der Arbeitsablauf von *Waves Feedback Hunter* bzw. *De-Feedback*:
live einschleifen, Monitoranlage ausklingeln lassen, Notches setzen, fertig.

Die Oberfläche zeigt das Live-Spektrum mit Spektralboden und Filterkurve,
markiert jede gesetzte Frequenz mit Frequenzlabel und Tiefe und bietet neun
Regler (Sensitivity, Notches, Depth, Width, Attack, Release, **Denoise** sowie
Low und High), Modus-Schalter (Off/Hunt/Dynamic/Analyze/Manual), den
Noise-Modus (Speech/Vocals/Music), Music-Guard-, AI-, AUTO-Q- und
LOCK-Schalter sowie CLEAR- und MANAGER-Knöpfe. Eine Statuszeile über dem
Footer zeigt Notches, KI-Status und – bei aktiver Rauschunterdrückung –
„DENOISE 18 dB SPEECH +42.6 ms · -6.2 dB NN“ (Live-Absenkung und ob das Netz
oder der klassische Fallback arbeitet) bzw. „STANDBY“ in Analyze/Manual/Off.
Filter lassen sich per Doppelklick setzen, mit der
Maus ziehen, per Mausrad in Q ändern und per Rechtsklick einzeln löschen.
Der **MANAGER**-Knopf öffnet eine Liste aller Filter und die Feedback History:
Mehrfachauswahl, Duplizieren, Sperren, Gruppenlöschen, Sortieren, CSV-Import/
-Export, Undo/Redo sowie History-Export als CSV oder JSON.

Die zweite Ausbaustufe heißt **ResonanceAI**: ein trainiertes, kausales
CNN+GRU (ResonanceNet-S, 104 609 Parameter) liefert eine Bandmaske, die der
DSP-Engine als zusätzliche Evidenz dient. Die Gewichte sind direkt eingebettet
und laufen offline in C++; ein größeres Core-ML-Modell ist optional. Ohne
frische Maske fällt die Engine automatisch auf den reinen DSP-Pfad zurück.
Details in [docs/NEURAL_MODEL.md](docs/NEURAL_MODEL.md),
[training/README.md](training/README.md) und
[docs/resonance-ai.md](docs/resonance-ai.md). Der Vergleich mit professionellen
Feedback-Suppressoren und die offene Checkliste stehen in
[docs/professional-review.md](docs/professional-review.md).

Die optionale Rauschunterdrückung **Network B** nutzt ein zweites eingebettetes
Netz (NoiseNet-S, 104 609 Parameter), das je Band erkennt, ob eine gewollte
Quelle vorhanden ist; nur Bänder ohne Quelle werden mit geglätteten
Band-Gains abgesenkt. Stimmschutz-Kurve und Schwellen (Speech 0,85 / Vocals
0,50 / Music 0,25) halten Bänder mit Stimme, Gesang oder Musik unangetastet.
Netz B ist standardmäßig aus (0 dB, 0 Samples Latenz), in acht Werkspresets
voreingestellt und im Editor über **DENOISE** und **SPEECH / VOCALS / MUSIC**
steuerbar. Aktiv (nur Hunt/Dynamic) fügt sie 2047 Samples (42,65 ms bei
48 kHz) Latenz hinzu und meldet das dem Host; Details in
[AI_ARCHITECTURE.md](AI_ARCHITECTURE.md). Der Regler arbeitet in 1-dB-Schritten,
damit Anzeige und Audio-Wert immer übereinstimmen.

---

## Download & automatische Installation

**Ein Paket, alles automatisch:** [De-Feedback-Installer.pkg herunterladen](https://github.com/nrakowski155-lang/De-Feedback/releases/latest/download/De-Feedback-Installer.pkg)

Öffnen, installieren, fertig. Das kleine Bootstrap-Paket holt sich **während
der Installation** die aktuellen AU-/VST3-Bundles aus dem neuesten
GitHub-Release, prüft die SHA-256-Summen und installiert beide unter
`/Library/Audio/Plug-Ins/…`. Fehlt die Summendatei im Release, bricht die
Installation ab, statt ungeprüft zu installieren. Es enthält selbst keine
Plug-ins und bleibt daher nur wenige Kilobyte groß.

**Wieder deinstallieren:** [De-Feedback-Uninstall.pkg herunterladen](https://github.com/nrakowski155-lang/De-Feedback/releases/latest/download/De-Feedback-Uninstall.pkg)

Öffnen, installieren (Administratorpasswort), fertig. Das Paket entfernt AU und
VST3 aus `/Library/Audio/Plug-Ins/…`, räumt zusätzliche Benutzerkopien unter
`~/Library/Audio/Plug-Ins/…` ab und vergisst die Installer-Einträge, damit das
Plugin auch in keiner Plugin-Liste mehr auftaucht. Das trainierte Modell unter
`~/Library/Application Support/ResonanceAI/` bleibt als Nutzerdatum erhalten.
Danach Logic Pro neu starten.

> ### Wenn der Link 404 meldet
>
> GitHub antwortet mit **404 auf alles**, was in einem **privaten** Repository
> liegt – auch auf Release-Dateien. Der Link ist dann nicht kaputt, die Datei
> ist ohne Anmeldung nur unsichtbar. Zwei Wege:
>
> **A. Repository öffentlich machen** – danach funktioniert der Link dauerhaft
> für alle: Settings → General → ganz unten *Danger Zone* →
> *Change repository visibility* → *Make public*. Anschließend den
> [CI-Lauf](https://github.com/nrakowski155-lang/De-Feedback/actions/workflows/build-macos.yml)
> abwarten (ca. 10 Minuten); er legt das Release `latest` mit dem Paket an.
>
> **B. Ohne die Sichtbarkeit zu ändern:** im
> [Actions-Lauf](https://github.com/nrakowski155-lang/De-Feedback/actions/workflows/build-macos.yml)
> den neuesten grünen Lauf öffnen und unten unter *Artifacts*
> `De-Feedback-macOS` herunterladen. Darin liegen `De-Feedback.pkg` (enthält
> beide Plug-ins direkt) und `De-Feedback-Installer.pkg`. Das Herunterladen aus
> Actions verlangt eine GitHub-Anmeldung, die Installation danach nicht mehr.

Der Link zeigt auf das Rolling-Release `latest`, das bei jedem Push auf `main`
aktualisiert wird. Ein Tag wie `v1.1.0` erzeugt zusätzlich ein versioniertes
Release. Paket und Bundles sind ad-hoc signiert und nicht notarisiert – beim
ersten Öffnen ggf. Rechtsklick → **Öffnen**.

**Alternativ per Skript** (der `curl`-Download unten braucht ein öffentliches
Repository – bei einem privaten das Repo klonen und das Skript lokal starten):

```bash
curl -fsSL -o install-latest.sh \
  https://raw.githubusercontent.com/nrakowski155-lang/De-Feedback/main/scripts/install-latest.sh
bash install-latest.sh
```

Oder aus dem geklonten Repo:

```bash
./scripts/install-latest.sh                  # neuestes Release
./scripts/install-latest.sh --tag v1.1.0     # bestimmtes Release
./scripts/install-latest.sh --print-url      # nur die Download-URL
```

**Privates Repository:** Der Download braucht eine Anmeldung – auch für das
Skript selbst. Am einfachsten das Repo klonen und lokal starten:

```bash
git clone https://github.com/nrakowski155-lang/De-Feedback.git
cd De-Feedback
./scripts/install-latest.sh
```

Das Skript nutzt die GitHub CLI automatisch, wenn du einmalig `gh auth login`
ausgeführt hast; alternativ `GITHUB_TOKEN` mit Lesezugriff auf Releases setzen.
Das Paket lässt sich auch direkt auf der
[Releases-Seite](https://github.com/nrakowski155-lang/De-Feedback/releases)
herunterladen.

Das Rolling-Release `latest` wird bei jedem Push auf `main` aktualisiert; ein
versioniertes Release entsteht bei einem Tag:

```bash
git tag v1.1.0
git push origin v1.1.0
```

Angehängt werden `De-Feedback-Installer.pkg` (Bootstrap), `De-Feedback.pkg`
(vollständiger Installer), `De-Feedback-Uninstall.pkg`, beide Plugin-ZIPs und
`SHA256SUMS`. Die stabilen Namen sorgen dafür, dass
`/releases/latest/download/…` dauerhaft funktioniert.

---

## Was das Plugin macht

**Analyse**

* 2048-Punkt-FFT mit 256-Sample-Hop (5,33 ms Analyseintervall, 23 Hz
  Bin-Breite bei 48 kHz)
* 4096-Punkt-Bestätigungs-FFT alle 2 Hops (~11 ms): verfeinert die Frequenz
  (im Test 0,22 Hz Fehler bei 1237,4 Hz) und misst die Peak-Breite
* lokaler Spektralboden als 1/3-Oktav-Mittelwert, damit auch im vollen Mix ein
  schmaler Peak auffällt
* Peak-Picking mit parabolischer Interpolation
* Prüfung auf **Schmalbandigkeit** (ein Howl ist wenige Hz breit)
* **Harmonischen-Test**: hat der Peak Oberton-Verwandte (f/2, f/3, 2f, 3f), ist
  es mit hoher Wahrscheinlichkeit ein Instrument und kein Feedback
* **Wachstums-Test**: ein Howl baut sich über die Zeit auf, ein gehaltener Ton
  nicht. Die Steigung ist eine Kleinste-Quadrate-Regression über die letzten
  9 Frames (~48 ms), keine Differenz zweier Frames: ein Vibrato-Peak springt pro
  Frame um mehrere dB, ein aufbauender Howl steigt monoton. Zusätzlich wird der
  Anteil steigender Schritte geprüft (`riseRatio`)
* **Vorhersage-Spur (proaktiv)**: liegt ein schmaler, nicht-harmonischer Peak
  noch unter dem Programmpegel, seine gemessene Steigung (≥ 75 dB/s, ≥ 72 %
  steigende Frames) ihn aber in ~90 ms darüber bringt, wird sofort ein flacher,
  breiter Notch gesetzt – der Kreis ist gebremst, bevor der Howl hörbar ist.
  Die Tiefe richtet sich nach dem **vorhergesagten** Pegel (auf +12 dB gedeckelt),
  nicht nach dem aktuellen
* **Vorstufe (Onset-Spur)**: steigt ein schmaler, nicht-harmonischer Peak
  gegenüber dem Programm um ≥ 2 dB in ~43 ms, wird nach ~21 ms ein flacher,
  breiter Notch gesetzt (halbe Tiefe, Q × 0,6). Bleibt die Bestätigung aus,
  verschwindet die Kerbe nach ~96 ms wieder – Musik bekommt keinen Dauer-Notch
* **Schnellspur**: dominiert der Peak schon das Programm, liegt er deutlich über
  der Schwelle und steigt er noch, wird er nach einem Viertel der Attack-Zeit
  gesetzt statt nach der vollen (Steigung ebenfalls aus der Regression)
* **Nachvertiefung**: steigt der Howl trotz Kerbe weiter, folgt die Zusatztiefe
  der gemessenen Steigung (bis +12 dB, erster Ordnung). Ein solcher Follower
  kann nicht aufschaukeln – der alte Integrator hat übersteuert und für eine
  Sekunde ein Loch in die Stimme geschnitten – und er geht von selbst zurück,
  sobald der Kreis steht
* **Residual-Loop-Gain-Ausgleich**: was eine Kerbe nicht wegnimmt, ist Loop-Gain
  > 1. Liegt ein bestätigter, nicht-harmonischer Howl auch nach der Kerbe noch
  über dem Programmpegel, wird der Pegel kurzzeitig breitbandig um bis zu 6 dB
  abgesenkt (2 ms Attack, 150 ms Release). Das ist die einzige Maßnahme, die
  einen Kreis auch dann garantiert stabilisiert, wenn alle 24 Kerben belegt sind
  – und sie kann die Stimme nicht färben, weil sie nur bei einem erkannten Howl
  über dem Programmpegel greift
* **adaptives Pegel-Gate**: statt fester −60 dB relativ zum Programmpegel
  (Untergrenze −82 dB). In einer leisen Passage wird ein Howl ~20 dB tiefer
  erkannt, in einem lauten Mix schließt das Gate
* **ResonanceAI-Bandmaske** (optional): 64 Bänder × 256 Frames, asynchron im
  Worker-Thread berechnet, kann die Evidenz um bis zu +8 dB verstärken und bei
  ≥ 70 % Konfidenz den Music Guard überstimmen – aber nie eine Erkennung
  verhindern
* **rate-normierter KI-Eingang**: bei 96/192 kHz werden die AI-Frames
  dezimiert (jeder 2./4.) und die AI-FFT auf 4096/8192 verlängert. Das
  64-Frame-Fenster bleibt damit 1,37 s und das Analysefenster 42,7 ms lang,
  statt auf ein Drittel bzw. Viertel zu schrumpfen

**Unterdrückung**

* bis zu **24** Kerbfilter, gekoppelt stereo (links = rechts)
* **fixe Filter (LOCK)**: ein eingerungenes Set wird eingefroren und bleibt
  beim Speichern des Projekts erhalten; neue Rückkopplungen werden weiter
  dynamisch bekämpft
* RBJ-Peaking-Biquads; **automatischer Q** aus der gemessenen Peak-Breite
  (8–80, der WIDTH-Regler ist die Obergrenze) oder fester Q. Die
  Analysefenster-Breite wird vorher abgezogen, damit tiefe Resonanzen keine
  breite Kerbe und damit keine Stimme mitnehmen. Auto-Q startet bewusst
  breiter und schmalert sich erst, wenn der Howl sitzt – eine zu schmale
  Kerbe auf einem noch wandernden Howl würde ihn verfehlen
* **adaptive Tiefe**: nur so tief wie nötig (Prominenz + 4 dB, begrenzt durch
  den Depth-Regler)
* Tiefe bis −36 dB, Ein-/Ausblenden mit **3/80 ms**; die Filterkoeffizienten
  werden alle 32 Samples erneuert (schnell und trotzdem klickfrei)
* Notches werden bei Bedarf nachgeführt (langsame Retune) und bei vollem
  Speicher nur dann ersetzt, wenn der alte Howl nicht mehr aktiv ist

**Modi**

| Modus | Verhalten |
|---|---|
| `OFF` | bit-exakte Bypass, keine Analyse |
| `HUNT` | Live-Modus: erkennt und **hält** die Notches (kein Pumpen). Der klassische Soundcheck-/Bühnen-Modus. |
| `DYNAMIC` | Studio-Modus: gibt einen Notch wieder frei, wenn die Kopplung länger als die Release-Zeit weg ist. |
| `ANALYZE` | erkennt und zeigt Kopplungen an, lässt das Audio aber unverändert. Für Soundcheck und Diagnose. |
| `MANUAL` | keine Erkennung, nur die von Hand gesetzten Filter. |

**18 Werkspresets** decken Live-Gesang, Monitor, Studio, Sprache, Chor, Gitarre,
Schlagzeug, Klavier, Bläser, Streicher, Worship, Theater, Konferenz, Podcast,
Singer-Songwriter, Maximal-Schutz und den Ring-Out ab. Sie setzen nur die
bestehenden Parameter und lassen sich als Ausgangspunkt weiter verändern.

---

## Bauen (macOS)

Voraussetzungen:

* macOS 11 oder neuer, Xcode + Command Line Tools
* CMake ≥ 3.22
* Internetzugang für den JUCE-Download (oder eine lokale JUCE-Kopie)

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 8
```

Mit lokalem JUCE-Checkout statt Download:

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DJUCE_PATH=/pfad/zu/JUCE
cmake --build build -j 8
```

Ergebnis (JUCE legt die Konfiguration als Ordner ab, z. B. `Release/`):

```
build/DeFeedback_artefacts/Release/AU/De-Feedback.component
build/DeFeedback_artefacts/Release/VST3/De-Feedback.vst3
build/DeFeedback_artefacts/Release/Standalone/De-Feedback.app
```

Die verwendeten `juce_add_plugin`-Optionen sind gegen die CMake-API von
JUCE 8.0.9 geprüft: `FORMATS AU VST3 Standalone`, `AU_MAIN_TYPE
kAudioUnitType_Effect`, `VST3_CATEGORIES Fx`, `COPY_PLUGIN_AFTER_BUILD`, die
MIDI-/Editor-Flags und die 4-Zeichen-Codes (`Dfbk` / `Dfb1`, je genau ein
Großbuchstabe, damit auch GarageBand sie akzeptiert). Der AU-Export-Prefix wird
von JUCE automatisch zu `De_FeedbackAU` bereinigt.

Alternativ direkt in Xcode öffnen: `cmake -B build -G Xcode` und
`open build/DeFeedback.xcodeproj`.

Gepinnt ist JUCE 8.0.9 (siehe `CMakeLists.txt`). Falls eine sehr neue
Xcode-Version damit Probleme macht, zuerst `GIT_TAG` auf eine neuere
JUCE-Version heben und die Compiler-Meldungen prüfen – die hier genutzten
JUCE-APIs sind über 7/8/9 hinweg stabil.

`COPY_PLUGIN_AFTER_BUILD` ist aktiv, das AU landet also automatisch in
`~/Library/Audio/Plug-Ins/Components/`. Falls macOS das Bundle blockiert:

```bash
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/De-Feedback.component
codesign --force --deep -s - ~/Library/Audio/Plug-Ins/Components/De-Feedback.component
killall -9 AudioComponentRegistrar 2>/dev/null
```

Validieren:

```bash
auval -v aufx Dfb1 Dfbk
```

In Logic Pro: Spur → Audio FX → Audio Units → **De-Feedback Audio** →
**De-Feedback**. Logic cached Plugins; nach einem neuen Build Logic einmal
neu starten.

### Automatischer macOS-Build (GitHub Actions)

`.github/workflows/build-macos.yml` läuft bei jedem Push auf `main`, bei Pull
Requests und manuell (`workflow_dispatch`). Der Job baut auf `macos-15` ein
Universal-Binary (arm64 + x86_64), führt die DSP-, Noise- und State-Tests aus, installiert das AU
über `scripts/install-macos.sh`, validiert es mit `auval`, deinstalliert es
wieder über `scripts/uninstall-macos.sh`, baut Installer-/Deinstaller-Pakete und
lädt alles als Artifact hoch:

* `De-Feedback-AU-macOS-universal.zip`
* `De-Feedback-VST3-macOS-universal.zip`
* `De-Feedback-<version>.pkg` (Installer, systemweit)
* `De-Feedback-Uninstall-<version>.pkg` (Deinstaller)
* `De-Feedback-Installer.pkg` (Bootstrap, lädt beim Installieren das Release)

Zusätzlich prüft der Lauf die Skripte (`bash -n`) und führt einen Smoke-Test der
Trainings-Pipeline aus: 12 synthetische Patches mit Shape-, Wertebereichs- und
Positiv-Label-Prüfung. Damit ist `training/synthesize.py` nicht nur syntaktisch
abgesichert. Das VST3 wird zusätzlich mit **pluginval 2.0.0-beta3** (Stufen 5–10,
ohne GUI-Tests) auf Lifecycle, Zustand, Parameter und Audio geprüft; ein
Fehlschlag bricht den Lauf ab. Stufe 9 prüft, dass `processBlock` nicht
allokiert; Stufe 10 hat in beta3 keinen weiteren Test und läuft trotzdem mit. Im Lauf **#29** (Commit `5155339`) waren Universal-Build,
121 DSP-Checks, pluginval, Installer-Tests und das Rolling-Release grün; alle
fünf Release-Assets stimmen mit `SHA256SUMS` überein. Der aktuelle lokale Stand
hat **224 DSP-Checks, 33 Noise-Checks und 73 State-Checks (28 Codec + 45
AudioProcessor)**. Die CI führt DSP-, Noise- und State-Tests aus und prüft
Universal-Build, pluginval Stufen 5–10, auval, Installer und Rolling-Release;
den jeweils letzten Stand zeigt der Actions-Tab.

Die Bundles werden ad-hoc signiert (`codesign -s -`), aber **nicht notarisiert**.
Nach dem Download aus GitHub die Quarantäne entfernen:

```bash
xattr -dr com.apple.quarantine De-Feedback.component
```

Lokal lässt sich derselbe Build ohne Installationsschritt nachstellen:

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" \
    -DDEFB_COPY_PLUGIN_AFTER_BUILD=OFF
cmake --build build -j 4
```

### Windows / Linux

Für VST3 und Standalone baut derselbe Befehl auch ohne Apple-Toolchain
(AU wird dann nicht erzeugt, weil Audio Units macOS-only sind):

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 8
```

### Installation (Skript oder .pkg)

**Skript** – findet das gebaute Bundle automatisch, kopiert AU und VST3,
entfernt die Quarantäne, signiert ad-hoc und validiert das AU:

```bash
./scripts/install-macos.sh
./scripts/install-macos.sh --from ~/Downloads/De-Feedback-AU-macOS-universal.zip
./scripts/install-macos.sh --system          # /Library, mit sudo
```

Optionen: `--sign "Developer ID Application: …"` für eine echte Signatur,
`--skip-auval`, `--help`. Ohne `--system` landet alles in
`~/Library/Audio/Plug-Ins/…` – dafür ist kein sudo nötig.

**Paket** – aus demselben Build, inklusive Deinstaller:

```bash
./scripts/build-pkg.sh
# dist/De-Feedback-1.2.0.pkg
# dist/De-Feedback-Uninstall-1.2.0.pkg

sudo installer -pkg dist/De-Feedback-1.2.0.pkg -target /
```

Das Installer-Paket legt AU und VST3 systemweit unter
`/Library/Audio/Plug-Ins/…` ab. Das Deinstaller-Paket entfernt beide wieder,
inklusive Benutzerkopien und Installer-Einträgen:

```bash
sudo installer -pkg dist/De-Feedback-Uninstall-1.2.0.pkg -target /
```

Mit `--sign "Developer ID Installer: …"` werden die Pakete signiert; ohne
Zertifikat sind sie unsigniert (lokal trotzdem installierbar).

**Deinstallieren:**

```bash
./scripts/uninstall-macos.sh            # Benutzerinstallation
./scripts/uninstall-macos.sh --system   # /Library
./scripts/uninstall-macos.sh --all      # beides
```

Ein trainiertes KI-Modell unter `~/Library/Application Support/ResonanceAI/`
bleibt bewusst erhalten – das sind Nutzerdaten, keine Plugin-Dateien.

---

## Demo (Vorher/Nachher)

[demo/de_feedback_before_after.wav](demo/de_feedback_before_after.wav) –
18,1 s, 48 kHz, 16 Bit, stereo:

| Zeit | Inhalt |
|---|---|
| 0:00.0–0:00.6 | Stille |
| 0:00.6–0:08.6 | **vorher**: Musikbett + drei aufbauende Rückkopplungen (640, 1180, 1730 Hz) |
| 0:08.6–0:10.1 | Pause |
| 0:10.1–0:18.1 | **nachher**: identisches Material durch die Engine (HUNT, 18 dB Tiefe, Q 16) |

Im letzten Abschnitt gemessen: **12,6 dB** bei 640 Hz, **18,7 dB** bei 1180 Hz,
**18,1 dB** bei 1730 Hz. Die Engine setzt die Notches auf 639,5 / 1180,1 /
1729,8 Hz (Auto-Q 16 bei WIDTH 16) und zusätzlich einen auf 904,5 Hz. Die ersten
Sekunden des nassen Teils zeigen bewusst den Hunt-Vorgang, bis die Notches
greifen. **Diese WAV-Datei ist eine historische Aufnahme vor dem G13-Fix:**
der 904,5-Hz-Notch war der Fehlalarm. Der aktuelle Build setzt ihn nicht mehr
(Regressionstest: 0 Notches bei drei Pegeln).

Neu rendern:

```bash
g++ -O2 -std=c++20 -I Source/dsp demo/render_demo.cpp \
    Source/dsp/DeFeedbackEngine.cpp -o demo_render
./demo_render
```

---

## Bedienung in Logic (Live)

1. Plugin auf den Kanal, in dem die Kopplung entsteht (meist Gesangsmikrofon
   bzw. Monitor-Bus), **nicht** auf den Master.
2. Modus **HUNT**, Depth ca. 18 dB, Q ca. 16, Attack 60 ms, Music Guard an.
3. Monitore auf Show-Pegel, Gain langsam aufdrehen, bis es pfeift. Das Plugin
   setzt pro Frequenz einen Notch und hält ihn.
4. **LOCK** drücken, sobald das Set sitzt. Die Filter bleiben dann auch nach
   einem Neustart des Projekts erhalten; neue Howls werden weiter erkannt.
5. Vor dem nächsten Song ggf. **CLEAR** – danach HUNT einfach stehen lassen.
6. Für Aufnahmen/Studio: **DYNAMIC**, dann lösen sich Notches wieder, wenn die
   Kopplung verschwindet.
7. **MANAGER** öffnen, um Filter zu sortieren, zu sperren, zu duplizieren oder
   die Liste als CSV zu sichern; die Feedback History lässt sich dort als CSV
   oder JSON exportieren.

Das Feedback-Modul hat **0 Latenz** (kein Lookahead) und ist auch im
Monitoring einsetzbar. Die optionale Noise-Stufe (Network B) ist bei 0 dB
inaktiv und ebenfalls 0 Samples; aktiv (Hunt/Dynamic) meldet das Plugin
2047 Samples = 42,65 ms bei 48 kHz an den Host. Die Statuszeile zeigt die
wirksame Latenz; in Analyze, Manual und Off ist die Stufe inaktiv (STANDBY).

### Parameter

| Parameter | Bereich | Default | Bedeutung |
|---|---|---|---|
| Mode | Off / Hunt / Dynamic / Analyze / Manual | Hunt | Betriebsart |
| Sensitivity | 3–24 dB | 9 dB | Wie weit muss ein Peak über dem lokalen Spektralboden liegen? |
| Notches | 1–24 | 8 | Maximale Anzahl Kerbfilter |
| Depth | 3–36 dB | 18 dB | Maximale Absenkung pro Notch (adaptiv: so tief wie nötig) |
| Width (Q) | 2–80 | 16 | Höher = schmaler; bei Auto Q die Obergrenze |
| Attack | 10–2000 ms | 60 ms | Wie lange muss ein Peak bestehen? (dominante, steigende Howls früher) |
| Release | 0,1–20 s | 2,5 s | Nur im Dynamic-Modus |
| Low / High | 30–800 Hz / 2–20 kHz | 40 Hz / 16 kHz | Analyse- und Filterbereich |
| Music Guard | an/aus | an | Harmonischen-/Wachstums-/Pegelprüfung |
| AI Assist | an/aus | an | ResonanceAI-Bandmaske als zusätzliche Evidenz |
| Auto Q | an/aus | an | Q aus der gemessenen Peak-Breite (4096-FFT), begrenzt durch Width |
| Noise Reduction | 0–24 dB (1-dB-Schritte) | 0 dB (OFF) | Network-B-Rauschunterdrückung; 0 dB = Bypass mit 0 Samples Latenz |
| Noise Mode | Speech / Vocals / Music | Speech | Schutzschwelle 0,85 / 0,50 / 0,25 und Kappung 100 / 80 / 50 % der Absenkung |

**Fixe Filter:** Der LOCK-Schalter friert alle aktuell aktiven Filter ein. Ein
fixer Filter wird nicht nachgestimmt, nicht vertieft, nicht freigegeben und
nicht von einem neuen Howl verdrängt. Er bleibt im Host-Zustand erhalten, also
auch nach dem Schließen und erneuten Öffnen des Projekts. Neue Rückkopplungen
bekommen weiterhin dynamische Filter, solange das Notch-Budget reicht. Ein
zweiter Druck auf LOCK gibt die Filter wieder frei; CLEAR löscht alle.

**Filter von Hand:** Doppelklick ins Spektrum setzt einen festen Filter auf
diese Frequenz (Tiefe und Q kommen aus den Reglern). Ziehen verschiebt ihn und
ändert die Tiefe, das Mausrad ändert Q, Rechtsklick löscht ihn. Die gelbe
Summenkurve zeigt, was alle Filter zusammen mit dem Signal machen.

Der **MANAGER** listet alle aktiven Filter mit ID, Frequenz, Tiefe, Q und Typ.
Mehrere Zeilen lassen sich markieren und gemeinsam löschen, sperren oder
duplizieren. SORT wechselt die Reihenfolge; EXP/IMP schreibt bzw. liest die
Filterliste als CSV. EXP/IMP dient als **Raumprofil**: Es speichert nur feste
Filter; der Dateiname ist der Profilname. UNDO/REDO nimmt die letzten 20
Bearbeitungen zurück. Die
rechte Hälfte zeigt die Feedback History; CSV/JSON exportiert sie in den
Dokumente-Ordner, CLEAR leert sie. Die History ist ein Protokoll, keine
Audiofunktion.

Bei Rückkopplung im Bass (z. B. Kontrabass, Bass-Amp) ggf. Low auf 60–80 Hz
setzen, damit musikalische Grundtöne nicht als Feedback gelten.

---

## ResonanceAI (KI-Stufe)

**ResonanceNet-S ist trainiert und eingebettet.** Das Plugin enthält ein
kausales CNN+GRU mit **104 609 Parametern** (float32, ca. 0,42 MB) direkt im
Binary. Es braucht kein Core ML, kein macOS und keine Internetverbindung:

```
64 Bänder × 64 Frames (jede 4. Frame aus dem 64×256-Patch)
   + Wachstumskanal (Pegel − Pegel vor 32 Frames)
   → Conv1d 2→16 (Kernel 3 über Bänder) → ReLU
   → Conv1d 16→16 → ReLU
   → GRU 32 Hidden Units, kausal
   → Sigmoid: Bandmaske [64] + Clip-Wahrscheinlichkeit [1]
```

Der DSP erzeugt alle 16 Hops ein 64-Band-Spektrumpatch (256 Frames,
band-major, letzter Frame = aktuell) und veröffentlicht es über einen Seqlock.
Ein Worker-Thread kopiert den Patch, führt das Modell aus und postet die
Bandmaske über eine lock-free SPSC-Queue zurück. Die Engine liest sie im
Analyseframe: eine Maske jünger als 500 ms erhöht die Prominenz um bis zu
+8 dB; ab 70 % Konfidenz darf sie den Music Guard überstimmen. Ein Veto („Maske
sagt kein Feedback“) gibt es bewusst nicht – das Modell darf keinen echten
Howl verhindern. Modellwahl: installiertes Core ML → ResonanceNet-S →
Built-in-Heuristik. Die Statuszeile zeigt `NEURAL`, `CORE ML` oder `BUILTIN`.

**Gemessen** (Details in [docs/NEURAL_MODEL.md](docs/NEURAL_MODEL.md)):

| Metrik | ResonanceNet-S | Built-in |
|---|---|---|
| Band-Precision (Hold-out, 400 Patches) | **0,835** | 0,366 |
| Band-Recall | **0,898** | 0,656 |
| Band-F1 | **0,865** | 0,470 |
| Clip-FPR | **0,021** | 0,846 |

Im C++-Ablationstest mit 32 echten Engine-Patches trennt das Netz wachsende
Resonanzen von gehaltenen Harmonischen (F1 1,00, FPR 0,00); die Heuristik
markiert jede gehaltene Harmonische (FPR 1,00). Die C++-Inferenz stimmt bis
auf 1,8e-7 mit PyTorch überein (float32-Rundung) und braucht in dieser VM
8,30 ms pro Patch, außerhalb des Audio-Callbacks.

**Training:** `training/train_neural.py` erzeugt den synthetischen Datensatz,
trainiert 34 Epochen auf CPU, validiert und exportiert die Gewichte nach
`Source/ai/NeuralWeights.h` und die Referenzvektoren nach
`tests/NeuralReference.h`. Der Lauf ist reproduzierbar; die Daten stammen
vollständig aus diesem Repository, es gibt keine fremden Aufnahmen.

**Grenze:** Der Datensatz ist synthetisch. Precision/Recall auf echten Bühnen
ist damit nicht belegt; reale Raum- und Mikrofonaufnahmen fehlen. Das ist der
wichtigste offene Punkt vor einem kommerziellen Release.

**Optional: größeres Core-ML-Modell.** `training/model.py` beschreibt weiterhin
ein CNN+GRU mit ca. 1,21 Mio. Parametern (FP16, Core ML). Es wird nur genutzt,
wenn ein trainiertes `ResonanceFeedback.mlmodelc` installiert ist; sonst läuft
ResonanceNet-S. Installation:

```bash
mkdir -p ~/Library/Application\ Support/ResonanceAI
cp -R ResonanceFeedback.mlmodelc ~/Library/Application\ Support/ResonanceAI/
```

Alternativ `RESONANCE_AI_MODEL=/pfad/ResonanceFeedback.mlmodelc` setzen;
`RESONANCE_AI_COMPUTE_UNITS=1|2|3` wählt CPU / CPU+NE / alle Einheiten.
Dieses große Modell ist **nicht** Teil des hier dokumentierten Trainings.

---

## Tests

Der DSP-Kern ist framework-frei und lässt sich überall bauen:

```bash
g++ -O2 -std=c++20 -I Source -I Source/dsp -I Source/ai -I tests \
    tests/dsp_test.cpp Source/dsp/DeFeedbackEngine.cpp Source/ai/MaskModel.cpp \
    Source/ai/NeuralMaskModel.cpp -o defb_tests
./defb_tests
```

Geprüft werden unter anderem:

* FFT-Amplitude und Fenster-Normierung
* bit-exakter Bypass
* eine Koppelfrequenz bei 1 kHz, die exponentiell aufbaut → Notch sitzt auf
  ±25 Hz, der Ton wird um **17,9 dB** abgesenkt, das Programm bleibt erhalten
* drei gleichzeitige Howls (350 / 1450 / 3200 Hz) → drei Notches
* 12 s realistisches Programmmaterial (Oberton-Instrumente, Akkordwechsel,
  Drums) → **keine** Fehlauslösung
* 6 s statisches Programm und 8 s reines Rauschen (−44 dBFS) → **bit-exakt**
  unverändert, kein Notch, kein Pegel-Eingriff (die „null Einfluss auf die
  Stimme"-Garantie, messbar)
* Ansprechzeit: ein in 50 ms aufbauender Howl ist nach **40 ms** um 6 dB
  abgesenkt (vorher 60 ms)
* **geschlossener Kreis** (Mikro → Plugin → PA → Raumresonanz → Mikro) mit
  2,4-fachem Loop-Gain (+7,6 dB über der Pfeifschwelle): ohne Plugin pfeift er
  (0,25 Amplitude, Peak 1,10), mit Plugin 0,001 (Peak **0,19**, vorher 0,89)
* **maximale Lautstärke**: derselbe Kreis mit 5,6-fachem Loop-Gain
  (**+15 dB** über der Schwelle) → Howl 0,161 ohne Plugin, **0,0001** mit
* Bandgrenzen: Howl bei 90 Hz und bei 15 kHz (Nachbarfenster am Array-Rand,
  früher ein Indexüberlauf) → 11,9 dB bzw. 17,9 dB Absenkung
* Dynamic-Modus gibt den Notch frei, wenn die Kopplung weg ist
* 4096er-Bestätigung: 1237,4 Hz auf **0,22 Hz** genau, Auto-Q bis 80 (WIDTH 80)
* Extremwerte (24 Notches, −36 dB, Q 80, 96 kHz) bleiben stabil und endlich
* Rechenbudget: 8 s Stereo mit aktiven Notches in ~0,19 s = **41,8×
  Echtzeit** auf einem Kern
* 64 × 256-Patch: Revision, Wertebereich 0…1, Signalanteil
* Masken-Vertrag: frische Maske wird übernommen, Modell und Konfidenz gemeldet
* ResonanceNet-S: C++-Inferenz gegen PyTorch-Referenz → maximale Abweichung
  **1,8e-7**, drei Hold-out-Patches
* ResonanceNet-S: Inferenz **8,30 ms/Patch** auf 2 vCPUs, außerhalb des
  Audio-Callbacks
* Ablation auf 32 Engine-Patches: Netz **F1 1,00, FPR 0,00**; Heuristik
  F1 0,67, FPR 1,00 (gehaltene Harmonische werden als Feedback markiert)
* Hold-out (400 Patches): Band-F1 **0,865**, Clip-FPR **0,021** (Heuristik
  0,470 / 0,846)
* neurales Modell über den Worker-Pfad auf 8 s Musik → **keine** Fehlauslösung
* Built-in-Modell: Stille → niedrige, schmaler Peak → hohe Konfidenz
* KI-Maske setzt eine gehaltene Resonanz, die der DSP allein verwirft
* Built-in-Maske über den Worker-Pfad auf 12 s Musik → **keine** Fehlauslösung
* Sample-Rate-Normierung: 48/96/192 kHz halten Patch 1,365 s und AI-FFT
  2048/4096/8192; nach 1 s sind die ältesten Frames noch leer
* Hochrate-Ablation: je 12 echte Engine-Patches bei 96/192 kHz → **F1 1,00,
  FPR 0,00**; AI-Analyse **15,8×/7,6×** Echtzeit auf 2 vCPUs
* Feedback History: Erkennung, Release, CLEAR und Frequenz werden erfasst;
  CSV/JSON valide; Filter-CSV-Roundtrip mit Q, Tiefe und Flags
* manuelle Filter: setzen, verschieben, Q ändern, löschen, wiederherstellen
* LOCK: zwei feste Filter bleiben stehen, wenn ein neuer Howl dazukommt
* fester Zustand: nur gesperrte Filter werden gespeichert, dynamische nicht
* Koeffizienten-Smoothing: ein verschobener fester Filter erreicht die neue
  Frequenz und die volle Tiefe (−24 dB gemessen), statt dazwischen zu frieren
* keine Allokation im Audio-Callback: 44,1/48/96 kHz, Blöcke 64/256/1024,
  manueller Filter und Host-State-Restore laufen im Callback ohne `new`
* Reset entfernt alle Notches

Der Host-Zustand hat einen eigenen Roundtrip-Test (`tests/state_test.cpp`,
CMake-Ziel `defb_state_tests`): Parameter, Preset-Index und die gespeicherten
festen Filter werden gespeichert, verändert und wieder geladen. Der volle Test
prüft am echten `DeFeedbackAudioProcessor` auch, dass `processBlock` nicht
allokiert (pluginval Stufe 9). Der volle Test
läuft gegen den echten `DeFeedbackAudioProcessor` in der macOS-CI. Ohne
JUCE-Audiogeräte lässt sich der Codec-Teil lokal bauen (JUCE-Checkout nötig):

```bash
g++ -O1 -std=c++20 -I "$JUCE/modules" -I Source \
    -DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 -DJUCE_USE_CURL=0 -DJUCE_WEB_BROWSER=0 \
    -DJUCE_MODULE_AVAILABLE_juce_core=1 -DJUCE_MODULE_AVAILABLE_juce_events=1 \
    -DJUCE_MODULE_AVAILABLE_juce_data_structures=1 \
    "$JUCE/modules/juce_core/juce_core.cpp" \
    "$JUCE/modules/juce_core/juce_core_CompilationTime.cpp" \
    "$JUCE/modules/juce_events/juce_events.cpp" \
    "$JUCE/modules/juce_data_structures/juce_data_structures.cpp" \
    tests/state_test.cpp -o /tmp/defb_state_codec -ldl -lpthread
/tmp/defb_state_codec
```

Aktueller Stand: **224 DSP-Checks, 33 Noise-Checks und 73 State-Checks (28
Codec + 45 AudioProcessor), 0 Fehler**. Die AudioProcessor-Stufe wurde in der
Linux-VM mit JUCE 8.0.9 gebaut und ausgeführt; die macOS-CI baut und fährt sie
ebenfalls. Sie prüft zusätzlich, dass `processBlock` – auch mit aktiver
Noise-Stufe – nicht allokiert, und dass die gemeldete Latenz bei Preset-,
Modus- und dB-Wechsel zwischen 0 und 2047 Samples wechselt.

---

## Wie es intern funktioniert

`Source/dsp/DeFeedbackEngine.*` ist der komplette DSP-Algorithmus, ohne JUCE.
`Source/ai/*` enthält den Modell-Vertrag, die eingebetteten Gewichte
(`NeuralWeights.h`), die C++-Inferenz (`NeuralMaskModel.cpp`), die Built-in-Maske,
die Lock-free-Queue und die Core-ML-Bridge. `Source/PluginProcessor.*` ist die
Host-Anbindung (Parameter, Busse, State, AI-Worker), `Source/PluginEditor.*`
die Oberfläche.

Signalfluss pro Block:

```
Eingang ──┬─► 2048-FFT (nur lesen) ─► Kandidaten ─► Tracker ─► Notch-Ziele
          │        │                                     ▲
          │        └─► 64×256-Patch (seqlock) ─► AI-Worker ─► Bandmaske (SPSC)
          └─► Kerbfilter (max. 24) ─► Residual-Trimm (≤ 6 dB) ─► Ausgang
```

Der Audio-Thread alloziert nicht, wartet nie auf die KI und nimmt keine Locks:
Der Patch wird über einen Seqlock veröffentlicht, die Maske kommt über eine
lock-free Single-Producer/Single-Consumer-Queue zurück. Ist die Maske älter als
500 ms, arbeitet die Engine unverändert rein DSP-basiert.

Fixe Filter und der Host-Zustand: LOCK schreibt die aktuellen Filter in das
`NOTCHES`-Kind des Plugin-Zustands. Nur gesperrte Filter werden gespeichert –
ein dynamischer Notch ist per Definition vorübergehend und wird nach dem
Laden neu erkannt. Beim Laden werden die Filter mit einer kurzen Einblendung
aufgebaut, nicht hart gesetzt.

Die Analyse läuft bewusst **vor** den Filtern auf dem echten Eingangssignal:
Das Plugin „hört" die Kopplung also weiter, auch wenn der Notch sie schon
absenkt. Deshalb bleibt der Notch im Hunt-Modus stabil stehen, statt
endlos auf- und zuzumachen.

---

## Grenzen

* Ein einzelner, sehr lauter, gehaltener Sinus (z. B. ein reiner Synth-Pad ohne
  Obertöne) ist physikalisch nicht von einem Howl zu unterscheiden. Music Guard,
  Sensitivität und der Frequenzbereich sind die Stellschrauben dagegen.
* Zwei Howls, die enger als ca. 1/40 Oktave beieinander liegen, teilen sich
  einen Notch.
* Bei extremem Gain greift zusätzlich der Residual-Trimm: eine kurzzeitige
  breitbandige Absenkung von maximal 6 dB, aber nur solange ein bestätigter,
  nicht-harmonischer Howl auch nach der Kerbe noch über dem Programmpegel liegt.
  Das ist Absicht – ohne sie gäbe es keine Garantie für „nie eine Kopplung“.
* Die Analyse läuft mit 5,33 ms Hop und 42,7 ms Fenster. Ein Howl, der schneller
  als in ~10 ms von unhörbar auf Vollpegel springt, ist physikalisch früher da,
  als jede Analyse ihn sehen kann; der Residual-Trimm fängt ihn trotzdem ab.
* Das Plugin bekämpft die **Symp­tome** an der Insert-Stelle. Mikrofonierung,
  Monitor-EQ und Gain-Struktur bleiben die eigentliche Lösung.
* Audio Units lassen sich nur auf macOS bauen. In der Entwicklungsumgebung dieses
  Projekts (Linux-Container) wurde der DSP-Kern vollständig kompiliert und
  getestet; ein AU-Bundle wurde dort nicht gelinkt, dafür ist Xcode nötig. Die
  Core-ML-Bridge ist macOS-only und wurde hier nur reviewt, nicht kompiliert.
* Das eingebettete Modell wurde ausschließlich auf synthetischen Daten
  trainiert. Auf echten Stimmen, Chören und Räumen ist die Trefferquote
  **nicht** gemessen; dafür fehlen lizenzierte Aufnahmen. Bis dahin bleibt der
  DSP-Pfad die Sicherheitsebene, die KI nur zusätzliche Evidenz.
* Die Inferenz des eingebetteten Netzes ist mit 8,30 ms/Patch auf 2 vCPUs
  gemessen (außerhalb des Audio-Callbacks). M3-p95, Speicher, CPU-Anteil,
  Dropouts und die Latenz in Logic sind **nicht** gemessen. Die GUI wurde in
  der Linux-VM offscreen mit JUCE 8.0.9 gerendert und bei 840×580 und 672×464
  gesichtet; die native macOS-Darstellung in Logic und ein Hörtest stehen aus.
  Netz B (NoiseNet-S) ist rein synthetisch trainiert; Felddaten fehlen.

## Lizenz

MIT (siehe `LICENSE`). JUCE steht unter der AGPLv3 bzw. einer kommerziellen
JUCE-Lizenz; für eine kommerzielle Veröffentlichung des Plugins ist eine
JUCE-Lizenz erforderlich.
