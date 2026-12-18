# Analyse der Scan-Stabilität, Firmware 0.2.0

Stand: 11.12.2026. Zielgerät: ESP32-D0WD-V3, Revision 3.1, zuletzt
192.168.0.107. Unverändert: GC9A01-Anzeige, Rotation 2, sämtliche GPIOs,
TCP 8080, UDP 42223, Watchdog und Brownout-Detector.

## Was tatsächlich nachgewiesen ist

- Vor der Änderung lief Firmware 0.1.0 bei einer Stichprobe mit 838 s Uptime,
  22,0 °C Solltemperatur und 188.032 Byte freiem Heap. Das war kein Mitschnitt
  des gemeldeten Fehlers und beweist keine Stabilität während des SYN-Scans.
- `Thermostat::begin()` setzt den Sollwert auf 20,5 °C und wird in der Firmware
  ausschließlich von `setup()` aufgerufen. Anschließend verändert ausschließlich
  `adjustTarget()` den Sollwert anhand der Drehgeber-Schritte. Die Netzwerkmodule
  erhalten eine konstante Referenz und setzen den Thermostaten nicht zurück.
- Es ist ein digitaler Drehgeber an CLK17/DT19/SW21 angeschlossen. Es gibt keine
  ADC-Abtastung. Der Konflikt zwischen ADC2 und aktivem WLAN trifft hier nicht zu;
  deshalb wurden die GPIOs nicht auf einen ADC1-Pin umgelegt.
- Die alte Fehlerbehandlung schloss den TCP-Listener bei jedem `accept()`-Fehler
  außer EAGAIN/EWOULDBLOCK/EINTR. Ein abgebrochener Verbindungsversuch oder
  vorübergehender Speichermangel macht einen Listener jedoch nicht ungültig.
  Der bisherige Code konnte deshalb unnötig Listener samt Warteschlange verwerfen.
