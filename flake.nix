{
  description = "CarPlay installer stick for the BMW CIC, with its QNX SH4 and TI C6000 compilers";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

    # The git submodules, which a github: flake does not carry. Same commits as in the tree.
    mbedtls = {
      url = "github:Mbed-TLS/mbedtls/068ff080b369adfac81509f9b57b2afabaf82dc5";
      flake = false;
    };
    faad2 = {
      url = "github:knik0/faad2/e8e76f0a44db45aed773a3f62fe35a63c867a738";
      flake = false;
    };
    lwip = {
      url = "github:lwip-tcpip/lwip/77dcd25a72509eb83f72b033d219b1d40cd8eb95";
      flake = false;
    };
    monocypher = {
      url = "github:LoupVaillant/Monocypher/0d85f98c9d9b0227e42cf795cb527dff372b40a4";
      flake = false;
    };
  };

  outputs =
    {
      self,
      nixpkgs,
      mbedtls,
      faad2,
      lwip,
      monocypher,
    }:
    let
      # Both compilers are 32-bit x86 Linux programs.
      system = "x86_64-linux";
      inherit (nixpkgs) lib;
      pkgs = import nixpkgs {
        inherit system;
        config.allowUnfree = true; # the compilers, and AAPlugin's noncommercial parts
      };
      packages = lib.makeScope pkgs.newScope (
        final:
        let
          inherit (final) callPackage;
        in
        {
          root = ./.;
          submodules = {
            "aa/third_party/mbedtls" = mbedtls;
            "cpl/third_party/faad2" = faad2;
            "cpl/third_party/lwip" = lwip;
            "cpl/third_party/monocypher" = monocypher;
          };

          # the toolchain
          qnx-sdk-sh4 = callPackage ./nix/qnx-sdk-sh4.nix { };
          ti-cgt-c6000 = callPackage ./nix/ti-cgt-c6000.nix { };

          # what goes on the stick
          c64avc-blobs = callPackage ./nix/c64avc-blobs.nix { };
          oem-icons = callPackage ./nix/oem-icons.nix { };
          cpl = callPackage ./nix/cpl.nix { };

          # the stick
          mkStickImage = callPackage ./nix/stick-image.nix { };
          stick-image = final.mkStickImage {
            name = "cic-carplay-stick";
            contents = "${final.cpl}/usb";
          };
          stick-image-update = final.mkStickImage {
            name = "cic-carplay-stick-update";
            contents = "${final.cpl}/usb-update";
          };
          recovery-image = final.mkStickImage {
            name = "cic-carplay-recovery";
            contents = "${final.cpl}/recovery";
          };
          copy-to-stick = callPackage ./nix/copy-to-stick.nix { };
        }
      );
      public = lib.getAttrs [
        "qnx-sdk-sh4"
        "ti-cgt-c6000"
        "c64avc-blobs"
        "oem-icons"
        "cpl"
        "stick-image"
        "stick-image-update"
        "recovery-image"
        "copy-to-stick"
      ] packages;
    in
    {
      packages.${system} = public // {
        default = public.stick-image;
      };

      # nix run .#copy-to-stick -- [--update] [--mfi DIR] MOUNTPOINT
      apps.${system}.copy-to-stick = {
        type = "app";
        program = lib.getExe public.copy-to-stick;
        meta.description = "Copy the CarPlay installer onto a mounted FAT32 stick";
      };

      devShells.${system}.default = pkgs.mkShellNoCC {
        packages = [ (pkgs.python3.withPackages (p: [ p.pillow ])) ];
        env = {
          inherit (packages.qnx-sdk-sh4) QNX_HOST QNX_TARGET;
          TI_CGT = "${packages.ti-cgt-c6000}";
          ICONS_DIR = "${packages.oem-icons}";
        };
      };

      checks.${system} = {
        inherit (public) cpl;
        stick-image = public.stick-image.tests.contents;
        stick-image-update = public.stick-image-update.tests.contents;
        recovery-image = public.recovery-image.tests.contents;
      };

      formatter.${system} = pkgs.nixfmt;
    };
}
