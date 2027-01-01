#include "globals.h"
#include "music.h"
#include "package.h"
#include "theme.h"
#include "themeSelector.h"
#include "utils/config.h"
#include "utils/logger.h"
#include "utils/sdlog.h"
#include <algorithm>
#include <content_redirection/redirection.h>
#include <coreinit/title.h>
#include <wups.h>

WUPS_PLUGIN_NAME("PumpkinSpice");
WUPS_PLUGIN_DESCRIPTION("Loads Wii U Menu themes from the SD card");
WUPS_PLUGIN_VERSION(VERSION_FULL);
WUPS_PLUGIN_AUTHOR("Fil (based on SDCafiine by Maschell)");
WUPS_PLUGIN_LICENSE("GPL");

WUPS_USE_WUT_DEVOPTAB();
WUPS_USE_STORAGE("pumpkinspice"); // Unique id for the storage api

INITIALIZE_PLUGIN() {
    ContentRedirectionStatus error;
    if ((error = ContentRedirection_InitLibrary()) != CONTENT_REDIRECTION_RESULT_SUCCESS) {
        DEBUG_FUNCTION_LINE_ERR("Failed to init ContentRedirection. Error %s %d", ContentRedirection_GetStatusStr(error), error);
        OSFatal("PumpkinSpice: Failed to init ContentRedirection.");
    }

    InitStorageAndConfig();
    gLayerHandles.clear();
    SDLOG_NEW_BOOT(); // plugins load once per boot
    SDLOG("=== PumpkinSpice %s loaded", VERSION_FULL);
}

ON_APPLICATION_START() {
    initLogging();
    if (!IsWiiUMenu(OSGetTitleID())) {
        return;
    }
    SDLOG("=== Wii U Menu start %016llX, PumpkinSpice %s, enabled %d", OSGetTitleID(), VERSION_FULL, gPumpkinSpiceEnabled);
    // taken at every Menu start, so a restart while PumpkinSpice is off doesn't count for a later one
    const bool restartedByPlugin = TakeRestartedByPlugin();
    if (!gPumpkinSpiceEnabled) {
        DEBUG_FUNCTION_LINE("PumpkinSpice is disabled");
        SwitchOnStyleMiiU(); // if PumpkinSpice switched it off, it loads again from the next boot
    } else if (SwitchOffStyleMiiU()) {
        // renamed now, but loaded since boot: the two would clash this boot, the theme applies from the next one
        SDLOG("StyleMiiU was loaded this boot: theme not applied until the next boot");
    } else {
        // the selector is shown at the first Wii U Menu start of a boot; later starts (back from a game) apply the
        // theme chosen there, or the one chosen in the config menu since. With shuffle on, every start gets a
        // random theme (the first one through the selector, like an autostart theme). "Theme selector at every Menu
        // start" shows it at the later starts too, but not when shuffle picks the theme or when the config menu
        // restarted the Menu (the setting that changed just chose the theme). Shuffle music and the Music list work
        // either way.
        static bool sSelected     = false;
        static bool sWithoutTheme = false;     // B in the selector
        static std::string sActiveAtSelection; // the config menu's theme then
        static bool sShuffleAtSelection = false;
        if (!sSelected) {
            RecoverInterruptedPackages(THEMES_PATH);
        }
        const auto themes = ListThemes();
        std::string theme;
        const bool selectAgain = sSelected && gSelectorEveryStart && !gShuffleThemes && !restartedByPlugin;
        if (!sSelected || selectAgain) {
            SDLOG("theme selector: %s", sSelected ? "every Menu start" : "first Menu start of this boot");
            sSelected           = true;
            theme               = SelectTheme(themes);
            sWithoutTheme       = theme.empty();
            sActiveAtSelection  = gActiveTheme;
            sShuffleAtSelection = gShuffleThemes;
        } else if (!themes.empty() && !(sWithoutTheme && gActiveTheme == sActiveAtSelection && gShuffleThemes == sShuffleAtSelection)) {
            if (gShuffleThemes) {
                theme = ShuffleTheme(themes);
            } else {
                theme = std::find(themes.begin(), themes.end(), gActiveTheme) != themes.end() ? gActiveTheme : themes.front();
            }
        }
        if (theme.empty()) {
            SDLOG("%s", themes.empty() ? "no themes" : "no theme this time");
        } else {
            if (gShuffleThemes) {
                RememberShuffledTheme(theme);
            }
            // the theme's package and BPS patches first, so the music prep sees its finished sound archive, then the
            // music prep: it reads the console's own sound files, before any layer is in place. It runs at every Menu
            // start (owner, 2026-11-15), so new songs are ready for the Music list without Shuffle music; with nothing
            // new it only checks the files' sizes and times. A song from the Music list uses it, and Shuffle music wins
            // over that. With Music priority on "Theme" a theme with its own song keeps it.
            if (PrepareTheme(theme)) {
                const bool selectedMusic = !gShuffleMusic && !gSelectedMusic.empty();
                PrepareMusic(themes);
                ApplyTheme(theme);
                if (gShuffleMusic) {
                    ApplyShuffledMusic(theme, themes);
                } else if (selectedMusic) {
                    if (gThemeMusicFirst && ThemeHasOwnSong(theme)) {
                        SDLOG("music: \"%s\" keeps its own song (Music priority: Theme)", theme.c_str());
                    } else {
                        ApplySelectedMusic(theme, gSelectedMusic);
                    }
                }
            }
        }
    }
    SDLOG("ON_APPLICATION_START done");
}

ON_APPLICATION_ENDS() {
    if (IsWiiUMenu(OSGetTitleID())) {
        SDLOG("=== Wii U Menu ends");
        if (gShuffleMusic) {
            SaveMusicHistory(); // stored at the start, written now so it didn't hold the start up
        }
    }
    RemoveTheme();
    deinitLogging();
}
