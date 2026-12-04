# De-Feedback Produktwebseite

Live: https://de-feedback.web.app/

Statische, deutschsprachige Produktseite in `public/`; HTML, CSS und JavaScript sind die Autorenquellen. Kein Build und keine npm-Abhängigkeiten erforderlich. Das Plugin wird nicht verändert. Firebase-Projekt und Hosting-Site sind ausschließlich `de-feedback`.

## Lokal starten und prüfen

```sh
python3 -m http.server 5178 --bind 127.0.0.1 --directory website/public
node --check website/public/app.js
python3 website/scripts/verify.py
```

Dann http://127.0.0.1:5178 öffnen. Vorschau-Modi, FAQ und Datenschutzdialog prüfen. Die Darstellung verarbeitet kein Audio und greift nicht auf das Mikrofon zu.

## Downloads

Die beiden HTML-Downloadlinks verwenden GitHubs `releases/latest/download/` und die festen Assetnamen:

- `De-Feedback-Installer.pkg`
- `De-Feedback-Uninstall.pkg`

Dadurch werden keine Binärdateien nach Firebase kopiert. Ein neues öffentliches, als latest ausgewähltes GitHub-Release muss beide Dateien unter denselben Namen enthalten. Die vorhandene macOS-Release-Pipeline publiziert diese Dateien. Kein erneutes Website-Deployment ist für Plugin-Updates erforderlich. Die installierten Plugins erhalten dadurch keinen automatischen Hintergrund-Updater.

Optional lädt die Seite Metadaten vom öffentlichen GitHub-API-Endpunkt `releases/latest`, um das Aktualisierungsdatum der Pakete anzuzeigen. Bei Rate-Limit, Zeitüberschreitung oder ausgeschaltetem JavaScript funktionieren die direkten Downloadlinks weiter. Keine GitHub-Zugangsdaten werden benötigt.

## Veröffentlichen

Aus der Repositorywurzel, mit Firebase-CLI-Anmeldung und Node 24 oder neuer:

```sh
npx firebase-tools deploy --only hosting --project de-feedback
```

Alternativ den verbundenen Firebase-Hosting-Deploy verwenden. Immer Projektverzeichnis und Projekt-ID kontrollieren. Die Konfiguration enthält ausschließlich Hosting; es werden keine Auth-, Datenbank- oder Functions-Ressourcen deployed. `.firebase/` und Debuglogs sind ignoriert. Keine Zugangsdaten einchecken.

## Gestaltung

Die Palette stammt aus `Source/PluginEditor.h`: Hintergrund `#0d1016`, Panels `#141922` / `#1b222d`, Linien `#28313f`, Text `#e8eef7`, Türkis `#36d3bd`, Filtermarkierungen `#ffa04a`. Systemschrift, große linksbündige Typografie und eine nachgezeichnete Plugin-Oberfläche bestimmen die Gestaltung. Die Produktillustration ist als solche gekennzeichnet.

## Validierungsstand · 4. Dezember 2026

- JavaScript-Syntaxprüfung und statische Prüfung der lokalen Ressourcen/Downloadziele.
- Browserprüfung: Desktop (1440 px), Smartphone (390 px), zusätzlich 320 px auf horizontalen Überlauf.
- Moduswechsel Off/Hunt/Dynamic, ausklappbare FAQ, Datenschutzdialog inklusive Escape.
- GitHub-Release enthält beide benötigten Pakete; direkte Downloadziele erreichbar.
- Keine Installation/Deinstallation von Plugins als Teil der Website-Tests.

Deployment am 4. Dezember 2026 erfolgreich: Firebase-Hosting-Version
`b613141281f3ac56`, https://de-feedback.web.app/ antwortet mit HTTP 200.
Das ausgelieferte JavaScript stimmt per SHA-256 mit der geprüften Quelle überein.
Quellen: Branch `codex/product-website`, Pull Request
https://github.com/nrakowski155-lang/De-Feedback/pull/2.
