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
      # the languages the web site reads: each is linked into the WebAssembly
      # module, so each adds to the download
      wasmLanguages = [ "c" "cpp" "javascript" "typescript" "tsx" "python" "go" "rust" "java" "haskell" "ruby" "lua" "bash" ];
      # the version, in one place: VERSION
      version = nixpkgs.lib.removeSuffix "\n" (builtins.readFile ./VERSION);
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
          inherit version;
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
            if [ -f dist/lopan-agent ]; then install -Dm755 dist/lopan-agent $out/bin/lopan-agent; fi
            mkdir -p $out/share/lopan
            cp -rL dist/lang/* $out/share/lopan/
            # the app among a desktop's applications, with the logo for its icon
            install -Dm644 src/app/lopan.desktop $out/share/applications/lopan.desktop
            install -Dm644 site/logo.png $out/share/icons/hicolor/256x256/apps/lopan.png
          '';
          meta.mainProgram = "lopan";
        };
        default = lopan;

        # the web site (web/): lopan compiled to WebAssembly (wasm/) and the
        # page that gives it a repository. result/ is what to publish.
        web = pkgs.stdenv.mkDerivation ({
          pname = "lopan-web";
          inherit version;
          src = pkgs.lib.cleanSource ./.;
          nativeBuildInputs = [ pkgs.emscripten pkgs.python3 ];
          WASM_GRAMMARS = builtins.concatStringsSep " " wasmLanguages;
          TREE_SITTER_SRC = pkgs.tree-sitter.src;
          LOPAN_FONTS = "${pkgs.dejavu_fonts}/share/fonts/truetype";
          # emscripten's SDL3, which it would otherwise download while building
          sdl3Url = "https://github.com/libsdl-org/SDL/archive/release-3.4.2.zip";
          sdl3Port = pkgs.fetchurl {
            url = "https://github.com/libsdl-org/SDL/archive/release-3.4.2.zip";
            sha512 = "a17fe538993a3956e0b85fda21e7b431244e803a5facb35bb7a2bfd9ee23f1aac65838ed3225f526b81410cae7c23da7c40693c2e791385281f0764239116bce";
          };
          buildPhase = ''
            runHook preBuild
            export HOME=$TMPDIR EM_CACHE=$TMPDIR/emcache
            cp -r ${pkgs.emscripten}/share/emscripten/cache $EM_CACHE
            chmod -R u+w $EM_CACHE
            # unpacked as emscripten would, with the mark it looks for
            mkdir -p $EM_CACHE/ports/sdl3
            python3 -c "import zipfile, sys; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])" $sdl3Port $EM_CACHE/ports/sdl3
            echo "$sdl3Url" > $EM_CACHE/ports/sdl3/.emscripten_url
            cp $sdl3Port $EM_CACHE/ports/sdl3.4.2.zip
            sh wasm/build.sh --bare
            runHook postBuild
          '';
          installPhase = ''
            mkdir -p $out/lopan
            cp -r web/index.html web/style.css web/src $out/
            cp dist/wasm/lopan.js dist/wasm/lopan.wasm dist/wasm/lopan.data dist/wasm/lopan.version $out/lopan/
            # Chinese, Japanese, Korean: fetched by the page only for readers of those
            cp ${pkgs.wqy_microhei}/share/fonts/truetype/wqy-microhei.ttc $out/lopan/fallback.ttc
            # the page's own script and style under the build too: a server may keep them a year
            v=$(cat dist/wasm/lopan.version)
            sed -i "s|src/main.js\"|src/main.js?v=$v\"|; s|style.css\"|style.css?v=$v\"|" $out/index.html
            sed -i "s|'./source.js'|'./source.js?v=$v'|" $out/src/main.js
          '';
        } // builtins.listToAttrs (map (g: {
          # where each grammar's sources are: GRAMMAR_SRC_<name> (wasm/build.sh)
          name = "GRAMMAR_SRC_${g}";
          value = pkgs.tree-sitter-grammars."tree-sitter-${g}".src;
        }) (pkgs.lib.unique (map (l: if l == "tsx" then "typescript" else l) wasmLanguages))));

        # the home page (site/) with the web site under app/: what GitHub Pages
        # publishes (.github/workflows/pages.yml)
        site = pkgs.runCommand "lopan-site" { } ''
          mkdir -p $out
          cp -r ${./site}/. $out/
          chmod -R u+w $out
          rm -f $out/README.md
          cp -r ${web} $out/app
        '';
      });

      # nix run .#serve: the web site on http://localhost:8000
      apps = forAll (pkgs: {
        serve = {
          type = "app";
          program = "${pkgs.writeShellScript "lopan-serve" ''
            echo "lopan on http://localhost:''${1:-8000}"
            exec ${pkgs.python3}/bin/python3 -m http.server "''${1:-8000}" --directory ${self.packages.${pkgs.system}.web}
          ''}";
        };
      });

      devShells = forAll (pkgs: {
        default = pkgs.mkShell {
          packages = with pkgs; [ just clang clang-tools gdb pkg-config tree-sitter sdl3 emscripten python3 ];
          LOPAN_GRAMMARS = grammarsOf pkgs;
          LOPAN_FONTS = "${pkgs.dejavu_fonts}/share/fonts/truetype";
        };
      });

      formatter = forAll (pkgs: pkgs.nixfmt-rfc-style);
    };
}
