{
  description = "lopan - a map of a code base";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs }:
    let
      systems = [ "x86_64-linux" "aarch64-linux" ];
      forAll = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});
      # the languages lopan-ts can read: a grammar here, a query in lang/.
      # (a name with _ is the grammar tree-sitter-<name with ->)
      languages = [
        "c" "cpp" "javascript" "typescript" "tsx" "haskell"
        "python" "go" "java" "kotlin" "c_sharp" "rust" "ruby" "lua" "zig"
        "ocaml" "ocaml_interface" "scheme" "commonlisp" "lean" "rocq" "nasm" "gas"
        "php" "scala" "swift" "bash" "elixir" "clojure" "agda" "nix"
      ];
      grammarsOf = pkgs: pkgs.linkFarm "lopan-grammars" (map (l: {
        name = "${l}.so";
        path = "${pkgs.tree-sitter-grammars."tree-sitter-${builtins.replaceStrings [ "_" ] [ "-" ] l}"}/parser";
      }) languages);
    in
    {
      packages = forAll (pkgs: rec {
        grammars = grammarsOf pkgs;
        lopan = pkgs.stdenv.mkDerivation {
          pname = "lopan";
          version = "0.2.0";
          src = pkgs.lib.cleanSource ./.;
          nativeBuildInputs = [ pkgs.just pkgs.pkg-config ];
          buildInputs = [ pkgs.tree-sitter pkgs.sdl3 ];
          LOPAN_FONTS = "${pkgs.dejavu_fonts}/share/fonts/truetype";
          nativeCheckInputs = [ pkgs.git ];
          LOPAN_GRAMMARS = grammars;
          buildPhase = ''
            runHook preBuild
            just cc=$CC dist dist/lopan
            runHook postBuild
          '';
          doCheck = true;
          checkPhase = "sh tests/run.sh dist/lopan";
          installPhase = ''
            install -Dm755 dist/lopan $out/bin/lopan
            install -Dm755 dist/lopan-ts $out/bin/lopan-ts
            install -Dm755 dist/lopan-app $out/bin/lopan-app
            mkdir -p $out/share/lopan
            cp -rL dist/lang/* $out/share/lopan/
          '';
          meta.mainProgram = "lopan";
        };
        default = lopan;
      });

      devShells = forAll (pkgs: {
        default = pkgs.mkShell {
          packages = with pkgs; [ just clang clang-tools gdb pkg-config tree-sitter sdl3 ];
          LOPAN_GRAMMARS = grammarsOf pkgs;
          LOPAN_FONTS = "${pkgs.dejavu_fonts}/share/fonts/truetype";
        };
      });

      formatter = forAll (pkgs: pkgs.nixfmt-rfc-style);
    };
}
