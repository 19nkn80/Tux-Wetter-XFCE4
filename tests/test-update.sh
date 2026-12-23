#!/bin/sh
set -eu

script="$(pwd)/update-user.sh"
test_dir=$(mktemp -d)
trap 'rm -f "$test_dir/curl" "$test_dir/unzip" "$test_dir/log" "$test_dir/installed" "$test_dir/output"; rmdir "$test_dir"' EXIT

cat > "$test_dir/curl" <<'EOF'
#!/bin/sh
case "$*" in
    *releases/latest*)
        printf 'latest\n' >> "$TEST_DIR/log"
        [ "${MOCK_LATEST_FAIL:-0}" = 0 ] || exit 1
        printf '%s' "$MOCK_RELEASE_URL"
        ;;
    *)
        printf '%s\n' "$*" >> "$TEST_DIR/log"
        [ "${MOCK_DOWNLOAD_FAIL:-0}" = 0 ] || exit 1
        while [ "$#" -gt 0 ]; do
            if [ "$1" = "-o" ]; then
                shift
                printf 'archive' > "$1"
                break
            fi
            shift
        done
        ;;
esac
EOF
cat > "$test_dir/unzip" <<'EOF'
#!/bin/sh
archive=$2
while [ "$#" -gt 0 ]; do
    if [ "$1" = "-d" ]; then
        shift
        case "$(cat "$archive")" in
            archive) version=${MOCK_VERSION:-0.7.1} ;;
            *) exit 1 ;;
        esac
        mkdir "$1/xfce4-tux-wetter-$version"
        printf '#!/bin/sh\nprintf installed > "$TEST_DIR/installed"\n' > "$1/xfce4-tux-wetter-$version/install-user.sh"
        exit 0
    fi
    shift
done
exit 1
EOF
chmod +x "$test_dir/curl" "$test_dir/unzip"
TEST_DIR=$test_dir
PATH="$test_dir:$PATH"
TMPDIR=$test_dir
MOCK_RELEASE_URL='https://github.com/19nkn80/Tux-Wetter-XFCE4/releases/tag/v0.7.1'
export TEST_DIR PATH TMPDIR MOCK_RELEASE_URL

sh "$script" > "$test_dir/output"
test -f "$test_dir/installed"
grep -q 'releases/download/v0.7.1/xfce4-tux-wetter-0.7.1.zip' "$test_dir/log"
rm -f "$test_dir/installed" "$test_dir/log"

MOCK_RELEASE_URL='https://example.com/releases/tag/v0.5'
export MOCK_RELEASE_URL
if sh "$script" > "$test_dir/output" 2>&1; then
    printf 'Invalid release redirect was accepted\n' >&2
    exit 1
fi
test ! -f "$test_dir/installed"
grep -q 'Ungültige Weiterleitung' "$test_dir/output"
rm -f "$test_dir/log"

MOCK_RELEASE_URL='https://github.com/19nkn80/Tux-Wetter-XFCE4/releases/tag/v0.5-beta'
export MOCK_RELEASE_URL
if sh "$script" > "$test_dir/output" 2>&1; then
    printf 'Invalid version tag was accepted\n' >&2
    exit 1
fi
grep -q 'keine gültige Versionsnummer' "$test_dir/output"
test ! -f "$test_dir/installed"
rm -f "$test_dir/log"

MOCK_LATEST_FAIL=1
export MOCK_LATEST_FAIL
if sh "$script" > "$test_dir/output" 2>&1; then
    printf 'Failed release request was accepted\n' >&2
    exit 1
fi
grep -q 'konnte nicht abgerufen werden' "$test_dir/output"
unset MOCK_LATEST_FAIL
rm -f "$test_dir/log"

MOCK_VERSION=0.3
export MOCK_VERSION
sh "$script" v0.3 > "$test_dir/output"
test -f "$test_dir/installed"
grep -q 'releases/download/v0.3/xfce4-tux-wetter-0.3.zip' "$test_dir/log"
if grep -q '^latest$' "$test_dir/log"; then
    printf 'Explicit tag unexpectedly requested latest release\n' >&2
    exit 1
fi
rm -f "$test_dir/installed" "$test_dir/log"

MOCK_DOWNLOAD_FAIL=1
export MOCK_DOWNLOAD_FAIL
if sh "$script" v0.3 > "$test_dir/output" 2>&1; then
    printf 'Failed download was accepted\n' >&2
    exit 1
fi
test ! -f "$test_dir/installed"
printf 'Update script tests passed\n'
