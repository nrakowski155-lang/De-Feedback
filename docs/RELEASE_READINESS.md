# Release Readiness

Version 1.2.0, Kanal `latest` (Rolling-Release).

## Erfüllt

| Kriterium | Nachweis |
| --- | --- |
| DSP-Korpus ohne Fehler | 121 Checks, 0 Fehler |
| Bekannter Fehlalarm G13 | behoben, Regressionstest im Korpus |
| Geschlossener Kreis stabil | 0,000 vs. 0,252, Spitze nicht erhöht |
| Reaktion < 150 ms | 70 ms gemessen |
| Echtzeit-Regeln | Code-Durchsicht, keine Allokation/Sperre im Callback |
| Zustand/Presets | State-Roundtrip-Tests grün |
| Installer/Uninstaller | vorhanden, in der CI gebaut (macOS) |

## Blocker (extern)

| Blocker | Wirkung | Nötig |
| --- | --- | --- |
| Kein macOS/Xcode hier | pluginval Stufe 8/10, AU-Val, GUI-Test, Hörtest nicht ausgeführt | macOS-Runner (CI vorhanden) |
| Keine Zertifikate | keine Developer-ID-Signatur, keine Notarisierung | Apple-Zertifikat + Zugangsdaten |
| Keine Raumaufnahmen | kein praxisvalidiertes KI-Modell | lizenzierte Aufnahmen |
| Kein Windows-Build | Windows-Installer, ASIO/WASAPI ungeprüft | Windows-Runner |

## Bewertung

Technisch release-fähig für den DSP-Kern und die macOS-Pipeline, **nicht**
als kommerziell freigegebenes Produkt: Signaturen, pluginval-Stufen und reale
Praxisdaten fehlen. De-Feedback ist kein alleiniger Gehör- oder
Lautsprecherschutz.
