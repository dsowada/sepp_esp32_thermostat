# SEPP-SmartThermostat

Die Untersuchung und Änderungen zur Stabilität bei vollständigen TCP-SYN-Scans
stehen in [docs/scan-stability.md](docs/scan-stability.md). Dort sind bestätigte
Codeprobleme, Messwerte und noch ausstehende Hardwareprüfungen getrennt dokumentiert.

ESP32-Referenzgerät für SEPP 6.0: simuliertes Heizungsthermostat mit Drehgeber,
rundem Display, lokalem WLAN und echten TCP-/UDP-Diensten. Es werden weder eine
Heizung noch ein Motor oder Relais angesteuert. Raumtemperatur: konstant 20,5 °C.

## Projektbasis und Hardwareannahmen

Das ursprüngliche Projekt enthielt das PlatformIO-Arduino-Grundgerüst mit
`board = esp32dev`, ohne Displaybibliothek oder bestehende Pinbelegung. Board und
Framework wurden beibehalten. Die hier installierte Espressif32-Plattform 9.0.0
und die Displaybibliotheken sind für reproduzierbare Builds festgeschrieben.

Benötigt werden:

- Ein klassischer ESP32 mit WROOM-32D-Modul auf einem passenden USB-Devboard
  (`esp32dev`: 4 MB Flash; tatsächliche Boardausführung vor Upload prüfen).
- Rundes 1,28-Zoll-SPI-TFT Ver1.0 mit GC9A01-Controller und 240 × 240 Pixeln;
  verwendet wird der Adafruit-GC9A01A-Treiber.
- Ein Drehgeber mit CLK, DT, SW, VCC und GND, geeignet für 3,3 V.
- USB-Datenkabel und optional ein lokales 2,4-GHz-WLAN.

Nur 3,3-V-Logik verwenden. Den Drehgeber mit **3V3 und GND** versorgen,
CLK, DT und SW an die unten angegebenen GPIOs anschließen. Niemals 5-V-Signale
an ESP32-GPIOs anlegen. Die zulässige
Versorgungsspannung des TFT-Moduls anhand dessen Datenblatt prüfen. Eine rohe
Display-Hintergrundbeleuchtung nicht direkt aus einem GPIO versorgen: Der
BL-Pin ist für einen Logik-/Enable-Eingang oder einen geeigneten Treiber gedacht.

## Zentrale Konfiguration und Verdrahtung

Alle projektspezifischen Pins, Ports, Zeitlimits, Puffergrenzen und
Geräteparameter stehen in `include/config.h`. Folgende Belegung ist ein
**Vorschlag, keine bereits verifizierte Verdrahtung**. Die Zahlen sind GPIO-Nummern.

| Parameter | GPIO / Vorgabe | Anschluss |
| --- | --- | --- |
| `ENCODER_CLK_PIN` | 17 | CLK / Drehgeber-Kanal A |
| `ENCODER_DT_PIN` | 19 | DT / Drehgeber-Kanal B |
| `ENCODER_SW_PIN` | 21 | SW / Drucktaster; aktuell ohne Bedienfunktion; `-1` für unbenutzt |
| `ENCODER_REVERSED` | `false` | Bei falscher Drehrichtung auf `true` setzen |
| `ENCODER_TRANSITIONS_PER_STEP` | 4 | Signalwechsel pro Rastung; ggf. 2 verwenden |
| `TFT_MOSI` | 23 | SDA / DIN / MOSI des SPI-Displays |
| `TFT_SCLK` | 18 | SCL / CLK / SCK des SPI-Displays |
| `TFT_CS` | 5 | Chip Select |
| `TFT_DC` | 2 | Data/Command |
| `TFT_RST` | 4 | Reset; `-1` bei separat verdrahtetem Reset |
| `TFT_BL` | -1 | Kein externer Backlight-Enable angeschlossen |
| `TFT_BL_ACTIVE_HIGH` | `true` | An die Enable-Polarität des Moduls anpassen |
| `TFT_ROTATION` | 2 | Um 180° gedreht; Orientierung 0–3 |
| `TFT_SPI_HZ` | 20 MHz | Bei instabiler Verdrahtung reduzieren |
| `WEB_PORT` | 80/TCP | Smart Heating Control und JSON-API |
| `HTTP_PORT` | 8080/TCP | Bisherige HTTP-Diagnose |
| `UDP_PORT` | 42223/UDP | Text-/Binär-Protokoll |

TFT und ESP32 benötigen eine gemeinsame Masse. MISO wird nicht verwendet.
Pins nicht doppelt belegen. Der Drehgeber verwendet interne Pull-ups; deshalb
sind GPIO34–39 dafür in dieser Firmware nicht vorgesehen. Compilezeit-Prüfungen
erkennen ungeeignete Drehgeber-Pins und Überschneidungen mit Display-Pins.
Der bisherige analoge Eingang GPIO34 wird nicht mehr verwendet.

Für Tests ohne Display folgende Zeile eingerückt unter den vorhandenen
`build_flags` in `platformio.ini` ergänzen. Die HTTP-Zeitlimits beibehalten.

```ini
    -DSEPP_DISPLAY_ENABLED=0
```

