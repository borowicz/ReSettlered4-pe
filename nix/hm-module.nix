# Home Manager: programs.resettlered4 (docs/nix.md)
self:
{
  config,
  lib,
  pkgs,
  ...
}:

let
  cfg = config.programs.resettlered4;
  inherit (lib) mkOption types;

  setFlags = lib.concatLists (
    lib.mapAttrsToList (k: v: [
      "--set"
      "${k}=${toString v}"
    ]) cfg.settings
  );
  flags = [
    "--user-dir"
    cfg.dataDir
  ]
  ++ setFlags
  ++ cfg.extraArgs;

  # the same data folder and switches for the launcher window, setup and play
  wrapped = pkgs.symlinkJoin {
    name = "resettlered4-configured";
    paths = [ cfg.package ];
    nativeBuildInputs = [ pkgs.makeWrapper ];
    postBuild = ''
      wrapProgram $out/bin/resettlered4 --add-flags ${lib.escapeShellArg (lib.escapeShellArgs flags)}
      wrapProgram $out/bin/resettlered4-play \
        --set RESETTLERED4_DATA ${lib.escapeShellArg cfg.dataDir} \
        --add-flags ${lib.escapeShellArg (lib.escapeShellArgs (setFlags ++ cfg.extraArgs))}
      wrapProgram $out/bin/resettlered4-setup --set RESETTLERED4_DATA ${lib.escapeShellArg cfg.dataDir}
    '';
  };
in
{
  options.programs.resettlered4 = {
    enable = lib.mkEnableOption "ReSettlered IV, Die Siedler IV Gold recompiled";

    package = mkOption {
      type = types.package;
      default = self.packages.${pkgs.stdenv.hostPlatform.system}.default;
      defaultText = lib.literalExpression "resettlered4.packages.\${system}.default";
      description = "The ReSettlered IV package.";
    };

    dataDir = mkOption {
      type = types.str;
      default = "${config.xdg.dataHome}/ReSettlered4";
      defaultText = lib.literalExpression ''"''${config.xdg.dataHome}/ReSettlered4"'';
      description = "Saved games, settings, the game copy and the translated code.";
    };

    game = mkOption {
      type = types.nullOr types.str;
      default = null;
      example = "/home/me/Games/Heroic/Settlers 4 Gold";
      description = ''
        The installed GOG game (the folder holding Exe/S4_Main.exe) or GOG's
        offline installer. When set, a user service copies it into dataDir
        and translates it (resettlered4-setup), and a desktop entry starts
        the game directly (resettlered4-play). The game is only read.
      '';
    };

    setup.onLogin = mkOption {
      type = types.bool;
      default = true;
      description = ''
        Run the setup service at login as well as on a switch. When nothing
        changed it returns at once; after an update of the program it
        translates again.
      '';
    };

    settings = mkOption {
      type = types.attrsOf (types.either types.int types.str);
      default = { };
      example = {
        skip_intro = 1;
        vsync = 0;
      };
      description = ''
        Runtime settings and patch switches (runtime/patchlist.h), passed
        as --set KEY=N over settings.ini.
      '';
    };

    extraArgs = mkOption {
      type = types.listOf types.str;
      default = [ ];
      example = [
        "--display"
        "2"
      ];
      description = "More arguments for the launcher window and resettlered4-play.";
    };
  };

  config = lib.mkIf cfg.enable {
    home.packages = [ wrapped ];

    systemd.user.services.resettlered4-setup = lib.mkIf (cfg.game != null) {
      Unit.Description = "ReSettlered IV: copy and translate the game";
      Service = {
        Type = "oneshot";
        ExecStart = "${wrapped}/bin/resettlered4-setup ${lib.escapeShellArg cfg.game}";
        # translating and building the hot module take minutes on first run
        TimeoutStartSec = "1h";
        Nice = 10;
      };
      Install.WantedBy = lib.mkIf cfg.setup.onLogin [ "default.target" ];
    };

    xdg.desktopEntries.resettlered4-play = lib.mkIf (cfg.game != null) {
      name = "ReSettlered IV (play)";
      genericName = "Die Siedler IV Gold";
      exec = "${wrapped}/bin/resettlered4-play";
      icon = "resettlered4";
      categories = [
        "Game"
        "StrategyGame"
      ];
    };
  };
}