- Nicht blockierendes `recv()`/`send()` bedeutet bei lwIP nicht, dass auch
  `close()` immer sofort zurückkehrt: Bei fehlendem Speicher für FIN wiederholt
  lwIP den Schließversuch, standardmäßig bis zu 20 s. Der zu ESP-IDF 6.1.1
  gehörende Quellcode verwendet dafür ein gesetztes `SO_SNDTIMEO` als Timeout.
  Das ist ein belegter problematischer Codepfad, aber noch kein Nachweis,
  dass genau dieser Pfad den gemeldeten Scan-Absturz ausgelöst hat.
  [lwIP-Implementierung](https://github.com/espressif/esp-lwip/blob/c6f2f878e7b0f86033214b85547d579be43351e3/src/api/api_msg.c)

Ein kompletter SYN-Scan erreicht überwiegend geschlossene Ports und wird dort
vom SDK/lwIP verarbeitet. Bei 8080 wird der Handshake üblicherweise nicht
vollendet. Anwendungslimits und `accept()`-Zähler erfassen daher nicht sämtliche
Scan-Pakete oder halboffenen TCP-Verbindungen.

## Diagnoseänderungen

`src/diagnostics.*` ergänzt beim Start:

- Eine neue 64-Bit-Boot-ID als Hex-Text, keine dauerhaft gespeicherte Bootnummer.
- `esp_reset_reason()` als Bezeichnung und Zahl: unter anderem POWERON, PANIC,
  TASK_WDT, INT_WDT und BROWNOUT. Unbekannte Werte bleiben als Zahl sichtbar.
- Tatsächliche Arduino- und ESP-IDF-Version sowie die PlatformIO-Core-Buildmakrozahl.

Alle fünf Sekunden erscheinen zwei begrenzte Diagnosezeilen. Zusätzlich liefern
HTTP `/status` und UDP `STATUS` dieselben wesentlichen Kennzahlen:

| Feld | Bedeutung |
| --- | --- |
| `boot_id`, `uptime_s` | Boot-Identität und 64-Bit-Laufzeit |
| `reset_reason`, `reset_reason_code` | Grund des letzten Starts, kein aktueller Fehlercode |
| `free_heap_bytes`, `min_free_heap_bytes` | Aktueller und minimal freier interner Heap laut ESP-API |
| `largest_free_block_bytes` | Größter zusammenhängender freier interner Heapblock |
| `loop_stack_min_bytes` | Bisher kleinster freier Stack der aufrufenden Loop-Task, in Byte |
| `encoder_steps`, `target_changes` | Vorzeichenbehaftete Summe der Drehgeber-Schritte und Sollwertänderungen seit Start |
| `tcp_active`, `tcp_timeouts`, `tcp_rejected` | Anwendungsslots, abgelaufene und abgewiesene Verbindungen |
| `tcp_accept_errors`, `last_accept_errno` | Fehler beim Annehmen neuer Verbindungen |
| `service_starts` | Erfolgreiche Listener-Starts, normalerweise 2 nach WLAN-Verbindung |
| `last_network_us`, `max_network_us`, `max_loop_us` | Gemessene Bearbeitungszeiten; Loop-Maximum ohne den absichtlichen Schlaf-Tick |

Die Start-Zeile und SDK-Panic-/Watchdog-Ausgaben sind bei einem Ausfall wichtiger
als ausschließlich HTTP: Bei einem blockierten Stack kann `/status` unerreichbar
sein. Ein einzelner fehlgeschlagener HTTP-Request ist noch kein Neustartnachweis.
Boot-ID-Wechsel, zurückspringende Uptime und erneute Startausgabe belegen einen
Neustart. Bleibt die Boot-ID gleich und die Uptime steigt, muss eine
Sollwertänderung separat untersucht werden, etwa anhand der Drehgeber-Zähler.

## Stabilisierung ohne Architekturwechsel

1. Der TCP-Listener bleibt bei temporären `accept()`-Fehlern erhalten. Eine
   Wiederholung erfolgt nach 100 ms. Nur EBADF/ENOTSOCK/EINVAL lösen den
   Austausch des ungültigen Listeners aus. Fehler werden gezählt statt je Paket geloggt.
2. `SO_SNDTIMEO = 50 ms` wird am TCP-Listener und an jedem angenommenen Socket
   gesetzt, auch vor der Ablehnung wegen voller Anwendungsslots. Damit wird der
   lwIP-Schließtimeout bei FIN-Speichermangel verkürzt. **50 ms sind keine harte
   obere Grenze einer Socket-Funktion:** Der TCP-Retry-Poll läuft gegebenenfalls
   erst nach etwa 500 ms; Wartezeit auf SDK-/Core-Locks kommt hinzu.
   `SO_LINGER` ist im installierten SDK deaktiviert und wurde nicht als scheinbare
   Sofort-Abbruchlösung eingesetzt.
3. Weiterhin höchstens drei statische HTTP-Slots. Vor `accept()` werden
   abgelaufene Slots freigegeben. Ohne erste Daten gilt ein Timeout von 500 ms,
   sonst 1.500 ms Inaktivität und weiterhin 4.000 ms absolute Verbindungsdauer.
4. Pro Client und Durchlauf weiterhin maximal 256 Byte I/O. Ein kooperatives
   2-ms-Netzwerkbudget wird zwischen Socket-Aufrufen geprüft. Client-Reihenfolge
   sowie TCP-/UDP-Reihenfolge wechseln, damit die Bearbeitung fair bleibt.
5. Link/IP-Prüfung nur alle 250 ms statt bei jedem Loop. Der bisher häufige
   `WiFi.localIP()`-Aufruf benötigt Zugriff auf SDK-Netif-/Core-Locks. WLAN-Aufbau
   und Wiederverbindung warten weiterhin nicht in einer Anwendungsschleife.
6. Drehgeber und Display werden vor der Netzwerkbearbeitung bedient. Die ISR
   sammelt Drehgeber-Schritte weiterhin auch während eines Display-Updates.
   `delay(1)` gibt der Scheduler-/Idle-Verarbeitung einen echten Schlaf-Tick;
   `yield()` allein garantiert keine Ausführung niedriger priorisierter Tasks.
   Ein vollständiger SDK-Stillstand ist dadurch nicht heilbar und kann weiterhin
   die Anzeige verzögern. Der Watchdog wurde nicht abgeschaltet oder umgangen.
7. Keine pro Request wachsenden Strings oder Heap-Puffer. Display-Canvas-Puffer
   werden wie bisher einmalig angelegt. HTTP-Puffer bleiben statisch. JSON erhält
   wegen der zusätzlichen Messwerte einen festen 1.536-Byte-Puffer; die feste
   HTTP-Antwortkapazität von 1.792 Byte reicht einschließlich Headern aus.
8. Die UDP-Empfangsqueue wird per unterstütztem `SO_RCVBUF` auf 4.096 Nutzbytes
   begrenzt; Verwaltungsdaten sind zusätzlicher SDK-Overhead. Datagramme größer
   als die Queue kann lwIP schon vor der Anwendung verwerfen. Die Anwendung liest
   weiterhin nur 129 Byte zur Übergrößenerkennung und spiegelt maximal 64 Byte.
   Dieses Queue-Limit verkleinert **kein TCP-Fenster**.
9. Laufzeitlogs werden aus festen Puffern formatiert und bei voller UART-Queue
   ausgelassen. Ein einmalig angelegter 512-Byte-TX-Ring puffert die Ausgabe.
   Sollwertlogs höchstens viermal/s, UDP-Zusammenfassung höchstens einmal/s,
   Systemdiagnose alle fünf Sekunden. Keine Logzeile pro Scan-Paket.

## Geprüfte Versionen und Grenzen der SDK-Konfiguration

| Komponente | Tatsächlich installiert / beobachtet |
| --- | --- |
| PlatformIO Core | 6.2.0; Buildmakro 60200 |
| Espressif32-Plattform | 9.0.0, bereits festgeschrieben |
| Arduino-ESP32 | 4.0.0, Paket 4.40000.0 |
| ESP32-SDK-Libraries | Paket 4.0.0, Header ESP-IDF 6.1.1 |
| ESP-IDF am Gerät | `v6.1.1-dirty` |
| Toolchain | 15.2.0+20251204 |

Arduino und SDK-Libraries sind jetzt zusätzlich als zusammengehöriges Paketpaar
exakt in `platformio.ini` gepinnt. Es gab kein blindes Upgrade oder Downgrade.
Die veröffentlichten Versionen passen zu den Paket-Metadaten.
[Plattform-Release](https://github.com/platformio/platform-espressif32/releases/tag/v9.0.0),
[Arduino-Release](https://github.com/espressif/arduino-esp32/releases/tag/4.0.0).
Der SDK-Versionszusatz `dirty` beweist für sich allein keinen Fehler, kennzeichnet
aber keinen als sauber markierten Git-Build; bei einer SDK-Fehleranalyse muss die
tatsächlich eingesetzte Bibliotheksversion mit erfasst werden.

Die geprüfte vorkompilierte ESP32-DIO-SDK-Konfiguration enthält unter anderem:
16 Sockets, 16 aktive TCP-PCBs, 6 Einträge je TCP-Receive-/Accept-Mailbox,
32 Einträge in der TCP/IP-Mailbox, 5.744 Byte TCP-Sendepuffer, 5.760 Byte
TCP-Fenster und 6 SYN-Wiederholungen. Die TCP/IP-Task läuft auf CPU0;
Task-Watchdog mit 5 s Timeout und CPU0-Idle-Überwachung sowie Brownout-Erkennung
sind aktiviert. Diese Werte wurden **nicht** durch wirkungslose `-DCONFIG_*`
Buildflags überschrieben: Vorkompilierte lwIP-Bibliotheken würden dadurch nicht
neu konfiguriert. Eine weitere SDK-Änderung benötigt einen nachvollziehbaren
Backtrace und gegebenenfalls einen kontrollierten IDF-/Bibliotheks-Neubuild.

## Bisherige Validierung

- PlatformIO-Build für `esp32dev` erfolgreich; finale Firmware 0.2.0:
  1.008.837 Byte Flash, 57.456 Byte statisches RAM. Laufzeitallokationen kommen hinzu.
- Upload auf den echten ESP32 erfolgreich. Reset-Reason-Ausgabe, Versionsausgabe,
  WLAN-Verbindung und beide Listener wurden seriell beobachtet. Der absichtliche
  Reset beim Flashen/Starten der Messung ist kein Scan-Absturz.
- Zwölf Hosttests für Encoder, Protokolle und Verwaltung echter Linux-Sockets:
  darunter drei gleichzeitig leere TCP-Verbindungen mit Freigabe nach Timeout,
  UDP-Verfügbarkeit bei belegten HTTP-Slots und 100 echte TCP-RST-Verbindungen
  ohne Zurücksetzen des Thermostat-Sollwerts oder erneuten Listener-Start.
  Diese Tests lösen keinen künstlichen ESP32-Neustart aus. Sie prüfen weder
  den tatsächlichen lwIP-Heap noch eine halboffene SYN-Warteschlange des ESP32.
- Die erste Geräte-Diagnose nach dem gezielten Start zeigte 188.084 Byte freien
  Heap, 185.120 Byte bisherigen Minimal-Heap und 5.404 Byte freien Loop-Stack.
  Das sind Baseline-Werte und kein Nachweis unter einem vollständigen SYN-Scan.
- Der nachfolgende Mitschnitt ist unter
  [validation/scan-observation.jsonl](validation/scan-observation.jsonl) erhalten.
  Beim Öffnen des UART-Adapters trat ein weiterer POWERON-Start auf. Zwei danach
  erfolgreiche Statusabrufe hatten dieselbe Boot-ID, 4 bzw. 5 s Uptime,
  unveränderte 20,5 °C und 0 Encoder-Schritte. Der zuletzt gemessene Minimal-Heap
  betrug 175.840 Byte, die Stack-Reserve 4.352 Byte. Keine Scan-Korrelation ableitbar.
- Danach brach der UART-Leser mit `SerialException` ab. Das Rechnerjournal
  bestätigt um 13:40:01 Ortszeit die Trennung des CH341-/ttyUSB0-Geräts und um
  13:40:52 den Eintritt in den Ruhezustand; Aufwachen um 16:20:40. Anschließend
  befand sich der Rechner im Netz 192.168.178.0/24 statt 192.168.0.0/24 und der
  ESP32 war nicht mehr per USB angeschlossen. Das erklärt die unbrauchbare
  Fortsetzung der Messung und den Zeitsprung der UTC-Zeitstempel. Sie enthält
  keinen bestätigten vollständigen SYN-Scan und keinen bestätigten Scan-Reset.
  [Relevanter Journalauszug](validation/host-interruption.log).
- Die Ursache des gemeldeten Resets ist ohne synchronen Mitschnitt des
  Originalscans weiterhin nicht bestätigt. Keine Behauptung, dass ein bestimmter
  lwIP-Bug, Watchdog oder Brownout den beobachteten Fehler verursacht hat.

## Reproduzierbarer Hardwaretest

1. Bauen und hochladen. Der Upload startet den ESP32 neu; das setzt den Sollwert
   absichtlich auf den Startwert. Anschließend Monitor öffnen und erst nach
   stabiler Boot-ID/Uptime mit der Messung beginnen. Manche USB-UART-Adapter
   erzeugen auch beim Öffnen des Monitors einen EN-Impuls.

   ```bash
   pio run -e esp32dev
   pio run -e esp32dev -t upload
   pio device monitor -e esp32dev --dtr 0 --rts 0 -f time -f esp32_exception_decoder
   ```

2. Sollwert per Drehgeber etwa auf 22 °C stellen. Boot-ID, Uptime und
   Heap-Messwerte aus `/status` sichern:

   ```bash
   curl --max-time 2 http://192.168.0.107:8080/status
   ```

3. In einem zweiten Terminal exakt den gemeldeten Scan starten, ohne ihn zur
   vermeintlichen Fehlerbehebung künstlich zu verlangsamen:

   ```bash
   sudo nmap -sS -p- --open 192.168.0.107
   ```

4. UART währenddessen vollständig aufzeichnen, einschließlich eventueller
   Panic-/Backtrace-Zeilen. Boot-ID, Uptime, Minimal-Heap und größten Block vor,
   während und nach dem Scan vergleichen. Den Test mehrmals mit Pausen zur
   Erholung der TCP-Zustände durchführen. Display und Drehgeber dabei bedienen.
5. Gleichbleibende Boot-ID mit weiterlaufender Uptime unterscheidet einen
   Sollwert-/Anzeigeeffekt vom Neustart. Bei TASK_WDT/INT_WDT den vollständigen
   Task-Backtrace mit dem ELF dieser Firmware dekodieren. Bei PANIC den
   Exception-Backtrace prüfen. Bei BROWNOUT bzw. POWERON ohne erklärten EN-Impuls
   Versorgung, USB-Kabel und EN-Leitung messtechnisch prüfen; POWERON schließt
   einen vollständigen Spannungseinbruch nicht aus.

Der Original-SYN-Scan benötigt Root-Rechte. Diese Agent-Sitzung besitzt keine
unbeaufsichtigte sudo-Freigabe. Ein fehlender oder nicht bestätigter Originalscan
darf deshalb nicht als bestandener Vollscan in ein Testergebnis eingehen.

Weitere Primärquellen:
[ESP-IDF Reset-/Heap-APIs](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/system/misc_system_api.html),
[ESP-IDF Socket-/lwIP-Dokumentation](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-guides/lwip.html).