Dann werden weder Display noch BL-Pin initialisiert. Netzwerk und Drehgeber
arbeiten weiter. Das aktuelle UI ist speziell für 240 × 240 Pixel ausgelegt;
eine andere Auflösung erfordert auch eine Layoutanpassung.

## WLAN-Zugangsdaten

Die Firmware liest die Zugangsdaten ausschließlich aus `include/secrets.h`.
Es gibt keine zweite Secrets-Datei und keinen Rückfall auf eine Vorlage.
Bei einer frischen Projektkopie diese lokale Datei mit folgendem Inhalt anlegen
und die Platzhalter ersetzen:

```cpp
#pragma once
#define SEPP_WIFI_SSID "MEIN-LABOR-WLAN"
#define SEPP_WIFI_PASSWORD "MEIN-PASSWORT"
```

Die Datei wird durch `.gitignore` ausgeschlossen. Keine echten Zugangsdaten in
`config.h` oder `platformio.ini` eintragen. Im vorliegenden
Verzeichnis wurde noch kein Git-Repository initialisiert; die Ignore-Regel ist
für eine spätere Versionierung vorbereitet. Zugangsdaten sind nach dem Build
auch Bestandteil des Firmware-Abbilds; `.pio/` ist ebenfalls ausgeschlossen.

Ohne `include/secrets.h` schlägt der Firmware-Build fehl; so werden fehlende
Zugangsdaten direkt sichtbar. Bei leerer SSID läuft das Gerät offline. Bei konfiguriertem
WLAN startet es als Station und wartet nicht auf die Verbindung. Wiederverbindung
erfolgt zunächst automatisch im ESP32-Core. Bleibt die Verbindung aus, fordert
die Firmware nach 5 Sekunden einen neuen Versuch an. Die weiteren Abstände sind
10, 20 und dann jeweils 30 Sekunden. Nach erfolgreicher Verbindung beginnt diese
Folge wieder von vorn. Der WLAN-Modemschlaf ist für geringe Antwortzeiten
deaktiviert. Das kann den Stromverbrauch erhöhen. Auch bei einer kurzen Trennung
mit gleicher IP werden die Dienste neu gebunden. IP und MAC erscheinen
im Serial Monitor. Es gibt keine Cloud, keinen Access Point und keine Portfreigabe.

## Build, Flashen und Serial Monitor

Im PlatformIO-Terminal von VS Code:

```bash
cd /home/daniboy/Documents/PlatformIO/Projects/SEPP_port_test
pio run -e esp32dev
pio device list
pio run -e esp32dev -t upload
pio device monitor -e esp32dev
```

Die vorhandene Konfiguration verwendet `/dev/ttyUSB0` für Upload und Monitor,
mit 115200 Baud im Monitor. Falls nötig, Port in `platformio.ini` ändern oder
explizit übergeben:

```bash
pio run -e esp32dev -t upload --upload-port /dev/ttyUSB1
pio device monitor -e esp32dev --port /dev/ttyUSB1 --baud 115200
```

Falls `pio` im normalen Terminal nicht gefunden wird, hier verfügbar:
`/home/daniboy/.platformio/penv/bin/pio`. VS Code bietet dieselben Aktionen über
PlatformIO → Project Tasks → esp32dev → Build / Upload / Monitor.
Den Monitor vor Upload schließen. Bei einem Board ohne funktionierenden
Auto-Reset während „Connecting“ BOOT gedrückt halten, dann loslassen.
Der Benutzer benötigt Lese-/Schreibzugriff auf den seriellen Port; unter Arch
ist dafür üblicherweise die Gruppe `uucp` zuständig. Bei `Permission denied`
die lokale Portberechtigung prüfen.

Erwartete Meldungen nach erfolgreicher WLAN-Verbindung:

```text
SEPP-SmartThermostat / firmware 0.3.2
boot: id=... reset_reason=POWERON(1)
build: Arduino-ESP32=4.0.0 ESP-IDF=v6.1.1-dirty
Wi-Fi station started; MAC ...
Wi-Fi connected: IP ...
HTTP listening on TCP 8080
UDP listening on 42223
Smart Heating Control on TCP 80
```

Bei leerer SSID erscheint stattdessen eine Offline-Meldung. Alle fünf Sekunden
folgen System- und Netzwerkdiagnose; UDP-Empfang wird maximal einmal pro Sekunde als
Zusammenfassung mit letztem Absender, Empfangslänge und Paketanzahl protokolliert.

## Funktionsweise und Architektur

- `src/main.cpp`: übernimmt gesammelte Drehgeber-Schritte und bedient Netzwerk
  und Display kooperativ, ohne WLAN-Warteschleife. Lokale Bedienung und Anzeige
  werden vor Netzwerk-I/O ausgeführt. Ein Schlaf-Tick pro Loop lässt Idle-Tasks
  laufen. Sollwertlogs höchstens viermal/s als `Target: ... C`.
- `src/diagnostics.*`: Reset-Grund, Boot-ID, SDK-Versionen, Heap-Minimum und
  Stack-Reserve. Laufzeitlogs werden bei voller UART-Queue ausgelassen.
