#!/usr/bin/env bash
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: AGPL-3.0-only
#
# sis.sh -- the pdk's package.yml runs it after the components: the Catalogue SIS for PHOREPOC_ARCH
# ($PHOREPOC_BUILD/sis/catalogue-<arch>.sis).
#
#   ARM  (older Nokia Symbian^3 phones and Phorepoc phones): --arm = the ARM image, targeted at the Symbian^3 platform UID.
#   arm64 / x64 (the 64-bit Phorepoc images): P64 images, packaged as x32 (make_sis.py reads PHOREPOC_ARCH).
#   x32  (Phorepoc PC images). --rom-upgrade: the package installs over an image's own Catalogue, which carries a ROM
#        stub of the same UID (registry rom_stub, pdk tools/rom_stubs.py).
#
# The package is unsigned (like the other Phorepoc packages): Phorepoc installs it as it is; a stock phone needs it signed
# or its installation check lifted (README.md, "Older Symbian phones").
#
# Needs the components built first:  phe component resources catalogue ; phe component build [-arch arm] catalogue
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
ARCH=${PHOREPOC_ARCH:-arm}
case "$ARCH" in arm) AFL=--arm;; x32|arm64|x64) AFL=;; *) echo "ARCH must be arm, x32, arm64 or x64 (got '$ARCH')"; exit 1;; esac
: "${PHOREPOC_PDK:?set PHOREPOC_PDK}" "${PHOREPOC_BUILD:?set PHOREPOC_BUILD}"
# our own code is AGPL-3.0-only: its text and the NOTICE (with the section 7 terms) travel with the package
LIC=
for f in "$HERE/LICENSE" "$HERE/NOTICE"; do
  b=$(basename "$f"); case $b in *.txt) ;; *) b=$b.txt;; esac
  LIC="$LIC --file $f=!:/resource/catalogue/$b"
done
# shellcheck disable=SC2086
python3 "$PHOREPOC_PDK/tools/make_sis.py" catalogue $AFL --rom-upgrade --unsigned --version "${PHOREPOC_PACKAGE_VERSION:-1.0.0}" \
  --name "Catalogue" --vendor Phorepoc $LIC \
  --out "$PHOREPOC_BUILD/sis/catalogue-$ARCH.sis"
