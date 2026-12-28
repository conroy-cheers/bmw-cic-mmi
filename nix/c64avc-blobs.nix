# The H.264 decoder for each DSP image, as cpl/tools/build.py keeps them (DSP_BUILD): it finds them unchanged there and
# does not build them again. Apart from cpl, so that a change to the plugin does not rebuild them.
{
  lib,
  stdenvNoCC,
  symlinkJoin,
  python3,
  root,
  ti-cgt-c6000,
}:

let
  # DSP_IMAGES of cpl/tools/build.py; one that is missing here makes cpl's build fail
  images = [
    "2356132"
    "2363004"
    "2362340"
    "2362232"
    "2026684"
  ];

  meta = {
    description = "H.264 decoder for the BMW CIC's DM642 DSP";
    license = lib.licenses.gpl3Only;
    platforms = [ "x86_64-linux" ];
  };

  blob =
    image:
    stdenvNoCC.mkDerivation {
      name = "c64avc-blob-${image}";

      src = lib.fileset.toSource {
        inherit root;
        fileset = lib.fileset.unions [
          (root + "/com/c64avc")
          (root + "/cpl/tools/build.py")
        ];
      };

      nativeBuildInputs = [ python3 ];

      env.TI_CGT = "${ti-cgt-c6000}";

      dontConfigure = true;

      buildPhase = ''
        runHook preBuild
        DSP_BUILD=$PWD/dsp PYTHONPATH=cpl/tools python3 -c \
          'import build; print(build.h264_blob("${image}")[1])'
        runHook postBuild
      '';

      installPhase = ''
        runHook preInstall
        for d in dsp/dsp-*; do
          install -Dm644 -t $out/''${d#dsp/} $d/blob.{bin,map,sha256}
        done
        runHook postInstall
      '';

      dontFixup = true;

      inherit meta;
    };
in
symlinkJoin {
  name = "c64avc-blobs";
  paths = map blob images;
  inherit meta;
}
