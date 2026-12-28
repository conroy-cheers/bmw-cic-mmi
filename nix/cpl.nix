# cpl/tools/build.py, run in the sandbox. Output:
#   usb/          the stick for a first installation: every setting of cpl/stick/CPLSET
#   usb-update/   the same for a car that has CarPlay: its name, drive side, buttons and Auto-open stay as they are
#   recovery/     the stick that uninstalls CarPlay
#   release/      the two release zips
# The MFi identity is not in any of them: the Nix store can be read by everybody (nix/README.md).
{
  lib,
  stdenvNoCC,
  python3,
  strip-nondeterminism,
  unzip,
  root,
  submodules,
  qnx-sdk-sh4,
  ti-cgt-c6000,
  c64avc-blobs,
  oem-icons,
}:

stdenvNoCC.mkDerivation (finalAttrs: {
  pname = "cic-cpl";
  version =
    let
      header = builtins.readFile (root + "/cpl/src/cic/cpl_paths.h");
    in
    builtins.head (builtins.match ''.*#define CPL_VERSION +"([0-9.]+)".*'' header);

  src = lib.fileset.toSource {
    inherit root;
    fileset = lib.fileset.unions [
      (root + "/NOTICE")
      (root + "/aa/tools/encdec_sh.py")
      (root + "/com/c64avc")
      (root + "/com/wireless")
      (root + "/cpl/LICENSE")
      (root + "/cpl/installer")
      (root + "/cpl/patches")
      (root + "/cpl/src")
      (root + "/cpl/stick")
      (root + "/cpl/third_party")
      (root + "/cpl/tools")
    ];
  };

  nativeBuildInputs = [
    python3
    strip-nondeterminism
    unzip
  ];

  env = {
    inherit (qnx-sdk-sh4) QNX_HOST QNX_TARGET;
    TI_CGT = "${ti-cgt-c6000}";
    DSP_BUILD = "${c64avc-blobs}";
    ICONS_DIR = "${oem-icons}";
  };

  postUnpack = lib.concatStrings (
    lib.mapAttrsToList (path: src: ''
      mkdir -p $sourceRoot/${path}
      cp -r --no-preserve=mode ${src}/. $sourceRoot/${path}/
    '') submodules
  );

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    # a zip has no times before 1980
    find . -exec touch -h -d @315532800 {} +
    python3 cpl/tools/build.py --out "$PWD/out"
    strip-nondeterminism --type zip out/*.zip
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm644 -t $out/release out/*.zip
    # the zips are the sticks with their licences
    unzip -q out/cic_cpl-${finalAttrs.version}.zip -d $out/usb
    unzip -q out/cic_cpl-recovery.zip -d $out/recovery

    cp -r $out/usb $out/usb-update
    rm $out/usb-update/CPLSET/{name.txt,drive.txt,buttons.txt,autostart.off}
    sed -i '/^autostart\.off$/d' $out/usb-update/CPLSET/switches.list
    runHook postInstall
  '';

  # SH4 programs, already stripped
  dontFixup = true;

  doInstallCheck = true;
  installCheckPhase = ''
    runHook preInstallCheck
    python3 -I ${./check_stick.py} $out/usb
    python3 -I ${./check_stick.py} $out/usb-update
    if grep -rlF "$NIX_STORE" $out/usb $out/usb-update $out/recovery; then
      echo "these files name the Nix store" >&2
      exit 1
    fi
    runHook postInstallCheck
  '';

  meta = {
    description = "Apple CarPlay for the BMW CIC, as the contents of its installer stick";
    license = with lib.licenses; [
      gpl3Only
      unfreeRedistributable
    ];
    platforms = [ "x86_64-linux" ];
  };
})
