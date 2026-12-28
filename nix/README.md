# The CarPlay stick with Nix

The flake packages both compilers, builds the plugin with `cpl/tools/build.py` and makes images of the installer stick.
It needs an x86_64 Linux machine and Nix with flakes; no container and no other tools.

## The compilers' installers

Neither can be downloaded from here, so each is added to the Nix store by hand, once. The names and the contents must be
these (Nix checks the hash):

```bash
nix-store --add-fixed sha256 6.3.2-linux-200709062316.iso                     # QNX Momentics 6.3.2, the Linux disc
nix-store --add-fixed sha256 ti_cgt_c6000_7.4.24_linux_installer_x86.bin      # https://www.ti.com/tool/C6000-CGT
```

## Building

| Package                  | What                                                                                 |
| ------------------------ | ------------------------------------------------------------------------------------ |
| `stick-image` (default)  | the stick for a first installation                                                   |
| `stick-image-update`     | the same for a car that has CarPlay: its name, drive side, buttons and Auto-open stay |
| `recovery-image`         | the stick that uninstalls CarPlay                                                    |
| `cpl`                    | the contents of the three (`usb/`, `usb-update/`, `recovery/`) and the release zips  |
| `copy-to-stick`          | puts them on a stick that is formatted already                                       |
| `c64avc-blobs`           | the H.264 decoder for each DSP image                                                 |
| `qnx-sdk-sh4`, `ti-cgt-c6000` | the compilers                                                                   |

```bash
nix build                          # result/cic-carplay-stick.img
nix build .#stick-image-update
nix flake check                    # the images read back and compared with what went in
nix develop                        # a shell with QNX_HOST, QNX_TARGET, TI_CGT and ICONS_DIR for cpl/tools/build.py
```

## Onto a stick

An image is a whole stick, a partition table and one FAT32 partition of 512 MiB. Writing it **erases the stick**; check the
device's name with `lsblk` first:

```bash
sudo dd if=result/cic-carplay-stick.img of=/dev/sdX bs=4M conv=fsync status=progress
```

Or, without erasing anything, onto a FAT32 stick that is mounted:

```bash
nix run .#copy-to-stick -- [--update] [--mfi /path/to/mfi] /run/media/$USER/STICK
```

It moves an installer that is there to `OLD-<date>/` and compares the copy.

## The MFi identity

A first installation needs `MFI/certificate.p7b` and `MFI/identity.pk8` on the stick. They are private, and everybody on
the machine can read the Nix store, so no package has them: give them to `copy-to-stick` with `--mfi`, or copy the `MFI`
directory onto the stick after writing the image. A car in which CarPlay works does not need them again.

## Updating

- The submodules are inputs in `flake.nix`: when one moves, put its new commit there too and run `nix flake lock`.
- `extract_qnx632.py` reads the QNX disc's archive without running its installer (`extract_qnx632.LICENSE`).
