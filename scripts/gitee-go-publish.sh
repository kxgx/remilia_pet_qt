#!/usr/bin/env bash
set -euo pipefail

# Download non-Linux GitHub Release assets through domestic GitHub proxies
# (multi-level fallback), verify checksums from sums.txt, then let the
# Gitee Go release@gitee plugin attach them to the Gitee Release.
TAG="${1:-v1.0.11}"
REPO="kxgx/remilia_pet_qt"

PROXIES=(
  "https://gh-proxy.com/https://github.com"
  "https://ghfast.top/https://github.com"
  "https://ghproxy.net/https://github.com"
  "https://ghproxy.cc/https://github.com"
  "https://github.moeyy.xyz/https://github.com"
  "https://github.com"
)

ASSETS=(
  "sums.txt"
  "changelog.txt"
  "RemiliaPet_Qt6-mac-arm64.dmg"
  "RemiliaPet_Qt6-mac-x64.dmg"
  "RemiliaPet_Qt6-win-arm64.zip"
  "RemiliaPet_Qt6-win-x64-static.zip"
  "RemiliaPet_Qt6-win-x64.zip"
  "RemiliaPet_Qt6-windows-x64-static-Setup.exe"
  "RemiliaPet_Qt6-windows-x64-static.exe"
)

if ! command -v curl >/dev/null 2>&1; then
  apt-get update -qq
  apt-get install -y -qq curl
fi

fetch_from_mirrors() {
  local file="$1"
  local proxy url
  for proxy in "${PROXIES[@]}"; do
    url="${proxy}/${REPO}/releases/download/${TAG}/${file}"
    echo "[gitee-go] download ${file} via ${proxy}"
    if curl -fsSL --connect-timeout 20 --max-time 1200 --retry 2 --retry-delay 3 -o "${file}.part" "$url"; then
      if [ -s "${file}.part" ]; then
        mv "${file}.part" "$file"
        return 0
      fi
    fi
    echo "[gitee-go] fallback: ${proxy} failed for ${file}"
    rm -f "${file}.part"
  done
  return 1
}

echo "[gitee-go] tag=${TAG}"
fetch_from_mirrors "sums.txt" || { echo "[error] sums.txt download failed"; exit 1; }
grep -q "^Build: ${TAG}$" sums.txt || { echo "[error] sums.txt tag mismatch"; cat sums.txt; exit 1; }
fetch_from_mirrors "changelog.txt" || { echo "[error] changelog.txt download failed"; exit 1; }
[ "$(wc -c < changelog.txt)" -gt 100 ] || { echo "[error] changelog.txt invalid"; exit 1; }

for f in "${ASSETS[@]}"; do
  case "$f" in
    sums.txt|changelog.txt) continue ;;
  esac
  expected="$(awk -v name="$f" '$2 == name { print $1; exit }' sums.txt)"
  ok=0
  for attempt in 1 2; do
    if ! fetch_from_mirrors "$f"; then
      break
    fi
    if [ -z "$expected" ]; then
      ok=1
      break
    fi
    actual="$(sha256sum "$f" | awk '{ print $1 }')"
    if [ "$actual" = "$expected" ]; then
      ok=1
      break
    fi
    echo "[gitee-go] checksum mismatch for ${f}: ${actual} != ${expected}; trying mirrors again"
    rm -f "$f"
  done
  if [ "$ok" != "1" ]; then
    echo "[error] ${f} failed download/checksum"
    exit 1
  fi
done

if [ "$(head -c 2 RemiliaPet_Qt6-windows-x64-static.exe)" != "MZ" ]; then
  echo "[error] static exe is not a PE file"
  exit 1
fi

echo "[gitee-go] verified assets:"
sha256sum "${ASSETS[@]}"
