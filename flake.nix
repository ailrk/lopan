{
  description = "lopan - a map of a code base";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  # what reads a folder of code. Where it is, is said here only; which commit, in flake.lock (tools/lopan-code.sh reads both there)
  inputs.lopan-code.url = "github:ailrk/lopan-code";
  inputs.lopan-code.inputs.nixpkgs.follows = "nixpkgs";

  outputs = { self, nixpkgs, lopan-code }:
    let
      systems = [ "x86_64-linux" "aarch64-linux" "aarch64-darwin" ];
      forAll = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});
      # the languages lopan-code reads
      languages = lopan-code.lib.languages;
      # the web site reads them all: each grammar is a module of its own,
      # fetched only by a page whose project has that language
      wasmLanguages = languages;
      # the package a grammar's sources are in (some share one)
      grammarPkg = l: if l == "tsx" then "typescript" else if l == "ocaml_interface" then "ocaml" else if l == "wast" then "wat" else l;
      # the version, in one place: VERSION
      number = nixpkgs.lib.removeSuffix "\n" (builtins.readFile ./VERSION);
      # Between releases it is said with the commit (tools/version.sh). A
      # flake doesn't see the tags, so the changelog tells: at a release
      # nothing stands under "Unreleased".
      released = nixpkgs.lib.hasInfix "## Unreleased\n\n## ${number}\n" (builtins.readFile ./CHANGELOG.md);
      commit = self.shortRev or self.dirtyShortRev or "";
      version = if released || commit == "" then number else "${number}+${commit}";
      # SDL for the window only. nixpkgs builds SDL3 with every sound server,
      # the tray and a file dialog that is a GTK program, which is most of a
      # gigabyte to install for a window, a keyboard and a mouse. Without
      # them it is built here (a few minutes) and not fetched.
      sdlOf = pkgs: (pkgs.sdl3.override {
        # a title bar where a Wayland desktop draws none (GNOME): drawn with
        # cairo, not by GTK
        libdecor = pkgs.libdecor.overrideAttrs (old: {
          buildInputs = builtins.filter (p: p != pkgs.gtk3) old.buildInputs;
          mesonFlags = old.mesonFlags ++ [ "-Dgtk=disabled" ];
        });
        alsaSupport = false;
        jackSupport = false;
        pipewireSupport = false;
        pulseaudioSupport = false;
        libusbSupport = false;
        traySupport = false;
      }).overrideAttrs (old: {
        # zenity as the PATH has it, if it does: asking for a directory goes
        # through the desktop's portal first, and zenity only without one
        postPatch = builtins.replaceStrings [ (pkgs.lib.getExe pkgs.zenity) ] [ "zenity" ] (old.postPatch or "");
        # its own tests are not built or run
        cmakeFlags = (old.cmakeFlags or [ ]) ++ [ "-DSDL_TESTS=OFF" "-DSDL_INSTALL_TESTS=OFF" ];
        doCheck = false;
        postInstall = (old.postInstall or "") + "\nmkdir -p $installedTests\n";
        # it opens libdbus by its name, and nixpkgs' looks in the folders only of what it is linked with. Without it there is no
        # folder dialog, no ibus or fcitx where Wayland itself has no way to them, and a dark desktop isn't known for one
        postFixup = (old.postFixup or "") + pkgs.lib.optionalString pkgs.stdenv.hostPlatform.isLinux ''
          patchelf --add-rpath ${pkgs.lib.getLib pkgs.dbus}/lib "$(readlink -f $lib/lib/libSDL3.so.0)"
        '';
      });
      # lopan for Windows, cross-built on x86_64 Linux: nix build .#windows,
      # then run result/lopan.exe (on Windows, or here with Wine)
      windowsOf = pkgs: let
        w = pkgs.pkgsCross.mingw-msvcrt-x86_64;
      in w.stdenv.mkDerivation ({
        pname = "lopan-windows";
        inherit version;
        src = pkgs.lib.cleanSource ./.;
        nativeBuildInputs = [ pkgs.just ];
        buildInputs = [ w.windows.mcfgthreads ];
        LOPAN_CODE = lopan-code;
        TREE_SITTER_SRC = pkgs.tree-sitter.src;
        SDL3_DEV = w.sdl3.dev;
        SDL3_DLL = "${w.sdl3.out}/bin/SDL3.dll";
        MCF_DLL = "${w.windows.mcfgthreads}/bin/libmcfgthread-2.dll";
        FONTS = "${pkgs.dejavu_fonts}/share/fonts/truetype";
        GRAMMARS = builtins.concatStringsSep " " languages;
        buildPhase = ''
          runHook preBuild
          export HOME=$TMPDIR
          mkdir -p dist out/lang/i18n out/lang/fonts
          # the viewer page as a C array, by a program that runs here
          ${pkgs.stdenv.cc}/bin/cc -O1 tools/embed.c -o dist/embed
          ./dist/embed src/viewer.html viewer_html > dist/viewer_html.h
          ./dist/embed src/icon.bmp icon_bmp > dist/icon_bmp.h
          W="-std=c11 -O2 -w -Isrc -Idist -DLOPAN_VERSION=\"${version}\" -D__USE_MINGW_ANSI_STDIO=1"
          core=$(just --set os_src src/os_windows.c --evaluate core)
          gui=$(just --evaluate gui)
          ts=$TREE_SITTER_SRC/lib
          $CC $W $core src/main.c -static -o out/lopan.exe
          # lopan-code, with its own copy of what the two share
          (
            cd $LOPAN_CODE
            its=third_party/lopan/src
            W="-std=c11 -O2 -w -I$its -DLOPAN_VERSION=\"${lopan-code.lib.version}\" -D__USE_MINGW_ANSI_STDIO=1"
            of() { just --set os_src $its/os_windows.c --evaluate $1; }
            $CC $W $(of common) $(of code) src/main.c -static -o $OLDPWD/out/lopan-code.exe
            $CC $W -I$ts/include -I$ts/src $ts/src/lib.c $(of ts) -static -o $OLDPWD/out/lopan-ts.exe
          )
          $CC $W $core agents/lopan_agent.c -static -o out/lopan-agent.exe
          $CC $W $core $gui -I$SDL3_DEV/include $SDL3_DLL -mwindows -o out/lopan-app.exe
          sh tests/windows-gui.sh out
          cp $SDL3_DLL $MCF_DLL out/
          # each grammar from its sources, as lopan-code's lang/grammars says where in them
          for g in $GRAMMARS; do
            dir=$(awk -v n=$g '$1 == n { print $4 }' $LOPAN_CODE/lang/grammars)
            pkg=$g
            case $g in tsx) pkg=typescript ;; ocaml_interface) pkg=ocaml ;; wast) pkg=wat ;; esac
            var=GRAMMAR_SRC_$pkg
            srcdir=''${!var}/$dir
            files=$srcdir/parser.c
            [ -f $srcdir/scanner.c ] && files="$files $srcdir/scanner.c"
            $CC -shared -O2 -w -I$srcdir $files -static-libgcc -o out/lang/$g.so
          done
          cp $LOPAN_CODE/lang/*.scm $LOPAN_CODE/lang/frontends out/lang/
          cat $LOPAN_CODE/lang/layers lang/layers > out/lang/layers
          cp lang/i18n/*.txt lang/i18n/order out/lang/i18n/
          cp $FONTS/DejaVuSans.ttf out/lang/fonts/sans.ttf
          cp $FONTS/DejaVuSans-Bold.ttf out/lang/fonts/bold.ttf
          cp $FONTS/DejaVuSansMono.ttf out/lang/fonts/mono.ttf
          cp $FONTS/DejaVuSansMono-Bold.ttf out/lang/fonts/mono-bold.ttf
          runHook postBuild
        '';
        installPhase = "cp -r out $out";
        dontStrip = true;
      } // builtins.listToAttrs (map (g: {
        name = "GRAMMAR_SRC_${g}";
        value = pkgs.tree-sitter-grammars."tree-sitter-${builtins.replaceStrings [ "_" ] [ "-" ] g}".src;
      }) (pkgs.lib.unique (map grammarPkg languages))));
    in
    {
      packages = forAll (pkgs: rec {
        lopan = pkgs.stdenv.mkDerivation {
          pname = "lopan";
          inherit version;
          LOPAN_VERSION = version;
          src = pkgs.lib.cleanSource ./.;
          nativeBuildInputs = [ pkgs.just pkgs.pkg-config ];
          buildInputs = [ (sdlOf pkgs) ];
          LOPAN_CODE = lopan-code;
          LOPAN_CODE_BUILT = lopan-code.packages.${pkgs.stdenv.hostPlatform.system}.lopan-code;
          LOPAN_FONTS = "${pkgs.dejavu_fonts}/share/fonts/truetype";
          buildPhase = ''
            runHook preBuild
            just cc=$CC dist dist/lopan
            runHook postBuild
          '';
          doCheck = false; # who installs it runs no tests: checks.tests does
          installPhase = ''
            install -Dm755 dist/lopan $out/bin/lopan
            install -Dm755 dist/lopan-code $out/bin/lopan-code
            install -Dm755 dist/lopan-ts $out/bin/lopan-ts
            install -Dm755 dist/lopan-app $out/bin/lopan-app
            if [ -f dist/lopan-agent ]; then install -Dm755 dist/lopan-agent $out/bin/lopan-agent; fi
            mkdir -p $out/share/lopan
            cp -rL dist/lang/* $out/share/lopan/
            # the app among a desktop's applications, with the logo for its icon
            install -Dm644 src/lopan.desktop $out/share/applications/lopan.desktop
            install -Dm644 src/icon-256.png $out/share/icons/hicolor/256x256/apps/lopan.png
            install -Dm644 src/icon-32.png $out/share/icons/hicolor/32x32/apps/lopan.png
          '';
          meta.mainProgram = "lopan";
        };
        default = lopan;

        # the web site (web/): lopan compiled to WebAssembly (wasm/), the page
        # that gives it a repository, and the docs under it. result/ is what
        # GitHub Pages publishes (.github/workflows/pages.yml).
        web = pkgs.stdenv.mkDerivation ({
          pname = "lopan-web";
          inherit version;
          LOPAN_VERSION = version;
          src = pkgs.lib.cleanSource ./.;
          nativeBuildInputs = [ pkgs.just pkgs.emscripten pkgs.python3 pkgs.python3Packages.fonttools ];
          LOPAN_CODE = lopan-code;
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
            cp -r web/index.html web/style.css web/src web/img web/logo*.png $out/
            cp dist/wasm/lopan.js dist/wasm/lopan.wasm dist/wasm/lopan.data dist/wasm/lopan.version dist/wasm/frontends $out/lopan/
            cp -r dist/wasm/grammars $out/lopan/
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
          value = pkgs.tree-sitter-grammars."tree-sitter-${builtins.replaceStrings [ "_" ] [ "-" ] g}".src;
        }) (pkgs.lib.unique (map grammarPkg wasmLanguages))));
      } // pkgs.lib.optionalAttrs (pkgs.stdenv.hostPlatform.system == "x86_64-linux") {
        windows = windowsOf pkgs;
        # not a program but a check: does it compile and link for macOS (tests/mac/build.sh)?
        mac-check = pkgs.runCommandCC "lopan-mac-check" {
          src = pkgs.lib.cleanSource ./.;
          nativeBuildInputs = [ pkgs.zig pkgs.just ];
          LOPAN_VERSION = version;
          SDL3_DEV = (sdlOf pkgs).dev;
          SDL3_LIB = "${pkgs.lib.getLib (sdlOf pkgs)}/lib/libSDL3.so";
          LOPAN_CODE = lopan-code;
        } ''
          cp -r $src lopan && chmod -R u+w lopan && cd lopan
          export HOME=$TMPDIR ZIG_GLOBAL_CACHE_DIR=$TMPDIR/zig ZIG_LOCAL_CACHE_DIR=$TMPDIR/zig
          just cc=$CC viewer
          sh tests/mac/build.sh $TMPDIR/mac
          touch $out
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

      # the tests: the same package, built here with every test run on it (nix flake check, and CI)
      checks = forAll (pkgs: {
        tests = self.packages.${pkgs.stdenv.hostPlatform.system}.lopan.overrideAttrs {
          pname = "lopan-tests";
          nativeCheckInputs = [ pkgs.git pkgs.python3 pkgs.ps ];
          doCheck = true;
          checkPhase = "just cc=$CC one && sh tests/run.sh dist/lopan && sh tests/golden.sh dist/lopan && just cc=$CC agent-way && just cc=$CC props"
            + pkgs.lib.optionalString pkgs.stdenv.hostPlatform.isLinux " && sh tests/opened-by-name.sh dist/lopan-app";
        };
      });

      devShells = forAll (pkgs: {
        default = pkgs.mkShell {
          packages = with pkgs; [ just clang clang-tools pkg-config tree-sitter sdl3 emscripten python3 ]
            ++ (if stdenv.hostPlatform.isLinux then [ gdb ] else [ lldb ]);
          LOPAN_GRAMMARS = lopan-code.packages.${pkgs.stdenv.hostPlatform.system}.grammars;
          LOPAN_FONTS = "${pkgs.dejavu_fonts}/share/fonts/truetype";
        };
      });

      formatter = forAll (pkgs: pkgs.nixfmt-rfc-style);
    };
}
