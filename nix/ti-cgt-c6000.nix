# TI's C6000 code generation tools, the last release for the plain C64x (the CIC's DM642). Its programs are static.
{
  lib,
  stdenvNoCC,
  requireFile,
  pkgsi686Linux,
  python3,
}:

stdenvNoCC.mkDerivation (finalAttrs: {
  pname = "ti-cgt-c6000";
  version = "7.4.24";

  src = requireFile {
    name = "ti_cgt_c6000_${finalAttrs.version}_linux_installer_x86.bin";
    hash = "sha256-AX3kh8NEG7bfQoVZ5OA2p+pJRI5pBQBSXe3+Kyln8ng=";
    url = "https://www.ti.com/tool/C6000-CGT";
  };

  nativeBuildInputs = [
    python3
    pkgsi686Linux.stdenv.cc
  ];

  dontUnpack = true;
  dontConfigure = true;
  dontBuild = true;

  # The installer carries its files behind its own ELF image and finds them by /proc/self/exe: patchelf would move them
  # and calling the loader directly would hide them. A path of at most the old one's length is written in its place.
  installPhase = ''
    runHook preInstall
    loader=$(mktemp -u /tmp/ld.XXXXXX)
    ln -s ${pkgsi686Linux.glibc}/lib/ld-linux.so.2 "$loader"
    python3 -I - "$src" installer "$loader" <<'P'
    import sys
    data = open(sys.argv[1], 'rb').read()
    old, new = b'/lib/ld-linux.so.2\0', sys.argv[3].encode()
    at = data.index(old)
    assert at < 8192 and len(new) < len(old)
    open(sys.argv[2], 'wb').write(data[:at] + new.ljust(len(old), b'\0') + data[at + len(old):])
    P
    chmod +x installer
    ${pkgsi686Linux.stdenv.cc.targetPrefix}cc -shared -fPIC -O2 -o no-setgid.so ${./no-setgid.c}
    HOME=$PWD LD_PRELOAD=$PWD/no-setgid.so ./installer --mode unattended --prefix "$PWD/ti"
    rm "$loader"

    mkdir $out
    cp -r ti/*/{bin,include,lib,LICENSE.txt,README.txt} $out/
    runHook postInstall
  '';

  dontFixup = true;

  doInstallCheck = true;
  installCheckPhase = ''
    runHook preInstallCheck
    $out/bin/cl6x --compiler_revision | grep -Fx ${finalAttrs.version}
    runHook postInstallCheck
  '';

  meta = {
    description = "TI C6000 C/C++ compiler, assembler and linker";
    homepage = "https://www.ti.com/tool/C6000-CGT";
    license = lib.licenses.unfree;
    platforms = [ "x86_64-linux" ];
    sourceProvenance = [ lib.sourceTypes.binaryNativeCode ];
  };
})
