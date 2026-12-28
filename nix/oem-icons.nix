# The CarPlay page's exit icons (cpl/tools/make_oem_icon.py makes others), from the project's release.
{ fetchzip }:

fetchzip {
  name = "cic-oem-icons";
  url = "https://github.com/wdijahah/bmw-cic-mmi/releases/download/2026.12.16/cic_install-2026.12.16.zip";
  stripRoot = false;
  postFetch = ''
    mv $out/ICONS/*.png $TMPDIR/
    rm -r $out
    mkdir $out
    mv $TMPDIR/*.png $out/
  '';
  hash = "sha256-RpL3YHULaNB6DzHiYPAmKzpC+zr03HXfI08BQpDlm8o=";
}
