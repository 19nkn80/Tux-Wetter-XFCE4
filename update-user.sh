#!/bin/sh
# Lädt die angegebene (oder neueste) Version von GitHub und installiert sie
# für den aktuellen Benutzer. Aufruf: update-user.sh [TAG]
set -eu

repo="19nkn80/Tux-Wetter-XFCE4"
tag=${1:-}

for tool in curl unzip make; do
    command -v "$tool" >/dev/null 2>&1 || {
        printf 'Es fehlt das Programm "%s". Siehe README.md (Abhängigkeiten).\n' "$tool"
        exit 1
    }
done

if [ -z "$tag" ]; then
    if ! release_url=$(curl -fsSL -o /dev/null -w '%{url_effective}' \
        "https://github.com/$repo/releases/latest"); then
        printf 'Das neueste Release konnte nicht abgerufen werden.\n' >&2
        exit 1
    fi
    case "$release_url" in
        "https://github.com/$repo/releases/tag/"*)
            tag=${release_url#"https://github.com/$repo/releases/tag/"}
            ;;
        *)
            printf 'Ungültige Weiterleitung zum neuesten Release: %s\n' "$release_url" >&2
            exit 1
            ;;
    esac
    if ! printf '%s\n' "$tag" | grep -Eq '^[vV]?[0-9]+(\.[0-9]+)*$'; then
        printf 'Das neueste Release hat keine gültige Versionsnummer: %s\n' "$tag" >&2
        exit 1
    fi
fi
if ! printf '%s\n' "$tag" | grep -Eq '^[vV]?[0-9]+(\.[0-9]+)*$'; then
    printf 'Keine gültige Version gefunden: %s\n' "$tag" >&2
    exit 1
fi
version=${tag#v}
version=${version#V}

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

printf 'Lade TuX-Wetter %s …\n' "$tag"
curl -fsSL -o "$work/release.zip" \
    "https://github.com/$repo/releases/download/$tag/xfce4-tux-wetter-$version.zip"
unzip -q "$work/release.zip" -d "$work"

sh "$work/xfce4-tux-wetter-$version/install-user.sh"
printf '\nUpdate auf %s abgeschlossen.\n' "$tag"
