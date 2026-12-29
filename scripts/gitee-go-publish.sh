#!/usr/bin/env bash
set -euo pipefail

# Gitee Go (build@gcc, Ubuntu 24.04 plugin image) downloads all GitHub
# Release assets through multi-level domestic proxies with speed/time limits,
# verifies SHA256 from sums.txt, then release@gitee attaches them.
TAG="${1:-}"
REPO="kxgx/remilia_pet_qt"

if ! [[ "$TAG" =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
  echo "[error] invalid or missing release tag: '${TAG}' (expected vX.Y.Z)" >&2
  exit 1
fi
if [ ! -f ".github/release-notes/${TAG}.md" ]; then
  echo "[error] release notes missing: .github/release-notes/${TAG}.md" >&2
  exit 1
fi

# gh-proxy.org is the primary documented host (much faster than gh-proxy.com).
PROXIES=(
  "https://gh-proxy.org/https://github.com"
  "https://github.com"
  "https://gh-proxy.com/https://github.com"
  "https://ghproxy.net/https://github.com"
  "https://ghfast.top/https://github.com"
  "https://github.moeyy.xyz/https://github.com"
  "https://ghproxy.cc/https://github.com"
)

ASSETS=(
  "sums.txt"
  "changelog.txt"
  "RemiliaPet_Qt6-mac-arm64.dmg"
  "RemiliaPet_Qt6-mac-x64.dmg"
  "RemiliaPet_Qt6-linux-arm64.deb"
  "RemiliaPet_Qt6-linux-arm64.rpm"
  "RemiliaPet_Qt6-linux-arm64.tar.gz"
  "RemiliaPet_Qt6-linux-x64.deb"
  "RemiliaPet_Qt6-linux-x64.rpm"
  "RemiliaPet_Qt6-linux-x64.tar.gz"
  "RemiliaPet_Qt6-win-arm64-static.zip"
  "RemiliaPet_Qt6-win-arm64.zip"
  "RemiliaPet_Qt6-win-x64-static.zip"
  "RemiliaPet_Qt6-win-x64.zip"
  "RemiliaPet_Qt6-windows-arm64-static-Setup.exe"
  "RemiliaPet_Qt6-windows-arm64-static.exe"
  "RemiliaPet_Qt6-windows-x64-static-Setup.exe"
  "RemiliaPet_Qt6-windows-x64-static.exe"
)

if ! command -v curl >/dev/null 2>&1; then
  apt-get update -qq
  apt-get install -y -qq curl
fi

# Try every proxy (and a slower fallback pass) for one file; abort a proxy if
# it is slower than 80 KB/s for 15s or takes longer than 5 minutes in fast pass.
fetch_verified() {
  local file="$1"
  local expected="$2"
  local proxy pass args actual url
  for attempt in 1 2; do
    for pass in fast slow; do
      if [ "$pass" = "fast" ]; then
        args=(--max-time 300 --speed-limit 80000 --speed-time 15 --retry 1 --retry-delay 2)
      else
        args=(--max-time 1200 --retry 2 --retry-delay 3)
      fi
      for proxy in "${PROXIES[@]}"; do
        url="${proxy}/${REPO}/releases/download/${TAG}/${file}"
        echo "[gitee-go] ${file} <- ${proxy} (${pass} pass #${attempt})"
        if curl -fsSL --connect-timeout 15 "${args[@]}" -o "${file}.part" "$url"; then
          if [ -s "${file}.part" ]; then
            if [ -n "$expected" ]; then
              actual="$(sha256sum "${file}.part" | awk '{ print $1 }')"
              if [ "$actual" != "$expected" ]; then
                echo "[gitee-go] checksum mismatch ${file} via ${proxy}"
                rm -f "${file}.part"
                continue
              fi
            fi
            mv "${file}.part" "$file"
            echo "[gitee-go] ok ${file}"
            return 0
          fi
        fi
        echo "[gitee-go] retry: ${proxy} failed/slow for ${file}"
        rm -f "${file}.part"
      done
    done
  done
  return 1
}

echo "[gitee-go] tag=${TAG}"
fetch_verified "sums.txt" "" "sums.txt" || { echo "[error] sums.txt download failed"; exit 1; }
grep -q "^Build: ${TAG}$" sums.txt || { echo "[error] sums.txt tag mismatch"; cat sums.txt; exit 1; }
fetch_verified "changelog.txt" "" "changelog.txt" || { echo "[error] changelog.txt download failed"; exit 1; }
[ "$(wc -c < changelog.txt)" -gt 100 ] || { echo "[error] changelog.txt invalid"; exit 1; }

rm -f .ok-* .fail-*
running=0
for f in "${ASSETS[@]}"; do
  case "$f" in
    sums.txt|changelog.txt) continue ;;
  esac
  expected="$(awk -v name="$f" '$2 == name { print $1; exit }' sums.txt)"
  (
    if fetch_verified "$f" "$expected" "$f"; then
      : > ".ok-${f}"
    else
      : > ".fail-${f}"
    fi
  ) &
  running=$((running + 1))
  if [ "$running" -ge 4 ]; then
    wait -n || true
    running=$((running - 1))
  fi
done
wait || true

fail=0
for f in "${ASSETS[@]}"; do
  case "$f" in
    sums.txt|changelog.txt) continue ;;
  esac
  if [ -f ".ok-${f}" ]; then
    continue
  fi
  echo "[error] ${f} failed download/checksum"
  fail=1
done
rm -f .ok-* .fail-*
[ "$fail" = "0" ] || exit 1

for exe in RemiliaPet_Qt6-windows-x64-static.exe RemiliaPet_Qt6-windows-arm64-static.exe; do
  if [ "$(head -c 2 "$exe")" != "MZ" ]; then
    echo "[error] static exe is not a PE file: $exe"
    exit 1
  fi
done

echo "[gitee-go] verified assets:"
sha256sum "${ASSETS[@]}"
