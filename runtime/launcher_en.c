/* English texts of the launcher window (launcher.h). */
#include "launcher.h"

static const char *const texts[T_COUNT] = {
    [T_SUBTITLE] = "for The Settlers IV Gold Edition",
    [T_QUIT] = "Quit",
    [T_BACK] = "Back",
    [T_NEXT] = "Next",
    [T_OK] = "OK",
    [T_ERROR] = "Error",
    [T_WELCOME_TITLE] = "Welcome",
    [T_WELCOME_TEXT] = "ReSettlered IV runs The Settlers IV Gold Edition as a native "
        "program on this computer. The game is not included. You need your own copy, "
        "the Gold Edition from GOG.",
    [T_WELCOME_FOLDER] = "Choose the folder The Settlers IV is installed in (the one "
        "with the folder Exe in it); it is only read. Or choose GOG's offline installer: "
        "ReSettlered IV unpacks the game from it into its data folder, no Windows "
        "needed. Saved games and settings go to the data folder.",
    [T_CHOOSE_FOLDER] = "Game folder…",
    [T_NO_GAME] = "%s holds no Settlers IV: Exe/S4_Main.exe is missing.",
    [T_CHOOSE_INSTALLER] = "GOG installer…",
    [T_INSTALLER_FILES] = "GOG offline installer (.exe)",
    [T_FOUND_GAME] = "%s has The Settlers IV installed in %s. Use this copy, or choose "
        "another game folder or GOG's offline installer.",
    [T_USE_FOUND] = "Use this copy",
    [T_UNPACK_TITLE] = "Unpacking the game",
    [T_UNPACK_TEXT] = "ReSettlered IV takes the game files out of GOG's installer and puts "
        "them into its data folder: %d of %d MB.",
    [T_UNPACK_FAILED] = "The installer could not be unpacked.",
    [T_TRANSLATE_TITLE] = "Translating the game",
    [T_TRANSLATE_TEXT] = "The game is translated into code for this computer. This takes "
        "a few seconds and happens again when ReSettlered IV or the game changes.",
    [T_TRANSLATE_FAILED] = "The game could not be translated.",
    [T_HOT_TITLE] = "Optimizing the game",
    [T_HOT_TEXT] = "%s is optimizing the translated game: %d of %d.",
    [T_TIME_SPENT] = "%s so far",
    [T_TIME_LEFT] = "%s so far, about %s left",
    [T_HOT_FAILED] = "The faster code could not be built. The game runs, only slower.",
    [T_TRANSLATED] = "The game has been translated again.",
    [T_PLAY] = "Play",
    [T_SETTINGS] = "Settings",
    [T_PATCHES] = "Patches",
    [T_TOOLS] = "Tools",
    [T_GAME_AT] = "Game folder: %s",
    [T_GAME_FAILED] = "The game stopped with an error.",
    [T_GAME_CRASHED] = "The game ended unexpectedly (code %d).",
    [T_SEE_LOG] = "The log has the details.",
    [T_SETTINGS_TEXT] = "Settings apply from the next start of the game.",
    [T_SET_LANGUAGE] = "Language: %s",
    [T_SET_RENDERER] = "Drawing: %s",
    [T_RENDER_GPU] = "graphics card",
    [T_RENDER_SOFTWARE] = "software",
    [T_SET_LOG] = "Log: %s",
    [T_SET_FPS] = "Show frame rate: %s",
    [T_ON] = "on",
    [T_SET_VSYNC] = "VSync: %s",
    [T_SET_DISCORD] = "Discord status: %s",
    [T_GAME_MENU_TEXT] = "ReSettlered IV's settings and patches, here in the game.",
    [T_GAME_SETTINGS_TEXT] = "These settings apply at once.",
    [T_LOG_NORMAL] = "normal",
    [T_LOG_DETAILED] = "detailed",
    [T_LOG_EVERYTHING] = "everything",
    [T_PATCHES_TEXT] = "Small changes to the game, each of which can be switched off. "
        "Switched off, the game behaves as the original. They apply from the next start "
        "of the game.",
    [T_PATCHES_TEXT_GAME] = "Small changes to the game, each of which can be switched off. "
        "Switched off, the game behaves as the original. A change applies at once, unless the page "
        "asks for a restart.",
    [T_GROUP_COMFORT] = "Comfort",
    [T_RESTART_HINT] = "Takes effect when the game starts again.",
    [T_RESTART_NOW] = "Restart now",
    [T_PATCH_DRAG_SCROLL] = "Dragging with the right button",
    [T_PATCH_DRAG_SCROLL_HINT] = "Also with scrolling at the screen border on. The "
        "original turns dragging off in fullscreen then.",
    [T_PATCH_DRAG_BOARD] = "Grab the map",
    [T_PATCH_DRAG_BOARD_HINT] = "The right button grabs the map as in ReSettlered II: "
        "the map follows the pointer, and the pointer stays free.",
    [T_PATCH_SKIP_INTRO] = "Skip intro",
    [T_PATCH_SKIP_INTRO_HINT] = "No Ubisoft or Blue Byte logo and no opening cinematic: "
        "the game starts in the main menu.",
    [T_TOOLS_TEXT] = "The game folder, the translation and ReSettlered IV's folders.",
    [T_CHANGE_FOLDER] = "Choose another game folder…",
    [T_UNPACK_INSTALLER] = "Unpack a GOG installer…",
    [T_RETRANSLATE] = "Translate again",
    [T_OPEN_SAVES] = "Open saved games",
    [T_OPEN_DATA] = "Open data folder",
    [T_OPEN_LOG] = "Open log",
    [T_OPEN_LOG_SHORT] = "Open log",
    [T_LANGUAGE_TITLE] = "Language",
    [T_SET_GAME_LANGUAGE] = "Game language: %s",
    [T_GAME_LANGUAGE_TITLE] = "Game language",
    [T_AS_INSTALLED] = "As installed: %s",
    [T_UPDATE_AVAILABLE] = "ReSettlered IV %s is available.",
    [T_UPDATE_BUTTON] = "Update",
    [T_UPDATE_TITLE] = "Updating ReSettlered IV",
    [T_UPDATE_TEXT] = "Downloading and installing version %s. ReSettlered IV restarts when it is done.",
    [T_UPDATE_AMOUNT] = "%.1f of %.1f MB (%d %%)",
    [T_UPDATE_RATE] = ", %.1f MB/s, about %s left",
    [T_UPDATE_FAILED] = "The update failed.",
    [T_SET_UPDATES] = "Updates: %s",
    [T_UPD_STABLE] = "stable",
    [T_UPD_NIGHTLY] = "nightly",
    [T_OFF] = "off",
    [T_CHECK_UPDATES] = "Check for updates",
    [T_UPDATE_NONE] = "ReSettlered IV is up to date.",
    [T_UPDATE_CHECK_FAILED] = "Could not reach GitHub to check for updates. Details are in the log.",
    [T_UPDATE_SELF_BUILT] = "This copy was built from source and does not update itself. Use git pull "
        "and make tcc to get the new version.",
    [T_DOWNGRADE_TITLE] = "Older version",
    [T_DOWNGRADE_TEXT] = "This version is older than the one that ran last (built %s, this one %s). That "
        "is fine: saved games, settings and the game stay as they are. Patches this version does not "
        "have yet are missing here.",
    [T_PROJECTS] = "Other projects",
    [T_PROJECTS_TITLE] = "ReSettlered projects",
    [T_PROJECT_S2] = "The Settlers II Gold Edition, recompiled into a native program the same way as "
        "ReSettlered IV.",
    [T_PROJECT_OPEN] = "Open on GitHub",
};

const Language language_en = {"en", "English", 0, false, texts};
