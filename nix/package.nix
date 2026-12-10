# The program for players (make tcc): it holds no code of the game and
# translates the player's copy on their machine, so it builds from the
# repository alone.
{
  lib,
  stdenv,
  pkg-config,
  makeWrapper,
  python3,
  sdl3,
  binutils-unwrapped,
  runtimeShell,
  rev ? "dev",
  revTime ? 0,
}:

let
  # the unwrapped driver: the hot module is built with -nostdinc and
  # -nostdlib, and the cc-wrapper would add the C library's paths back
  gcc = stdenv.cc.cc;
in
stdenv.mkDerivation {
  pname = "resettlered4";
  version = rev;

  src = lib.fileset.toSource {
    root = ../.;
    fileset = lib.fileset.unions [
      ../Makefile
      ../LICENSE
      ../recomplauncher.json
      ../recomp
      ../common
      ../config
      ../runtime
      ../patches
      ../third_party
      ../tools
      ../assets
      ../packaging
    ];
  };

  nativeBuildInputs = [
    pkg-config
    makeWrapper
    python3
  ];
  buildInputs = [ sdl3 ];

  enableParallelBuilding = true;
  # no .git in the store: the revision the launcher shows comes from the flake
  makeFlags = [
    "REV=${rev}"
    "REV_TIME=${toString revTime}"
  ];
  buildFlags = [ "tcc" ];

  # SDL_GetBasePath is the folder of the real executable: tcc/ and gcc/
  # sit next to it, as in the packages of tools/package.sh
  installPhase = ''
    runHook preInstall
    d=$out/libexec/resettlered4
    mkdir -p $d/gcc/bin $out/bin
    cp build/resettlered4-tcc $d/resettlered4
    cp -R build/tcc $d/
    rm -f $d/tcc/.stamp
    cp recomplauncher.json $d/
    ln -s ${gcc}/bin/gcc $d/gcc/bin/gcc
    ln -s ${binutils-unwrapped}/bin/as $d/gcc/bin/as
    ln -s ${binutils-unwrapped}/bin/ld $d/gcc/bin/ld
    makeWrapper $d/resettlered4 $out/bin/resettlered4
    substitute ${./resettlered4-setup.sh} $out/bin/resettlered4-setup \
      --subst-var-by bash ${runtimeShell} --subst-var-by prog $d/resettlered4
    substitute ${./resettlered4-play.sh} $out/bin/resettlered4-play \
      --subst-var-by bash ${runtimeShell} --subst-var-by prog $d/resettlered4
    chmod +x $out/bin/resettlered4-setup $out/bin/resettlered4-play

    install -Dm644 packaging/linux/resettlered4.desktop $out/share/applications/resettlered4.desktop
    for png in assets/icon-*.png; do
      size=''${png##*/icon-}
      size=''${size%.png}
      install -Dm644 $png $out/share/icons/hicolor/''${size}x''${size}/apps/resettlered4.png
    done
    install -Dm644 LICENSE $out/share/licenses/resettlered4/LICENSE
    runHook postInstall
  '';

  meta = {
    description = "Static recompilation of Die Siedler IV Gold (bring your own GOG copy)";
    homepage = "https://github.com/fthomys/ReSettlered4";
    license = lib.licenses.gpl3Only;
    mainProgram = "resettlered4";
    platforms = [
      "x86_64-linux"
      "aarch64-linux"
    ];
  };
}