- `src/encoder.*` und `src/rotary_decoder.h`: Interrupts auf beiden Kanälen
  erfassen Drehungen auch während Display-Updates. Die Zustandsfolge filtert
  Kontaktprellen; ungültige gleichzeitige Kanalwechsel verwerfen Teilschritte.
  Eine kritische Sektion schützt die Übergabe der Schritte an die Hauptschleife.
  SW wird mit Pull-up initialisiert, hat derzeit aber keine Bedienfunktion.
- `src/thermostat.*`: hardwareunabhängige Gerätelogik. Start bei 20,5 °C,
  Änderung um 0,5 °C pro Schritt, begrenzt auf 5–30 °C.
  `HEATING` genau bei Soll > Raum, sonst `STANDBY`.
- `src/display.*`: Adafruit-GC9A01A-Treiber, dunkles UI mit großer Solltemperatur,
  Raumtemperatur, Zustandsanzeige, WLAN-Anzeige und 51 Ringsegmenten. Orange beim
  Heizen, Blau im Standby. Kleine gepufferte Bereiche werden nur bei Änderungen
  übertragen; geänderte Ringsegmente werden gezielt aktualisiert. Der gesamte
  Bildschirm wird nur beim Start gelöscht. Widgetpuffer benötigen etwa 36 kB Heap.
- `src/heating_control.h` hält einen gemeinsamen Thermostat. Nur Änderungen und
  das Kopieren eines konsistenten Zustands sind durch einen Mutex geschützt.
  Das Display übernimmt Änderungen im nächsten regulären Anzeigezyklus.
- `src/web_control.cpp` und `src/web_control.h` betreiben den synchronen
  Arduino-`WebServer` in einer eigenen FreeRTOS-Task mit 8 KiB Stack. Die
  Hauptschleife meldet für jede Verbindung eine neue Nummer. Bei Adresswechsel oder Verbindungsverlust
  schließt die Task den Listener und startet ihn bei verfügbarer IP wieder.
  Die Task bearbeitet jeweils einen Client. Langsame Anfragen können andere
  Browser verzögern. Während der Netzwerkzugriffe bleibt der Mutex frei.
- `src/poll_connections.h` hält für die regelmäßigen Statusabfragen höchstens
  zwei unbeschäftigte Verbindungen bereit. Nach fünf Sekunden ohne Anfrage
  oder bei einem WLAN-Wechsel werden sie geschlossen. Der HTTP-Worker prüft
  die wartenden Verbindungen alle 20 ms, solange er frei ist. Weitere Clients
  können wie bisher einzelne HTTP-Anfragen stellen.
- `src/web_client.h` begrenzt das Einlesen des JSON-Bodys und die Ausgabe
  der Antwort auf ein gemeinsames Zeitbudget von 2,5 s ab Verbindungsannahme.
  Bei ausbleibendem ersten Byte wird der Platz nach 500 ms frei. Für eine
  Headerzeile gelten 1 s und für alle Header 1,5 s im Arduino-Parser.
  Interne SDK-Aufrufe können länger dauern.
- `src/web_page.html` enthält die eigenständige Webseite. Beim Build erzeugt
  `scripts/embed_page.py` daraus `generated/web_page.h` im Build-Verzeichnis.
  Browser mit `Accept-Encoding: gzip` erhalten die komprimierte Seite, andere
  die unkomprimierte. Beide Fassungen liegen im Flash. Die Seite erhält
  Grenzen und Schrittweite mit dem Gerätestatus. `src/temperature_request.h`
  prüft das JSON-Format. Die fachliche Prüfung erfolgt in `Thermostat::setTarget`.
- `src/fault_simulation.*` verarbeitet kurze serielle Befehle und begrenzt die
  HTTP-503-Simulation per `millis()`. Sie ist nach jedem Start deaktiviert.
- `src/network.*`: WLAN-Lebenszyklus und nicht blockierende lwIP/BSD-Sockets
  für die bisherigen Diagnosedienste auf TCP 8080 und UDP 42223.
  Maximal drei gleichzeitige HTTP-Clients, pro Client und Loop maximal 256 Byte
  lesen oder schreiben, maximal vier UDP-Pakete pro Loop. Keine zusätzlichen
  Netzwerkbibliotheken oder dynamisch wachsenden Request-Strings. Temporäre
  Accept-Fehler behalten den Listener; Timeouts und ein kooperatives Zeitbudget
  begrenzen die Anwendungsbearbeitung. Grenzen interner SDK-Wartezeiten und
  vorkompilierter lwIP-Puffer sind im Untersuchungsbericht beschrieben.
- `include/config.h`: zentrale Konfiguration; `include/secrets.h`:
  einzige lokale Datei für WLAN-Zugangsdaten, nicht versioniert.
- `test/host/`: reproduzierbare Logik- und Protokolltests mit echten lokalen
  POSIX-Sockets und simulierten ESP-/WLAN-Schnittstellen.

Display-Updates erfolgen höchstens alle 25 ms. Bei falscher Drehrichtung
`ENCODER_REVERSED = true` setzen. Reagiert nur jede zweite Rastung, benötigt
der Drehgeber möglicherweise `ENCODER_TRANSITIONS_PER_STEP = 2` statt 4.
`INITIAL_TARGET_C` legt die Solltemperatur nach einem Neustart fest.
Die Simulation regelt weder die Raumtemperatur nach noch steuert sie einen Ausgang.

