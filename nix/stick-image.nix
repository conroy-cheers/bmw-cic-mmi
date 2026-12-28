# An image of a whole USB stick: one FAT32 partition with `contents` at its root. The free space is for what the
# installer writes back: logs (CPLOGS/) and, from the install menu, the CIC's flash (128 MiB).
{
  lib,
  runCommand,
  dosfstools,
  mtools,
  util-linux,
}:

{
  name,
  contents,
  label ? "CICCPL",
  sizeMiB ? 512,
}:

let
  # 1 MiB before the partition, as partitioning tools leave it
  startMiB = 1;
  image = "${name}.img";
  self =
    runCommand name
      {
        nativeBuildInputs = [
          dosfstools
          mtools
          util-linux
        ];
        # FAT times start in 1980 and have no time zone
        env = {
          SOURCE_DATE_EPOCH = 315532800;
          TZ = "UTC";
          MTOOLS_SKIP_CHECK = 1;
        };
        passthru = {
          imagePath = image;
          tests.contents =
            runCommand "${name}-check"
              {
                nativeBuildInputs = [
                  dosfstools
                  mtools
                  util-linux
                ];
                env.MTOOLS_SKIP_CHECK = 1;
              }
              ''
                img=${self}/${image}
                sfdisk --dump $img | grep -E 'start= *${toString (startMiB * 2048)},.*type=c'
                dd if=$img of=part.img bs=1M skip=${toString startMiB} status=none
                fsck.fat -n part.img
                mkdir files
                mcopy -s -i part.img '::*' files/
                diff -r ${contents} files
                touch $out
              '';
        };
        meta = {
          description = "USB stick image: ${name}";
          platforms = lib.platforms.linux;
        };
      }
      ''
            cp -r --no-preserve=mode ${contents} files
            find files -exec touch -h -d @$SOURCE_DATE_EPOCH {} +

            mkdir $out
            img=$out/${image}
            truncate -s ${toString sizeMiB}M $img
            printf 'label: dos\nlabel-id: 0x43494350\nstart=${toString startMiB}MiB, type=c\n' | sfdisk --quiet $img
        mkfs.fat --invariant -F 32 -n ${label} --offset ${toString (startMiB * 2048)} $img \
              ${toString ((sizeMiB - startMiB) * 1024)}
            mcopy -spm -i $img@@${toString startMiB}M files/* ::
      '';
in
# below this FAT32 has too few clusters
assert sizeMiB >= 64;
self
