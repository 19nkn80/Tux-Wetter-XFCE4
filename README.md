# TuX-Wetter XFCE 0.7.1 — Schnellinstallation

Diese Anleitung installiert das Plugin für den aktuellen Benutzer. Das Wetter
wird über kostenlose, öffentliche Dienste geladen; ein API-Schlüssel ist nicht
erforderlich. Eine Internetverbindung wird benötigt.

> TuX-Wetter XFCE ist ein Fork des KDE-Plasma-Widgets **Tux-Wetter-1-5** vom
> Benutzer **Mastertac**. Version und Hinweise zeigt „Über TuX-Wetter“
> (Rechtsklick aufs Widget → *Info* oder Button in den Einstellungen).

## 1. Abhängigkeiten installieren

Öffne ein Terminal und führe **nur den Befehl für deine Distribution** aus.
Das Passwort ist dein normales Linux-Passwort; bei der Eingabe wird nichts
angezeigt.

### Arch Linux / Manjaro

```sh
sudo pacman -S --needed base-devel pkgconf xfce4-panel gtk3 libsoup3 json-glib unzip
```

### Debian / Ubuntu / Linux Mint

```sh
sudo apt update
sudo apt install build-essential pkg-config xfce4-panel libxfce4panel-2.0-dev libgtk-3-dev libsoup-3.0-dev libjson-glib-dev unzip
```

### Fedora

```sh
sudo dnf install gcc make pkgconf-pkg-config xfce4-panel-devel gtk3-devel libsoup3-devel json-glib-devel unzip
```

Für optionale Desktop-Benachrichtigungen bei Warnungen zusätzlich installieren:

- Arch / Manjaro: `libnotify`
- Debian / Ubuntu / Mint: `libnotify-bin`
- Fedora: `libnotify`

## 2. Paket entpacken