## Smart Heating Control auf Port 80

[Mobile Vorschau mit simulierten API-Antworten](docs/validation/smart-heating-mobile.png)

Das Smartphone ins gleiche Labor-WLAN bringen und `http://<ESP-IP>/` aufrufen.
Die IP steht im seriellen Monitor (115200 Baud). Die Seite benötigt kein Internet.
`+` und `−` ändern den Sollwert um 0,5 °C. Bei einem Sollwert über 20,5 °C
zeigt die Seite orange **Heating**, sonst **Idle**. Die Uhrzeit der letzten
erfolgreichen Antwort stammt vom Smartphone.

| Methode und Pfad | Verhalten |
| --- | --- |
| `GET /` | Vollständige Bedienoberfläche |
| `GET /api/status` | JSON mit `currentTemperature`, `targetTemperature`, `heating` (boolesch), `uptime` (Sekunden), `min`, `max`, `step` (Temperaturen in °C) und `rev` (Version des Sollwerts) |
| `POST /api/temperature` | Absoluten Sollwert setzen und bestätigten Status als JSON zurückgeben |

Beispiele mit der tatsächlichen IP des Geräts ausführen.

```bash
ESP_IP=192.168.1.123
curl -i --max-time 3 "http://$ESP_IP/api/status"
curl -i --max-time 3 -H 'Content-Type: application/json' \
  -d '{"targetTemperature":24.0}' "http://$ESP_IP/api/temperature"
# Expected HTTP 400. The previous target must remain unchanged.
curl -i --max-time 3 -H 'Content-Type: application/json' \
  -d '{"targetTemperature":24.2}' "http://$ESP_IP/api/temperature"
```

Der POST erwartet genau ein numerisches Feld `targetTemperature` in normaler
Dezimalschreibweise, ohne Query-Parameter. Zulässig sind 5 bis 30 °C inklusive
in 0,5-°C-Schritten. Ungültige Werte oder Formate ergeben 400, mehr als 64 Byte
Nutzdaten 413, ein falscher Medientyp 415. Unbekannte Pfade ergeben 404 und
falsche Methoden 405. Die Oberfläche sendet beim POST die letzte bestätigte
Version `rev` als `X-SEPP-Revision`. Jede Sollwertänderung erhöht diese Nummer.
Eine veraltete Version führt zu HTTP 409 mit dem aktuellen Status. So kann
auch ein vom Browser wiederholter POST keine neuere Änderung überschreiben.
Für bisherige API-Clients bleibt der Header optional. Ohne Header wird ein
gültiger Sollwert direkt übernommen.

Die sichtbare Seite fragt alle zwei Sekunden ohne überlappende Requests ab.
Beim Zurückkehren in den Tab oder nach Wiederherstellung der Netzverbindung
startet sie eine neue Abfrage, sofern keine läuft. Der Browser darf die statische
Seite fünf Minuten lokal speichern. Die Statusdaten werden immer neu abgerufen.
Während einer Simulation kann deshalb die zwischengespeicherte Oberfläche
erscheinen und anschließend den HTTP-503-Fehler der API anzeigen.

Bei fortlaufenden HTTP/1.1-Abfragen mit `X-SEPP-Poll: 1` kann der Server
die Verbindung für die nächste Anfrage offen lassen. Die Statusantwort passt
einschließlich der Header in einen 256-Byte-Schreibvorgang. Nur sequenzielle
Abfragen ohne Request-Body sind vorgesehen. POSTs und Fehler beenden die
Verbindung. Der Diagnosedienst auf Port 8080 verwendet TCP_NODELAY, damit
weitere kleine Schreibvorgänge nicht auf die vorherige TCP-Bestätigung warten.

### Verfügbarkeit demonstrieren

1. Seite vor dem Versuch öffnen. Im seriellen Monitor `FAULT_ON` als eigene
   Zeile senden (LF, CR oder CRLF). Beide HTTP-Dienste liefern für 15 Sekunden
   HTTP 503. Ein erneutes `FAULT_ON` startet die Frist neu.
2. **Offline** und **Service unavailable** beobachten. Sollwert und Zeitpunkt
   der letzten erfolgreichen Abfrage bleiben sichtbar. Ein POST während der
   Simulation muss 503 liefern und darf den Sollwert nicht verändern.
3. Am Drehgeber den Sollwert ändern und das Display prüfen. WLAN bleibt
   verbunden. UDP `PING` liefert weiterhin `PONG`, UDP `STATUS` den neuen Wert.
4. 15 Sekunden abwarten oder `FAULT_OFF` senden. Die nächste erfolgreiche
   Abfrage aktualisiert Werte, Uhrzeit und **Online** automatisch.
5. Zum Vergleich die Netzverbindung des Smartphones unterbrechen. Bei einem
   Netzwerkfehler oder nach drei Sekunden ohne Antwort erscheint **Connection lost**.
   Nach Wiederverbindung mit derselben IP aktualisiert sich die Seite wieder.

## HTTP-Diagnose auf Port 8080

Auf einem Rechner im gleichen Labor-Netz die tatsächliche IP aus dem Monitor
einsetzen:

