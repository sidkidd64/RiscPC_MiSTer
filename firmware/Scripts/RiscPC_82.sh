#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Icebird 82. Session is the default. Only A and E edit the user's startup hook.
set -eu
umask 077
fat=/media/fat
home=$fat/games/RiscPC/Icebird
linux=$fat/linux
startup=$linux/user-startup.sh
begin='# BEGIN ICEBIRD RISCPC 82'
end='# END ICEBIRD RISCPC 82'
tmp=
stage=
regular() { [ -f "$1" ] && [ ! -L "$1" ]; }
cleanup() {
    [ -z "$stage" ] || rm -f "$stage"
    if [ -n "$tmp" ]; then
        rm -f "$tmp/cpu" "$tmp/block" "$tmp/old" "$tmp/expected"
        rmdir "$tmp" 2>/dev/null || :
    fi
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
fail() { echo "Icebird 82: $*" >&2; [ "$mode" = boot ] || sleep 5; exit 1; }
mode=menu
case "$#:${1-}" in
  1:--boot) mode=boot ;;
  0:)
    [ "$(tr -d '\r\n' </tmp/CORENAME | tr a-z A-Z)" = MENU ] || fail 'Bitte zuerst ins Hauptmenue.'
    echo 'ICEBIRD   /   RiscPC 87'
    echo 'Enter   Bis zum naechsten Neustart einschalten'
    echo 'A       Automatisch bei jedem MiSTer-Start einschalten'
    echo 'E       Abschalten und den eigenen Autostart entfernen'
    echo 'Q       Abbrechen'
    echo 'A und E bearbeiten linux/user-startup.sh. Andere Eintraege bleiben erhalten.'
    printf '> '
    IFS= read -r reply || exit 1
    case "$reply" in
      '') mode=once ;;
      A|a) mode=install ;;
      E|e) mode=remove ;;
      *) exit 0 ;;
    esac ;;
  *) exit 1 ;;
esac
[ -d "$home" ] && [ ! -L "$home" ] && regular "$home/cpu82" || fail 'Icebird/cpu82 fehlt.'
tmp=$(mktemp -d /tmp/ice82.XXXXXX) || fail 'Kein Platz in /tmp.'
cp "$home/cpu82" "$tmp/cpu" && chmod +x "$tmp/cpu" || fail 'CPU-Kopie fehlgeschlagen.'
# A previous installation can still be removed if the FPGA file has been moved.
if [ "$mode" != remove ]; then
    regular "$fat/_Computer/RiscPC.rbf" || regular "$fat/_Computer/RiscPC_20261226.rbf" || fail 'RiscPC.rbf fehlt.'
fi
if [ "$mode" = install ] || [ "$mode" = remove ]; then
    [ -d "$linux" ] && [ ! -L "$linux" ] || fail 'linux fehlt oder ist ein Link.'
    if [ "$mode" = install ]; then
        [ -f /etc/init.d/S99user ] || fail 'Kein S99user. Enter fuer die einzelne Sitzung verwenden.'
        regular "$fat/Scripts/RiscPC_82.sh" || fail 'Scripts/RiscPC_82.sh am Originalort lassen.'
    fi
    cat > "$tmp/block" <<'HOOK'
# BEGIN ICEBIRD RISCPC 82
if [ -f /media/fat/Scripts/RiscPC_82.sh ]; then
    /bin/sh /media/fat/Scripts/RiscPC_82.sh --boot </dev/null >/dev/null 2>&1 &
fi
# END ICEBIRD RISCPC 82
HOOK
    have=0
    if [ -e "$startup" ] || [ -L "$startup" ]; then
        regular "$startup" || fail 'user-startup.sh ist keine normale Datei.'
        cp "$startup" "$tmp/old"
        have=1
    else
        printf '#!/bin/sh\n' > "$tmp/old"
    fi
    # Insert right after a shebang so an existing exit at EOF cannot hide
    # the hook. tail preserves every byte after the first line including EOF.
    line=1
    if head -n 1 "$tmp/old" | grep -q '^#!'; then
        [ "$(head -n 1 "$tmp/old" | wc -l)" -eq 1 ] || fail 'Unvollstaendige erste Zeile.'
        line=2
    fi
    prefix() { if [ "$line" -eq 2 ]; then head -n 1 "$tmp/old"; fi; }
    change=no
    if grep -Fq "$begin" "$tmp/old" || grep -Fq "$end" "$tmp/old"; then
        [ "$(grep -Fc "$begin" "$tmp/old")" -eq 1 ] && [ "$(grep -Fc "$end" "$tmp/old")" -eq 1 ] ||
            fail 'Mehrere Eintraege. Bitte user-startup.sh pruefen.'
        count=$(wc -l < "$tmp/block")
        tail -n "+$line" "$tmp/old" | head -n "$count" > "$tmp/expected"
        cmp -s "$tmp/expected" "$tmp/block" || fail 'Der Icebird-Eintrag wurde veraendert. Keine Aenderung.'
        if [ "$mode" = remove ]; then
            { prefix; tail -n "+$((line+count))" "$tmp/old"; } > "$tmp/expected"
            change=yes
        fi
    elif [ "$mode" = install ]; then
        if grep -Fq 'RiscPC_82.sh' "$tmp/old"; then fail 'Anderer 82er-Eintrag vorhanden.'; fi
        { prefix; cat "$tmp/block"; tail -n "+$line" "$tmp/old"; } > "$tmp/expected"
        change=yes
    fi
    if [ "$change" = yes ]; then
        stage=$(mktemp "$linux/.ice82.XXXXXX") || fail 'linux nicht beschreibbar.'
        cat "$tmp/expected" > "$stage"
        cmp -s "$tmp/expected" "$stage" || fail 'Ruecklesen fehlgeschlagen.'
        sh -n "$stage" || fail 'Startdatei bitte pruefen. Keine Aenderung.'
        if [ "$have" = 1 ]; then
            regular "$startup" && cmp -s "$tmp/old" "$startup" || fail 'Startdatei wurde gleichzeitig geaendert.'
            if [ "$mode" = install ]; then
                backup=$linux/user-startup.before-icebird82
                if [ -e "$backup" ] || [ -L "$backup" ]; then
                    regular "$backup" && cmp -s "$tmp/old" "$backup" || fail 'Abweichendes Backup vorhanden. Separat sichern.'
                else
                    (set -C; cat "$tmp/old" > "$backup") && cmp -s "$tmp/old" "$backup" || fail 'Backup fehlgeschlagen.'
                fi
            fi
        else
            [ ! -e "$startup" ] && [ ! -L "$startup" ] || fail 'Startdatei inzwischen angelegt.'
        fi
        chmod 700 "$stage" 2>/dev/null || [ -x "$stage" ] || fail 'Keine Ausfuehrungsrechte.'
        mv "$stage" "$startup" || fail 'Startdatei konnte nicht aktualisiert werden.'
        stage=
        sync
    fi
fi
if [ "$mode" = remove ]; then
    "$tmp/cpu" --menu-unwatch82 || fail 'Dienst noch aktiv. MiSTer neu starten.'
    echo 'Icebird 82 ist ausgeschaltet.'
else
    "$tmp/cpu" --menu-watch82 || fail 'Start des 82er-Helfers fehlgeschlagen.'
    [ "$mode" != install ] || echo 'Automatischer Start eingeschaltet.'
    echo 'Computer > RiscPC (v0.0.87), dann Win+F12 > Start desktop.'
fi
[ "$mode" = boot ] || sleep 3
