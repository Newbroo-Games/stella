#!/bin/sh
# Builds stella-newbroo_<version>_amd64.deb, for Ubuntu 24.04 and newer, from the
# source folder it is run in. README.md, "Building it on Linux", has the commands.
#
# The package installs beside a distribution's own Stella: its program is stella-newbroo.
# It brings its own Unicorn, 2.1.1: with the 2.0.1 in Ubuntu 24.04 ELF games draw wrong pictures.
set -e
NAME=stella-newbroo
VERSION=$(sed -n 's/^#define STELLA_VERSION "\(.*\)"/\1/p' src/common/Version.hxx)
ARCH=$(dpkg --print-architecture)
DATE=${SOURCE_DATE:-$(date -R)}
SELF=$(readlink -f "$0")
D=$PWD/deb-root
DOC=$D/usr/share/doc/$NAME
UNICORN_URL=https://files.pythonhosted.org/packages/f3/5a/bb97554f2b24983bbeee3ddc3d0a64a49e3c8b6d91e869e0c9e5232d87b3/unicorn-2.1.1-py2.py3-none-manylinux1_x86_64.manylinux_2_17_x86_64.manylinux2014_x86_64.whl
UNICORN_SHA=b0f139adb1c9406f57d25cab96ad7a6d3cbb9119f5480ebecedd4f5d7cb024fb

[ "$ARCH" = amd64 ] || { echo "only amd64: the Unicorn below is for it"; exit 1; }
[ -f unicorn.whl ] || curl -L -o unicorn.whl "$UNICORN_URL"
echo "$UNICORN_SHA  unicorn.whl" | sha256sum -c -

[ -f config.mak ] || ./configure --prefix=/usr --docdir=/usr/share/doc/$NAME --enable-release
# Stella looks for Unicorn in the package's own folder first
grep -q ORIGIN config.mak || printf "LDFLAGS += -Wl,-rpath,'\$\$ORIGIN/../lib/%s'\n" $NAME >> config.mak
make -j"$(nproc)" all

rm -rf "$D" deb-tmp
make install DESTDIR="$D" > /dev/null

# its own names, so that it can live beside another Stella
mv "$D/usr/bin/stella" "$D/usr/bin/$NAME"
strip --remove-section=.comment --remove-section=.note "$D/usr/bin/$NAME"
for i in "$D"/usr/share/icons/hicolor/*/apps/stella.png; do mv "$i" "$(dirname "$i")/$NAME.png"; done
rm "$D/usr/share/applications/stella.desktop"
cat > "$D/usr/share/applications/$NAME.desktop" <<EOF
[Desktop Entry]
Name=Stella (Newbroo build)
Comment=Atari 2600 emulator, Stella $VERSION
Exec=$NAME %f
Icon=$NAME
Terminal=false
Type=Application
StartupNotify=true
Categories=Emulator;Game;
EOF

mkdir -p "$D/usr/lib/$NAME"
python3 -c "import sys, zipfile; sys.stdout.buffer.write(zipfile.ZipFile('unicorn.whl').read('unicorn/lib/libunicorn.so.2'))" > "$D/usr/lib/$NAME/libunicorn.so.2"

rm -f "$DOC/License.txt" "$DOC/Todo.txt" "$DOC/README-SDL.txt" "$DOC/Announce.txt"
mkdir -p "$DOC/docs"
cp docs/rawstream.md "$DOC/docs/"
gzip -9n "$DOC/Changes.txt"
cp "$SELF" "$DOC/build-deb.sh"
{
  cat Copyright.txt
  echo
  echo "On Debian and Ubuntu the GNU General Public License version 2 is in /usr/share/common-licenses/GPL-2."
  echo "The source of this package: https://github.com/Newbroo-Games/stella, tag v$VERSION, and build-deb.sh beside this file."
  echo
  echo "/usr/lib/$NAME/libunicorn.so.2 is Unicorn 2.1.1, unchanged, as published on PyPI: GNU General Public License version 2."
  echo "Its source: https://github.com/unicorn-engine/unicorn/tree/2.1.1"
} > "$DOC/copyright"
rm -f "$DOC/Copyright.txt"
printf '%s (%s) unstable; urgency=low\n\n  * Stella %s, the Newbroo Games build. README.md says what it adds.\n\n -- Newbroo Games <stella-mods@newbroo.com>  %s\n' \
  "$NAME" "$VERSION" "$VERSION" "$DATE" | gzip -9n > "$DOC/changelog.Debian.gz"

# what the program links to; SDL2 by hand
mkdir -p deb-tmp/debian "$D/DEBIAN"
printf 'Source: %s\n\nPackage: %s\nArchitecture: any\n' "$NAME" "$NAME" > deb-tmp/debian/control
LINKED=$(cd deb-tmp && dpkg-shlibdeps -O --ignore-missing-info ${EXTRA_LIBS:+-l"$EXTRA_LIBS"} "$D/usr/bin/$NAME" "$D/usr/lib/$NAME/libunicorn.so.2" 2> warnings.txt | sed -n 's/^shlibs:Depends=//p' | sed 's/, *libsdl2-2.0-0[^,]*//; s/^libsdl2-2.0-0[^,]*, *//')
cat > "$D/DEBIAN/control" <<EOF
Package: $NAME
Version: $VERSION
Architecture: $ARCH
Maintainer: Newbroo Games <stella-mods@newbroo.com>
Installed-Size: $(du -k -s --exclude=DEBIAN "$D" | cut -f1)
Depends: $LINKED, libsdl2-2.0-0 (>= ${SDL_MIN:-2.0.14})
Section: games
Priority: optional
Homepage: https://github.com/Newbroo-Games/stella
Description: Atari 2600 emulator, Newbroo Games build
 Stella $VERSION: Stella 7.0c with additions by Newbroo Games, among them
 bigger ROM files (up to 16MB) and a faster, two-core mode for ELF games.
 .
 It installs beside the distribution's own Stella, as stella-newbroo, and
 shares its settings. It is not an official Stella release, and the Stella
 Team does not support it.
EOF
(cd "$D" && find usr -type f -print0 | sort -z | xargs -0 md5sum > DEBIAN/md5sums)
find "$D" -type d -exec chmod 755 {} +
find "$D" -type f ! -path "*/bin/*" -exec chmod 644 {} +
chmod 755 "$D/usr/bin/$NAME"

OUT=${NAME}_${VERSION}_${ARCH}.deb
dpkg-deb --root-owner-group -Zxz --build "$D" "$OUT"
rm -rf "$D" deb-tmp
echo "$PWD/$OUT"