Lade das [Installationspaket xfce4-tux-wetter-0.7.1.zip](https://github.com/19nkn80/Tux-Wetter-XFCE4/raw/refs/heads/main/xfce4-tux-wetter-0.7.1.zip)
herunter. Wechsle im Dateimanager in den Ordner mit der ZIP-Datei, klicke
sie mit der rechten Maustaste an und wähle **Hier entpacken**. Öffne
anschließend den entpackten Ordner `xfce4-tux-wetter-0.7.1` und dort ein Terminal.

Wenn du das Repository bereits geklont hast, kannst du stattdessen direkt
in dessen Ordner ein Terminal öffnen und mit Schritt 3 fortfahren.

## 3. Installieren

Führe im Terminal des entpackten Ordners aus:

```sh
./install-user.sh
```

Das Skript baut das Plugin, installiert es nur für deinen Benutzer und lädt
das XFCE-Panel neu. Deine persönlichen Einstellungen werden dabei nicht
überschrieben.

## 4. Wetter-Widget zum Panel hinzufügen

Rechtsklick auf ein XFCE-Panel → **Panel → Neue Elemente hinzufügen** →
**TuX-Wetter** → **Hinzufügen**. Danach erscheint das Wetter-Widget im Panel.

## Bedienung

- **‹ ›** neben dem Ortsnamen schalten durch die gespeicherten Orte.
- **⚙** öffnet die Einstellungen (alternativ Rechtsklick auf das Widget →
  *Eigenschaften*).
- Das Rechtsklickmenü bietet **Werte kopieren**, eine GitHub-Updateprüfung
  und den direkten Link zum Projekt. Im Kopierdialog lassen sich die
  gewünschten Wetterwerte auswählen; **Abbrechen** verändert die
  Zwischenablage nicht.
- In den Einstellungen lässt sich auswählen, ob fünf bis zehn Tage in der
  Tagesvorschau angezeigt werden. Die Auswahl bleibt gespeichert.
- Ein Klick auf einen Tag zeigt seinen Tagesverlauf mit Uhrzeit, Wettersymbol
  und Temperatur in dreistündigen Abständen. Ein erneuter Klick zeigt wieder
  die nächsten Stunden. In Version 0.4 ersetzt diese Übersicht den Graphen.
- Unten links im Wetterfenster stehen die Version und der Hinweis auf das
  ursprüngliche KDE-Widget von Mastertac. Ein Klick auf **Mastertac** öffnet
  dessen Release-Seite im Browser.

## Updates

Das Plugin prüft bei jedem Start über das neueste veröffentlichte
GitHub-Release (ohne Anmeldung), ob es eine höhere Versionsnummer gibt.
Ist das der Fall, erscheint
ein Fenster mit **Updaten** / **Abbrechen**. *Updaten* öffnet ein Terminal und
führt `update-user.sh` aus: Es lädt die ZIP-Datei des Releases von GitHub,
baut und installiert sie und lädt das Panel neu (benötigt `curl`, `unzip`
und `make`).
Manuell geht das mit `./update-user.sh` im entpackten Ordner. Die Prüfung lässt
sich in den Einstellungen abschalten oder per Button sofort starten.
Ein erneut veröffentlichtes Release mit derselben Versionsnummer wird nicht
als Update erkannt; ein manuelles Update ist weiterhin möglich.

## Versionsverlauf

### 0.7.1

- Rechtsklickmenü um **Werte kopieren**, **Nach GitHub-Updates suchen** und
  **GitHub-Projekt öffnen** erweitert.
- Wetterwerte und Symbole im Kopierdialog einzeln für die Zwischenablage
  auswählbar; Abbrechen lässt die Zwischenablage unverändert.
- Ortsname zwischen den Pfeilen zum Ortswechsel.

### 0.6

- Tagesvorschau in den Einstellungen auf fünf bis zehn Tage einstellbar.
- Wetterfenster überarbeitet: Temperaturbereichsbalken und Tag-/Nachtsymbole.
- Updateprüfung bei jedem Start; das Update verwendet die ZIP-Datei des
  neuesten GitHub-Releases und benötigt `unzip`.

### 0.5

- Mastertac im Versionshinweis verlinkt auf die Release-Seite des KDE-Originals.
- Updateprüfung und manuelles Update verwenden das neueste veröffentlichte
  GitHub-Release.

### 0.4

- Versionsnummer und Hinweis auf das ursprüngliche KDE-Widget von Mastertac
  im Wetterfenster ergänzt.
- Wetterfenster kompakter gestaltet; Tagesvorschau und Stundenübersicht
  ausgerichtet.
- Tagesverlauf als Übersicht mit Uhrzeit, Wettersymbol und Temperatur statt
  als Graph dargestellt.

### 0.3

- Speicherung und Anzeige des ausgewählten Wetteranbieters korrigiert;
  ältere gespeicherte Anbieternamen werden nach Möglichkeit übernommen.

### 0.2

- Pfeile zum Wechseln gespeicherter Orte und Zahnrad für die Einstellungen.
- GitHub-Updateprüfung und Update-Skript ergänzt.
- Dialog **Über TuX-Wetter** mit Versionsnummer und Hinweis auf Mastertacs
  KDE-Original ergänzt.

### 0.1

- Erste native XFCE-Panel-Version mit Wetteranzeige, Ortsverwaltung,
  Stunden- und Tagesvorschau, Wetterwarnungen und Einstellungen.
- Kostenlose Wetterdienste ohne API-Schlüssel sowie benutzerlokale
  Installation und Sicherung der Einstellungen.

## Einstellungen und Fehlerhilfe

Die Einstellungen bleiben bei Updates erhalten und liegen unter
`~/.config/tux-wetter-xfce/`.
Ab Version 0.3 bleibt auch der ausgewählte Wetteranbieter nach dem Schließen
der Einstellungen erhalten. Bereits falsch gespeicherte Anbieternamen aus
Version 0.2 werden beim Laden übernommen, sofern sie noch vorhanden sind.

Falls die Installation mit einer fehlenden Abhängigkeit abbricht, installiere
die Pakete aus Schritt 1 für deine Distribution und führe
`./install-user.sh` erneut aus. Ein Selbsttest ist optional:

```sh
make test
```
