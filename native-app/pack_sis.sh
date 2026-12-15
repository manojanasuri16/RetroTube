#!/bin/sh
# Packs build/fp2/out/* into dist/RetroTube-Native-<version>.sis, self-signed (cert/ is made once, git-ignored).
# On the phone: install to E: (installers live in E:\Install\, old ones in E:\Install\old\).
# Platform dependency: S60 3rd Edition (0x101F7961), as every app of this repo set.
set -e
cd "$(dirname "$0")"
NOKIA=$(cd ../.. && pwd)
TOOLS=${TOOLS:-$NOKIA/retrosend/tools}
PY=${PY:-$TOOLS/mamba/py27/bin/python2}
ENS=${ENS:-$TOOLS/ensymble/src/ensymble.py}
VERSION=${1:-$(sed -n 's/^#define RT_VERSION "\([0-9.]*\)".*/\1/p' symbian/app.hrh)}
O=build/fp2/out
mkdir -p cert
if [ ! -f cert/key.pem ]; then
  openssl req -x509 -newkey rsa:1024 -sha1 -nodes -not_before 20080101000000Z -not_after 20371231000000Z \
    -subj "/CN=RetroTube/O=RetroTube" -keyout cert/key.pem -out cert/cert.pem 2>/dev/null
  openssl rsa -in cert/key.pem -traditional -out cert/key.pem 2>/dev/null
fi
S=build/sis
rm -rf "$S" && mkdir -p "$S/sys/bin" "$S/resource/apps" "$S/private/10003a3f/import/apps"
cp "$O/retrotube.exe" "$S/sys/bin/"
cp "$O/retrotube.rsc" "$O/retrotube_icon.mif" "$S/resource/apps/"
cp "$O/retrotube_reg.rsc" "$S/private/10003a3f/import/apps/"
mkdir -p dist
"$PY" "$ENS" simplesis --uid=0xE7A3D50E --version="$VERSION" --caption="RetroTube" --vendor="RetroTube" \
  --cert=cert/cert.pem --privkey=cert/key.pem "$S" "dist/RetroTube-Native-$VERSION.sis" </dev/null >build/simplesis.log 2>&1 \
  || { cat build/simplesis.log; exit 1; }
echo "dist/RetroTube-Native-$VERSION.sis: $(wc -c <"dist/RetroTube-Native-$VERSION.sis") bytes"