```bash
ESP_IP=192.168.1.123
curl -i --max-time 3 "http://$ESP_IP:8080/"
curl -sS --max-time 3 "http://$ESP_IP:8080/status" | python3 -m json.tool
curl -i --max-time 3 "http://$ESP_IP:8080/health"
printf 'GET /status HTTP/1.1\r\nHost: sepp\r\nConnection: close\r\n\r\n' | nc -w 3 "$ESP_IP" 8080
nmap -sT -Pn -p 8080 --reason "$ESP_IP"
```

Erwartet: `/` liefert eine HTML-Geräteübersicht, `/health` HTTP 200 mit `OK`,
`/status` HTTP 200 mit JSON. Nmap soll `8080/tcp open` melden. Der Service-Name
in Nmaps Porttabelle ist keine verlässliche Aussage über die Anwendung.

Die Felder `tcp_*` und `*_http_response_us` beziehen sich auf Port 8080.
Die Felder `web_*` beziehen sich auf den Arduino-Webserver auf Port 80.
Temperaturen sind in °C und die Laufzeit in Sekunden angegeben.

| JSON-Feld | Bedeutung |
| --- | --- |
| `device_name`, `firmware_version` | `SEPP-SmartThermostat`, `0.3.2` |
| `current_temperature` | Simulierte Raumtemperatur, 20,5 |
| `target_temperature`, `heating_state` | Drehgeber-Sollwert und `HEATING` / `STANDBY` |
| `uptime_s` | 64-Bit-Laufzeit seit Start aus `esp_timer_get_time()` |
| `wifi_connected`, `free_heap_bytes` | WLAN-Status und freier ESP32-Heap |
| `tcp_connections`, `tcp_requests`, `tcp_responses`, `tcp_rejected` | Angenommene TCP-Verbindungen, verarbeitete Anfragen, lokal vollständig gesendete Antworten, abgewiesene Verbindungen |
| `udp_packets`, `udp_responses`, `udp_truncated` | Empfangene Datagramme, gesendete Antworten, zu große Datagramme |
| `network_errors` | Fehler beim Binden, Listener-Empfang oder UDP-Senden |
| `last_http_response_us`, `max_http_response_us` | Zeit vom vollständigen Request/Fehlerentscheid bis zum Abschluss der lokalen Socket-Schreibvorgänge |
| `last_udp_processing_us`, `max_udp_processing_us` | UDP-Verarbeitung ab Empfang bis zum lokalen `sendto` |
| `wifi_rssi_dbm` | Letzte Signalstärke am ESP32, beim Verbinden und alle fünf Sekunden aktualisiert |
| `wifi_disconnects`, `wifi_last_reason` | Anzahl der Trennungsereignisse einschließlich fehlgeschlagener Verbindungen und letzter ESP32-Grundcode. Der serielle Monitor zeigt auch den Namen. |
| `wifi_retries` | Zusätzliche Verbindungsversuche der Firmware, ohne interne Versuche des ESP32-Core |
| `web_starts`, `web_requests` | Erfolgreiche Starts auf Port 80 und vom HTTP-Handler bearbeitete Anfragen |
| `web_reused` | Auf Port 80 erneut zur Bearbeitung übernommene TCP-Verbindungen |
| `web_active_ms`, `web_max_ms` | Alter der aktiven Anfrage (sonst 0) und bisher längste lokale Bearbeitungsdauer in ms, ohne die Wartezeit zwischen Statusabfragen |
| `web_slow` | Abgeschlossene Verbindungen ab 1 s, einschließlich abgebrochener Anfragen |
| `web_timeouts`, `web_errors` | Erkannte Zeitüberschreitungen bzw. Socketfehler und ohne reguläre Antwort beendete Verbindungen. Vorzeitig vom Arduino-Parser abgelehnte Anfragen können in `web_errors` erscheinen. |
| `max_loop_us` | Längster gemessener Loop einschließlich Display und Netzwerk, ohne den absichtlichen Schlaf-Tick |

