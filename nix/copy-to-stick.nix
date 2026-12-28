# The stick's contents onto a stick that is there already, with the MFi identity if it is given.
{
  writeShellApplication,
  coreutils,
  diffutils,
  findutils,
  gnugrep,
  util-linux,
  cpl,
}:

writeShellApplication {
  name = "copy-to-stick";
  runtimeInputs = [
    coreutils
    diffutils
    findutils
    gnugrep
    util-linux
  ];
  text = ''
    usage() {
      echo "usage: copy-to-stick [--update] [--mfi DIR] MOUNTPOINT"
      echo "  --update   the car has CarPlay: its name, drive side, buttons and Auto-open stay as they are"
      echo "  --mfi DIR  certificate.p7b and identity.pk8, needed for a first installation (private)"
      echo "Never formats and never deletes: an older installer is moved to OLD-<date> on the stick."
    }
    die() { echo "copy-to-stick: $*" >&2; exit 1; }

    files=${cpl}/usb mfi=
    while [ $# -gt 0 ]; do
      case $1 in
        --update) files=${cpl}/usb-update ;;
        --mfi) mfi=''${2:?--mfi needs a directory}; shift ;;
        -h | --help) usage; exit ;;
        -*) usage >&2; exit 1 ;;
        *) break ;;
      esac
      shift
    done
    [ $# = 1 ] || { usage >&2; exit 1; }
    stick=$(realpath "$1")

    [ "$(findmnt -no TARGET -T "$stick")" = "$stick" ] || die "$stick is not a mount point"
    [ "$(findmnt -no FSTYPE -T "$stick")" = vfat ] || die "$stick is not FAT32"
    dev=$(findmnt -no SOURCE -T "$stick")
    lsblk -nso TRAN "$dev" | grep -qx ' *usb *' || die "$dev is not on a USB device"
    if [ -n "$mfi" ]; then
      for f in certificate.p7b identity.pk8; do [ -f "$mfi/$f" ] || die "no $mfi/$f"; done
    fi

    old=$stick/OLD-$(date +%Y%m%d-%H%M%S)
    for f in copie_scr.sh VERSION CPL CPLSET ICONS INSTMENU AAP; do
      [ -e "$stick/$f" ] || continue
      mkdir -p "$old"
      mv "$stick/$f" "$old/"
    done
    cp -r --no-preserve=mode,ownership "$files"/. "$stick"/
    if [ -n "$mfi" ]; then
      mkdir -p "$stick/MFI"
      cp --no-preserve=mode,ownership "$mfi"/{certificate.p7b,identity.pk8} "$stick/MFI/"
    fi
    sync -f "$stick"

    (cd "$files" && find . -type f -print0) | while IFS= read -r -d "" f; do
      cmp "$files/$f" "$stick/$f" || die "the copy differs: $f"
    done
    [ ! -e "$old" ] || echo "The older installer is in $old"
    [ -f "$stick/MFI/identity.pk8" ] || echo "No MFI/ on the stick: fine if CarPlay already works in the car"
    echo "Copied and compared. Unmount it: udisksctl unmount -b $dev"
  '';
}
