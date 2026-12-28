# The SH4 little-endian part of QNX Momentics 6.3.2 (gcc 3.3.5, binutils, headers, libraries), out of the Linux disc.
# The disc's own installer is never run: extract_qnx632.py reads its archive and checks every file's MD5.
{
  lib,
  stdenvNoCC,
  requireFile,
  libarchive,
  python3,
  patchelf,
  pkgsi686Linux,
}:

stdenvNoCC.mkDerivation (finalAttrs: {
  pname = "qnx-sdk-sh4";
  version = "6.3.2";

  src = requireFile {
    name = "6.3.2-linux-200709062316.iso";
    hash = "sha256-a2Z6jaz/J/r5Xenv9TQSZrW00VEzPQd3JHt1F7Dm0Dg=";
    message = ''
      The QNX Momentics 6.3.2 disc for Linux hosts cannot be downloaded or redistributed here. Add your own copy:

        nix-store --add-fixed sha256 6.3.2-linux-200709062316.iso
    '';
  };

  nativeBuildInputs = [
    libarchive
    patchelf
    python3
  ];

  unpackPhase = ''
    runHook preUnpack
    bsdtar -xf $src qnx_linux_setup.jar
    runHook postUnpack
  '';

  dontConfigure = true;
  dontBuild = true;

  installPhase = ''
    runHook preInstall
    python3 -I ${./extract_qnx632.py} qnx_linux_setup.jar $out \
      --loader ${pkgsi686Linux.glibc}/lib/ld-linux.so.2 --patchelf ${lib.getExe patchelf}

    host=$out/host/linux/x86
    target=sh-unknown-nto-qnx6.3.0
    # the names cpl/tools/build.py calls
    ln -s $target-gcc $host/usr/bin/ntosh-gcc-3.3.5
    ln -s $target-g++ $host/usr/bin/ntosh-g++-3.3.5
    runHook postInstall
  '';

  # QNX's libraries stay as they are, and the Linux programs have their loader.
  dontFixup = true;

  doInstallCheck = true;
  installCheckPhase = ''
    runHook preInstallCheck
    export QNX_HOST=$out/host/linux/x86 QNX_TARGET=$out/target/qnx6
    echo '#include <stdlib.h>
    int f(int a, int b) { return abs(a) / b; }' > t.c
    PATH=$QNX_HOST/usr/bin:$PATH ntosh-gcc-3.3.5 -m4 -ml -Os -fPIC -c t.c -o t.o
    PATH=$QNX_HOST/usr/bin:$PATH ntosh-readelf -h t.o | grep -q 'Hitachi SH\|Renesas'
    runHook postInstallCheck
  '';

  passthru = {
    QNX_HOST = "${finalAttrs.finalPackage}/host/linux/x86";
    QNX_TARGET = "${finalAttrs.finalPackage}/target/qnx6";
  };

  meta = {
    description = "QNX Momentics 6.3.2 compiler and libraries for SH4 little-endian";
    license = lib.licenses.unfree;
    platforms = [ "x86_64-linux" ];
    sourceProvenance = [ lib.sourceTypes.binaryNativeCode ];
  };
})