Die zusätzlichen Reset-, Heap-, Stack-, Encoder- und Netzwerkfelder ab 0.2.0
sind im [Diagnosebericht](docs/scan-stability.md#diagnoseänderungen) beschrieben.

Messwerte sind lokale Verarbeitungszeiten, keine Ende-zu-Ende-Latenzen. Der gerade
erzeugte Status enthält für Antwortzähler und Zeitmessung noch den letzten
abgeschlossenen Vorgang. HTTP-Anfragezähler enthalten auch Fehlerantworten;
reine Portscan-Verbindungen ohne HTTP-Anfrage erhöhen nur `tcp_connections`.
Zähler sind 32 Bit, werden bei Neustart zurückgesetzt und laufen bei 2³² über.

Unbekannte Pfade liefern 404, andere Methoden 405 mit `Allow: GET`, fehlerhafte
Request-Zeilen 400 und zu große Header 431. Pro Verbindung wird genau eine Anfrage
bearbeitet und anschließend geschlossen. Header haben maximal 767 Byte inklusive
Request-Zeile und Abschluss; Leerlauf-Timeout 1,5 s, gesamte Verbindung maximal
4 s. Bei fehlerhaften Requests mit ungelesenen Restdaten kann TCP beim Schließen
einen Reset liefern; die Antwortlänge steht im `Content-Length`-Header.

## UDP testen

```bash
printf 'PING' | nc -u -w 2 "$ESP_IP" 42223
printf 'STATUS' | nc -u -w 2 "$ESP_IP" 42223
printf 'Hallo SEPP' | nc -u -w 2 "$ESP_IP" 42223
sudo nmap -sU -Pn -p 42223 --reason "$ESP_IP"
sudo nmap -sU -Pn -p 42223 --data-string PING --reason "$ESP_IP"
```

Beide gewünschten Ports gezielt zusammen prüfen (Rechner und ESP32 im selben
erreichbaren lokalen Netz):

```bash
sudo nmap -sS -sU -Pn -p T:8080,U:42223 --reason "$ESP_IP"
```

Erwartete Zustände: `8080/tcp open` und `42223/udp open`. Ohne explizite
Portangabe wird der hohe UDP-Port bei einem Standardsuchlauf eventuell nicht geprüft.

Erwartet: `PONG`, Status-JSON bzw. `ECHO Hallo SEPP`. UDP-Kommandos sind
großgeschrieben; abschließendes CR/LF ist bei `PING` und `STATUS` erlaubt.
Netcat-Varianten unterscheiden sich; falls eine Variante vor der Antwort beendet,
den folgenden Python-Test verwenden. Ein EOF an Netcat garantiert auch nicht,
dass ein leeres Datagramm gesendet wird.

Ein leeres UDP-Testdatagramm zuverlässig senden:

```bash
python3 - "$ESP_IP" <<'PY'
import socket
import sys
with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
    sock.settimeout(2)
    sock.sendto(b'', (sys.argv[1], 42223))
    print(sock.recvfrom(1024))
PY
```

Erwartet: `SEPP UDP OK\n`, vom Port 42223 des ESP32. Die Implementierung verwendet
bewusst `recvfrom`: Rückgabe **0 ist ein empfangenes leeres Datagramm**, während
fehlende Daten durch `-1` und `EWOULDBLOCK` erkennbar sind.

UDP-Nachrichten bis 128 Byte werden verarbeitet. Unbekannte Nachrichten ergeben
`ECHO ` plus maximal 64 Originalbytes, auch bei binären Nutzdaten. Größere
Datagramme werden verworfen und mit `TOO_LARGE\n` quittiert. Der Empfangspuffer
benötigt 129 Byte einschließlich Übergrößen-Erkennung, der Antwortpuffer maximal
1.536 Byte. Die lwIP-UDP-Queue ist zusätzlich auf 4.096 Nutzbytes begrenzt;
größere Datagramme kann das SDK bereits vor der Anwendung verwerfen.
Bei Übergröße protokolliert die Empfangslänge höchstens 129 Byte, nicht
die ursprüngliche Datagrammgröße. Antworten gehen nur als Unicast an den Absender.

Laut [Nmap-Dokumentation](https://nmap.org/book/scan-methods-udp-scan.html) führt
eine UDP-Antwort zur Einstufung `open`; fehlende Antworten können `open|filtered`
ergeben. Auch leere und unbekannte Probes erhalten deshalb hier eine Antwort.
Bei direkter Erreichbarkeit soll `42223/udp open` erscheinen. Paketverlust,
Client-Isolation, Firewall oder ein anderes VLAN können weiterhin Antworten
verhindern. Eine Diagnose mit Service-Erkennung ist zusätzlich möglich:

```bash
sudo nmap -sU -sV -Pn -p 42223 --reason "$ESP_IP"
```

Die Firmware gibt sich nicht als ein bekanntes UDP-Produkt aus; eine unbekannte
Service-Signatur trotz offenem Port ist normal.

## Verfügbarkeit über längere Zeit prüfen

Im Labor-WLAN die aktuelle IP aus dem seriellen Monitor verwenden. Das Skript
liest abwechselnd die Startseite, den API-Status und den Diagnosestatus.
Es sendet höchstens eine Anfrage alle zwei Sekunden und ändert keinen Sollwert.

```bash
python3 scripts/check_availability.py 192.168.0.107 --samples 900
```

Dieser Test dauert rund 30 Minuten. Für einen Vergleich ab Version 0.3.2 am
gleichen Standort erst mit Einzelverbindungen und danach mit Wiederverwendung
testen. Die IP bei Bedarf anpassen.

```bash
python3 scripts/check_availability.py 192.168.0.107 --samples 60
python3 scripts/check_availability.py 192.168.0.107 --samples 60 --reuse
```

Der zweite Lauf verwendet dieselbe TCP-Verbindung für aufeinanderfolgende
Statusabfragen, solange der Server dies zulässt. Startseite und Diagnose
werden weiterhin vollständig abgerufen. Bei 60 störungsfreien Abrufen sind
bis zu 41 der 47 API-Abrufe über bereits offene Verbindungen möglich.
`reused=True` und ein steigendes `web_reused` zeigen die Wiederverwendung.
Entscheidend sind die Anzahl der Fehler und die Zeiten pro Endpunkt. Der erste und letzte Aufruf prüfen die Diagnose. Ab Version 0.3.0
sollten dort die neuen WLAN- und `web_*`-Werte erscheinen. Die Anzahl langsamer
oder fehlgeschlagener Abrufe am Ende mit einer Messung am gleichen Standort
vergleichen. Drei Sekunden sind die Bewertungsschwelle. Bei mehreren
Übertragungsschritten kann die gemessene Gesamtzeit darüber liegen.

- Bei steigenden `wifi_disconnects` den Grund und RSSI im seriellen Monitor prüfen.
  Bei Ausfällen ohne Trennungsereignis sind ebenfalls Paketverluste möglich.
- Wenn Port 8080 weiter antwortet, bei Ausfällen auf Port 80 insbesondere
  `web_active_ms`, `web_slow`, `web_timeouts` und `web_errors` beobachten.
  Ein abgearbeiteter lokaler Schreibvorgang bestätigt noch keinen Empfang am Handy.
- Bei wechselnder `boot_id` den Reset-Grund prüfen. Bei gleicher Boot-ID und
  steigenden `web_starts` wurde der Webserver erneut gestartet.
- Nach einer DHCP-Adressänderung die neue IP im Browser und im Test verwenden.

### Vergleichsmessung vor Version 0.3.0

Am 18.12.2026 dauerten bei der [Messung mit der installierten Version 0.2.0](docs/validation/availability-before-0.3.0.log)
3 von 60 Abrufen mindestens drei Sekunden und weitere 17 endeten mit Timeout.
Von sechs Abrufen der Startseite liefen fünf in einen Timeout. Die einzige
vollständige Übertragung dauerte 3,245 Sekunden. Die Boot-ID blieb gleich und
`service_starts` blieb während dieser Messung bei 12. Damit lässt sich weder
ein Neustart noch ein erneutes Binden der Diagnosedienste als Erklärung für
diese Ausfälle belegen.

### Auswertung von Version 0.3.0 und Gegenprobe mit 0.3.1

Beim abgebrochenen Versuch am 18.12.2026 liegen 510 abgeschlossene Messungen
von 900 geplanten vor. Die Spalte „langsam“ zählt vollständige Antworten ab 3 s.

| Abruf | unter 3 s | langsam | Fehler |
| --- | ---: | ---: | ---: |
| `80/` | 6 | 0 | 45 |
| `80/api/status` | 351 | 7 | 50 |
| `8080/status` | 32 | 2 | 17 |

Die Boot-ID blieb gleich. Die Diagnose meldete einen Webserverstart und keine
WLAN-Trennung. Bei einer separaten Messung folgten auf die HTTP-Kopfzeilen
innerhalb von 3 s null der 3316 angekündigten Bytes. Der lokale Versandzähler
kann den Empfang im Browser nicht bestätigen.

Version 0.3.1 begrenzt die Schreibvorgänge auf Port 80 auf 256 Byte
(`WEB_WRITE_BYTES`) und lässt zwischen den Teilen jeweils einen Tick frei.
TCP kann mehrere Teile zusammenfassen. Die ESP32-Station verwendet versuchsweise
20 MHz Kanalbreite (`WIFI_USE_20_MHZ` in `include/config.h`, für den bisherigen
Standard auf `false` setzen). Die Routerkonfiguration bleibt unverändert.
Browser können bei erneutem Abruf der Startseite per ETag prüfen, ob sie eine
lokale Kopie verwenden dürfen. Die API und Fehlerantworten bleiben ungecacht.
Der Verfügbarkeitstest fordert weiterhin die komplette Seite an.

Für den Vergleich zuerst 60 Abrufe am gleichen Standort durchführen.
`connect` bedeutet fehlgeschlagener Verbindungsaufbau, `headers` fehlende oder
unvollständige Kopfzeilen und `body bytes=X/Y` einen unvollständigen Inhalt.
Strg+C zeigt eine Zusammenfassung pro Pfad. Anschließend den Test nahe am
Access Point wiederholen und besonders die Erfolgsquote für `80/` vergleichen.
Die Wirksamkeit auf dem Gerät ist noch offen.

## Prüfablauf am Gerät

1. Displaymodell, Versorgung und Pinbelegung bestätigen; WLAN-Daten eintragen,
   bauen und flashen. IP/MAC sowie alle drei Listener im Monitor kontrollieren.
2. Drehgeber in beide Richtungen drehen: 5,0 bis 30,0 °C, nur Schritte
   von 0,5 °C. Bei 20,5 °C `STANDBY`, ab 21,0 °C `HEATING` und orangefarbener Ring.
   An beiden Bereichsgrenzen muss die erste Rastung zurück sofort reagieren.
   Auf ruhende Anzeige und Reaktionszeit achten.
3. Am Smartphone `+` und `−` testen und die Anzeige am TFT kontrollieren.
   Den Drehgeber bewegen und spätestens nach dem nächsten erfolgreichen Abruf
   den Wert am Smartphone prüfen. Gültige und ungültige POSTs sowie beide
   Ausfallszenarien aus dem Abschnitt zur Verfügbarkeit testen.
4. Zugangspunkt kurz ausschalten: Anzeige und Drehgeber müssen weiterlaufen,
   WLAN-Anzeige wird offline. Nach Einschalten Verbindung und alle Dienste erneut
   prüfen; DHCP kann eine neue IP vergeben.
5. Zähler und Heap nach mehreren Minuten vergleichen, die Diagnosezeiten prüfen.
   Nicht nur einen erfolgreichen TCP-Connect als HTTP-Funktionstest werten.

## Automatisierte Tests und durchgeführte Validierung

Auf Linux mit Python 3 und `g++`, ohne weitere Python-Pakete:

```bash
python3 test/host/test_services.py
```

Die Tests kompilieren dieselben `thermostat.cpp`, `rotary_decoder.h` und `network.cpp` mit
`-Wall -Wextra -Werror`. ESP-/WLAN-Schnittstellen werden durch Adapter ersetzt,
TCP und UDP laufen über echte lokale POSIX-Sockets. Ports 8080 und 42223 müssen
auf dem Entwicklungsrechner frei sein. Die Tests verändern keine WLAN-Einstellungen
des Rechners und verwenden nur Dummy-Zugangsdaten per Compilerdefinition.
Sie benötigen keine `secrets.h` und lesen keine echten Zugangsdaten ein.

Der Hosttest prüft außerdem die Abstände der Wiederverbindungsversuche,
kurze Verbindungsabbrüche bei gleicher IP, die Lese- und Schreibzeitlimits
von `WebClient` über lokale Socketpaare, 500 Statusantworten über dieselbe
Verbindung bei einem weiteren inaktiven Client, die Freigabe der Verbindungen,
JSON-Eingaben, Versionskonflikte, gemeinsame Sollwertänderungen,
serielle Befehle, Ablauf der 15 Sekunden über den Timerüberlauf hinweg und
HTTP 503 auf Port 8080 bei weiter funktionierendem UDP. Die Arduino-Bibliothek
auf Port 80, FreeRTOS, Funk, TFT und GPIOs erfordern Tests auf dem ESP32.

Frühere Validierung am 11.12.2026 (Drehgeber und Netzwerkports, vor 0.2.0):

- Alle zehn Hosttests bestanden, einschließlich beider Drehrichtungen aus allen
  vier Signalphasen, Kontaktprellen, ungültiger Übergänge, 2/4 Signalwechseln
  pro Schritt, Decoder-/Thermostat-Zusammenspiel und Temperaturgrenzen.
- Die Tests simulieren elektrische Signalfolgen; reale GPIO-Interrupts und
  das mechanische Verhalten müssen nach dem Upload am Gerät geprüft werden.
- Firmware mit TCP 8080 und UDP 42223 erfolgreich auf den angeschlossenen ESP32
  hochgeladen. Beide Listener im seriellen Startprotokoll bestätigt.
- Am echten Gerät über WLAN: Nmap-TCP-Connect-Scan meldet `8080/tcp open`;
  `/health` liefert HTTP 200. UDP 42223 beantwortet leere Pakete, `PING`,
  unbekannte Nutzdaten und `STATUS` korrekt. Ein Nmap-UDP-Scan wurde mangels
  verfügbarer Root-Rechte nicht ausgeführt; der passende Befehl steht oben.

Frühere Validierung am 10.12.2026 (damalige analoge Eingabe):

- PlatformIO-Build für `esp32dev` mit aktivem GC9A01A-Display und ein separater
  Build ohne Display (`SEPP_DISPLAY_ENABLED=0`) erfolgreich. Standard-Build:
  1.012.061 Byte Flash und 56.952 Byte statisches RAM; zusätzliche Laufzeitpuffer
  und Netzwerkallokationen sind darin nicht vollständig enthalten.
- Alle zehn Hosttests bestanden: vollständiger ADC-Zahlenbereich, Raster, Endwerte, Glättung,
  Hysterese und Zustandsgrenze; HTTP-Endpunkte, JSON, Fehlerfälle, fragmentierte
  und unvollständige Requests mit Timeout; UDP-Kommandos, leere Datagramme,
  binäres Echo, Größenlimits; Diagnosezähler und Dienstneustart nach simuliertem
  Linkverlust.
- TCP-Nmap-Connect-Scan der Host-Testinstanz auf `127.0.0.1`: `8080/tcp open`.
  Dieser Scan prüft die lokale Socket-Implementierung, nicht den ESP32.
- **Noch kein Upload und kein Hardwaretest:** tatsächliche Verdrahtung,
  TFT-Darstellung/Flackern, analoges Rauschen, reale WLAN-Wiederverbindung,
  lwIP-Verhalten und Nmap-Ergebnisse am ESP32 müssen am physischen Aufbau
  überprüft werden. Hosttests ersetzen diese Prüfung nicht.

## Einsatzgrenzen

Das Gerät simuliert die Heizung ohne Sensor oder Aktor. Es verwendet lokales
HTTP ohne TLS und ohne Anmeldung. Jeder Client mit Zugriff auf Port 80 kann den
Sollwert ändern. Das Gerät gehört deshalb ins isolierte Labor-WLAN. Ausschließlich
die serielle Schnittstelle steuert die Ausfallsimulation.

Der ESP32-Core enthält WLAN, WebServer und Sockets. Die vorhandenen Adafruit-
Bibliotheken für das Display bleiben die einzigen zusätzlichen Abhängigkeiten.
