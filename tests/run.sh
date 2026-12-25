#!/usr/bin/env bash
# Runs Waffle-Musik.exe under Wine against a fake NVIDIA driver and fake apps.
# Usage: tests/run.sh <checkout of https://github.com/NVIDIA/nvapi>
# Needs: gcc-mingw-w64-x86-64 g++-mingw-w64-x86-64 wine64 xvfb
#
# What this cannot tell: whether the flicker stops. That needs a real GeForce, a VRR display and
# Apple Music itself.
set -euo pipefail
nvapi=$(realpath "${1:?path of the NVIDIA/nvapi checkout}")
cd "$(dirname "$0")/.."
[ -f Waffle-Musik.exe ] || ./scripts/build.sh

work=$(mktemp -d)
export WINEPREFIX="$work/prefix" WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;nvapi64=n"
export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-$work/run}"
mkdir -p "$XDG_RUNTIME_DIR" "/run/user/$(id -u)" 2>/dev/null || true
if [ -z "${DISPLAY:-}" ]; then
    export DISPLAY=:93
    Xvfb :93 -screen 0 1024x768x24 >/dev/null 2>&1 &
    xvfb=$!
fi
cleanup() { wineserver -k 2>/dev/null || true; [ -z "${xvfb:-}" ] || kill "$xvfb" 2>/dev/null || true; rm -rf "$work"; }
trap cleanup EXIT

x86_64-w64-mingw32-g++ -w -std=gnu++17 -I"$nvapi" -shared -static tests/mock_nvapi.cpp -o "$work/nvapi64.dll" &
x86_64-w64-mingw32-gcc -municode -mwindows tests/fake_app.c -o "$work/fake.exe" &
wine wineboot -i >/dev/null 2>&1
wait %?mock_nvapi %?fake_app

c="$WINEPREFIX/drive_c"
mock="$c/mock"
apps="$c/Program Files/WindowsApps"
new="AppleInc.AppleMusicWin_1.1795.14598.0_x64__nzyj5cx40ttqa"
old="AppleInc.AppleMusicWin_1.900.1.0_x64__nzyj5cx40ttqa"
key='HKCU\Software\Classes\Local Settings\Software\Microsoft\Windows\CurrentVersion\AppModel\Repository\Packages'
mkdir -p "$mock" "$c/waffle" "$c/edge" "$apps/$new" "$apps/$old"
cp Waffle-Musik.exe "$c/waffle/"
cp "$work/fake.exe" "$apps/$new/AppleMusic.exe"
cp "$work/fake.exe" "$apps/$old/AppleMusic.exe"
cp "$work/fake.exe" "$c/edge/msedge.exe"

install_app() {
    wine reg add "$key\\$old" /v PackageRootFolder /d "C:\\Program Files\\WindowsApps\\$old" /f >/dev/null
    wine reg add "$key\\$new" /v PackageRootFolder /d "C:\\Program Files\\WindowsApps\\$new" /f >/dev/null
    wine reg add "$key\\AppleInc.AppleMusicWin_1.9999.0.0_neutral_~_nzyj5cx40ttqa" /v PackageRootFolder /d 'C:\nowhere' /f >/dev/null
}
install_app
wine reg add 'HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths\msedge.exe' /ve /d 'C:\edge\msedge.exe' /f >/dev/null

failed=0
name=
ok()   { printf '  ok    %s\n' "$1"; }
bad()  { printf '  FAIL  %s\n' "$1"; failed=1; }
check() { local what=$1; shift; if "$@"; then ok "$what"; else bad "$what"; fi; }
has()  { grep -qF -- "$2" "$1"; }
hasnt() { ! has "$1" "$2"; }

