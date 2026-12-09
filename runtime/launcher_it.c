/* Italian texts of the launcher window (launcher.h). */
#include "launcher.h"

static const char *const texts[T_COUNT] = {
    [T_SUBTITLE] = "per The Settlers IV Gold Edition",
    [T_QUIT] = "Esci",
    [T_BACK] = "Indietro",
    [T_NEXT] = "Avanti",
    [T_OK] = "OK",
    [T_ERROR] = "Errore",
    [T_WELCOME_TITLE] = "Benvenuto",
    [T_WELCOME_TEXT] = "ReSettlered IV esegue The Settlers IV Gold Edition come programma "
        "nativo su questo computer. Il gioco non è incluso. Serve una copia propria, la "
        "Gold Edition di GOG.",
    [T_WELCOME_FOLDER] = "Scelga la cartella in cui è installato The Settlers IV (quella "
        "che contiene la cartella Exe); viene solo letta. Oppure scelga l'installer offline "
        "di GOG: ReSettlered IV estrae il gioco da lì nella propria cartella dati, senza "
        "bisogno di Windows. Anche i salvataggi e le impostazioni vanno nella cartella dati.",
    [T_CHOOSE_FOLDER] = "Cartella del gioco…",
    [T_NO_GAME] = "%s non contiene The Settlers IV: manca Exe/S4_Main.exe.",
    [T_CHOOSE_INSTALLER] = "Installer GOG…",
    [T_INSTALLER_FILES] = "Installer offline di GOG (.exe)",
    [T_FOUND_GAME] = "%s ha installato The Settlers IV in %s. Usi questa copia, oppure "
        "scelga un'altra cartella del gioco o l'installer offline di GOG.",
    [T_USE_FOUND] = "Usa questa copia",
    [T_UNPACK_TITLE] = "Estrazione del gioco",
    [T_UNPACK_TEXT] = "ReSettlered IV estrae i file del gioco dall'installer di GOG e li "
        "mette nella propria cartella dati: %d di %d MB.",
    [T_UNPACK_FAILED] = "Impossibile estrarre l'installer.",
    [T_TRANSLATE_TITLE] = "Traduzione del gioco",
    [T_TRANSLATE_TEXT] = "Il gioco viene tradotto in codice per questo computer. Richiede "
        "qualche secondo e viene ripetuto quando ReSettlered IV o il gioco cambiano.",
    [T_TRANSLATE_FAILED] = "Impossibile tradurre il gioco.",
    [T_HOT_TITLE] = "Ottimizzazione del gioco",
    [T_HOT_TEXT] = "%s sta ottimizzando il gioco tradotto: %d di %d.",
    [T_TIME_SPENT] = "%s finora",
    [T_TIME_LEFT] = "%s finora, circa %s rimanenti",
    [T_HOT_FAILED] = "Impossibile compilare il codice più veloce. Il gioco funziona, solo più lentamente.",
    [T_TRANSLATED] = "Il gioco è stato tradotto di nuovo.",
    [T_PLAY] = "Gioca",
    [T_SETTINGS] = "Impostazioni",
    [T_PATCHES] = "Patch",
    [T_TOOLS] = "Strumenti",
    [T_GAME_AT] = "Cartella del gioco: %s",
    [T_GAME_FAILED] = "Il gioco si è fermato con un errore.",
    [T_GAME_CRASHED] = "Il gioco è terminato inaspettatamente (codice %d).",
    [T_SEE_LOG] = "I dettagli sono nel log.",
    [T_SETTINGS_TEXT] = "Le impostazioni si applicano dal prossimo avvio del gioco.",
    [T_SET_LANGUAGE] = "Lingua: %s",
    [T_SET_RENDERER] = "Rendering: %s",
    [T_RENDER_GPU] = "scheda grafica",
    [T_RENDER_SOFTWARE] = "software",
    [T_SET_LOG] = "Log: %s",
    [T_SET_FPS] = "Mostra frame rate: %s",
    [T_ON] = "sì",
    [T_SET_VSYNC] = "VSync: %s",
    [T_SET_DISCORD] = "Stato Discord: %s",
    [T_GAME_MENU_TEXT] = "Impostazioni e patch di ReSettlered IV, qui nel gioco.",
    [T_GAME_SETTINGS_TEXT] = "Queste impostazioni si applicano subito.",
    [T_LOG_NORMAL] = "normale",
    [T_LOG_DETAILED] = "dettagliato",
    [T_LOG_EVERYTHING] = "tutto",
    [T_PATCHES_TEXT] = "Piccole modifiche al gioco, ognuna disattivabile. Se disattivata, "
        "il gioco si comporta come l'originale. Si applicano dal prossimo avvio del gioco.",
    [T_PATCHES_TEXT_GAME] = "Piccole modifiche al gioco, ognuna disattivabile. Se disattivata, "
        "il gioco si comporta come l'originale. Una modifica si applica subito, a meno che la "
        "pagina non richieda un riavvio.",
    [T_GROUP_COMFORT] = "Comodità",
    [T_RESTART_HINT] = "Ha effetto al prossimo avvio del gioco.",
    [T_RESTART_NOW] = "Riavvia ora",
    [T_PATCH_DRAG_SCROLL] = "Trascinamento con il tasto destro",
    [T_PATCH_DRAG_SCROLL_HINT] = "Anche con lo scorrimento ai bordi dello schermo attivo. "
        "L'originale disattiva allora il trascinamento a schermo intero.",
    [T_PATCH_DRAG_BOARD] = "Afferra la mappa",
    [T_PATCH_DRAG_BOARD_HINT] = "Il tasto destro afferra la mappa come in ReSettlered II: "
        "la mappa segue il puntatore e il puntatore resta libero.",
    [T_PATCH_SKIP_INTRO] = "Salta l'intro",
    [T_PATCH_SKIP_INTRO_HINT] = "Nessun logo Ubisoft o Blue Byte e nessun filmato iniziale: "
        "il gioco parte dal menu principale.",
    [T_TOOLS_TEXT] = "La cartella del gioco, la traduzione e le cartelle di ReSettlered IV.",
    [T_CHANGE_FOLDER] = "Scegli un'altra cartella del gioco…",
    [T_UNPACK_INSTALLER] = "Estrai un installer GOG…",
    [T_RETRANSLATE] = "Traduci di nuovo",
    [T_OPEN_SAVES] = "Apri i salvataggi",
    [T_OPEN_DATA] = "Apri la cartella dati",
    [T_OPEN_LOG] = "Apri il log",
    [T_OPEN_LOG_SHORT] = "Apri il log",
    [T_LANGUAGE_TITLE] = "Lingua",
    [T_SET_GAME_LANGUAGE] = "Lingua del gioco: %s",
    [T_GAME_LANGUAGE_TITLE] = "Lingua del gioco",
    [T_AS_INSTALLED] = "Come installata: %s",
    [T_UPDATE_AVAILABLE] = "ReSettlered IV %s è disponibile.",
    [T_UPDATE_BUTTON] = "Aggiorna",
    [T_UPDATE_TITLE] = "Aggiornamento di ReSettlered IV",
    [T_UPDATE_TEXT] = "Download e installazione della versione %s. Al termine ReSettlered IV si riavvia.",
    [T_UPDATE_AMOUNT] = "%.1f di %.1f MB (%d %%)",
    [T_UPDATE_RATE] = ", %.1f MB/s, circa %s rimanenti",
    [T_UPDATE_FAILED] = "Aggiornamento non riuscito.",
    [T_SET_UPDATES] = "Aggiornamenti: %s",
    [T_UPD_STABLE] = "stabile",
    [T_UPD_NIGHTLY] = "nightly",
    [T_OFF] = "no",
    [T_CHECK_UPDATES] = "Controlla gli aggiornamenti",
    [T_UPDATE_NONE] = "ReSettlered IV è aggiornato.",
    [T_UPDATE_CHECK_FAILED] = "Impossibile raggiungere GitHub per controllare gli aggiornamenti. "
        "I dettagli sono nel log.",
    [T_UPDATE_SELF_BUILT] = "Questa copia è compilata dai sorgenti e non si aggiorna da sola. Usi "
        "git pull e make tcc per ottenere la nuova versione.",
    [T_DOWNGRADE_TITLE] = "Versione precedente",
    [T_DOWNGRADE_TEXT] = "Questa versione è più vecchia di quella eseguita l'ultima volta (compilata "
        "%s, questa %s). Non è un problema: salvataggi, impostazioni e gioco restano come sono. Le "
        "patch che questa versione non ha ancora qui mancano.",
    [T_PROJECTS] = "Altri progetti",
    [T_PROJECTS_TITLE] = "Progetti ReSettlered",
    [T_PROJECT_S2] = "The Settlers II Gold Edition, ricompilato in un programma nativo nello stesso "
        "modo di ReSettlered IV.",
    [T_PROJECT_OPEN] = "Apri su GitHub",
};

const Language language_it = {"it", "Italiano", '/', true, texts};