base=$'P|Base Profile|1\nS|Base Profile|10A879CF|0'
# scenario <name> <driver database>: clean slate
scenario() {
    name=$1; printf '%s\n' "$name"
    wine taskkill /f /im AppleMusic.exe >/dev/null 2>&1 || true
    rm -f "$mock"/* "$c/waffle/Waffle-Musik.ini"
    cp "$work/nvapi64.dll" "$c/windows/system32/nvapi64.dll"
    wine reg delete 'HKLM\SOFTWARE\Waffle-Musik' /f >/dev/null 2>&1 || true
    printf '%s\n' "$2" > "$mock/drs.txt"
    cp "$mock/drs.txt" "$work/before"
}
# waffle [args]: run it; output in $out, exit code in $code
out="$work/out"
waffle() { code=0; timeout 40 wine 'C:\waffle\Waffle-Musik.exe' --quiet "$@" > "$out" 2>/dev/null || code=$?; sleep 0.3; }
db="$mock/drs.txt"
launches="$mock/launches.txt"
launched() { [ "$(grep -c "$new"'.AppleMusic.exe' "$launches" 2>/dev/null || true)" = "$1" ]; }
unchanged() { cmp -s "$db" "$work/before"; }
own='Waffle-Musik (Apple Music)'

scenario "first run, no profile" "$base"
waffle
check "exit code 0" [ "$code" = 0 ]
check "executable added" has "$db" "A|$own|AppleMusic.exe|0"
check "Store package added" has "$db" "A|$own|AppleInc.AppleMusicWin_nzyj5cx40ttqa|1"
check "G-SYNC forced off" has "$db" "S|$own|10A879CF|1"
check "G-SYNC request forced off" has "$db" "S|$own|10A879AC|1"
check "global profile untouched" has "$db" "S|Base Profile|10A879CF|0"
check "newest version launched" launched 1
cp "$db" "$work/after"; touch -d '2001-01-01' "$db"
waffle
check "second run does not write to the driver" [ "$(stat -c %Y "$db")" = "$(date -d 2001-01-01 +%s)" ]
check "second run launches again" launched 2
waffle --status
check "status: off" has "$out" "G-SYNC spento per Apple Music: SÌ"
check "status: driver version" has "$out" "Driver NVIDIA: 621.24"
waffle --undo
check "undo restores the driver exactly" unchanged

scenario "profile made by hand with the .exe only, fixed refresh" "$base"$'\nP|Mio profilo|0\nA|Mio profilo|applemusic.exe|0\nS|Mio profilo|10A879CF|4'
waffle --status
check "status: package not covered" has "$out" "G-SYNC spento per Apple Music: NO"
waffle
check "existing profile reused" has "$db" "S|Mio profilo|10A879CF|1"
check "executable not duplicated" hasnt "$db" "A|$own|AppleMusic.exe"
check "Store package added" has "$db" "A|$own|AppleInc.AppleMusicWin_nzyj5cx40ttqa|1"
waffle --undo
check "undo restores the user's own value" unchanged

scenario "entry tied to the folder of an old version" "$base"$'\nP|Vecchio|0\nA|Vecchio|c:/program files/windowsapps/'"$old"$'/applemusic.exe|0\nS|Vecchio|10A879AC|1\nS|Vecchio|10A879CF|1'
waffle --status
check "status: not covered" has "$out" "G-SYNC spento per Apple Music: NO"
waffle
check "version-independent entry added" has "$db" "A|$own|AppleMusic.exe|0"

scenario "entries for two old versions (ambiguous name)" "$base"$'\nP|V1|0\nA|V1|c:/a/applemusic.exe|0\nP|V2|0\nA|V2|c:/b/applemusic.exe|0'
waffle
check "exit code 0" [ "$code" = 0 ]
check "version-independent entry added" has "$db" "A|$own|AppleMusic.exe|0"

scenario "orphan entry in the global profile" "$base"$'\nA|Base Profile|applemusic.exe|0'
waffle
check "moved out of the global profile" hasnt "$db" "A|Base Profile"
check "G-SYNC still on globally" has "$db" "S|Base Profile|10A879CF|0"
check "G-SYNC off for Apple Music" has "$db" "S|$own|10A879CF|1"

scenario "driver refuses to save" "$base"
touch "$mock/fail-save"
waffle
check "error explained" has "$out" "Passaggio: salvataggio nel driver"
check "error code shown" has "$out" "Codice: 175"
check "driver untouched" unchanged
check "Apple Music opened anyway" launched 1

scenario "Apple Music already open" "$base"
wine "C:\\Program Files\\WindowsApps\\$new\\AppleMusic.exe" >/dev/null 2>&1 &
sleep 2
waffle
check "restart offered" has "$out" "va riavviata"
check "closed cleanly" has "$launches" "closed"
check "started again" launched 2

scenario "no NVIDIA driver" "$base"
rm "$c/windows/system32/nvapi64.dll"
waffle
check "explained" has "$out" "Driver NVIDIA non trovato"
check "Apple Music opened anyway" launched 1
waffle --status
check "status still works" has "$out" "Driver NVIDIA: non disponibile"

scenario "web mode" "$base"
printf '; prova\r\nmode = web\r\n' | iconv -t UTF-16LE | (printf '\xff\xfe'; cat) > "$c/waffle/Waffle-Musik.ini"
waffle --disable-direct-composition
check "UTF-16 ini read" has "$launches" "msedge.exe"
check "opens the web player" has "$launches" "--app=https://music.apple.com/"
check "own data folder" has "$launches" 'Waffle-Musik\web"'
check "compositing switch" has "$launches" "--disable-gpu-compositing"
check "extra switches forwarded" has "$launches" "--disable-direct-composition"
check "driver untouched" unchanged
rm "$launches"; printf '\xef\xbb\xbfmode=web' > "$c/waffle/Waffle-Musik.ini"
waffle
check "UTF-8 ini read" has "$launches" "msedge.exe"
waffle --mode=driver
check "command line wins over the ini" launched 1

scenario "wrong mode in the ini" "$base"
printf 'mode=gpu' > "$c/waffle/Waffle-Musik.ini"
waffle
check "warned" has "$out" 'Modalità "gpu" sconosciuta'
check "falls back to driver" launched 1

scenario "Apple Music not installed" "$base"
wine reg delete "$key" /f >/dev/null
waffle
check "exit code 1" [ "$code" = 1 ]
check "explained" has "$out" "Apple Music non è installata"
check "driver untouched" unchanged

echo
if [ "$failed" = 0 ]; then echo "All tests passed"; else echo "SOME TESTS FAILED"; fi
exit "$failed"
