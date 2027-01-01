#pragma once
#include <array>

namespace tessera::ui::menu {
struct Texts {
    char const* title;
    char const* available;
    char const* selected;
    char const* emptyFolder;
    char const* skipped;
    char const* noneOn;
    char const* allOn;
    char const* openFolder;
    char const* cancel;
    char const* done;
    char const* note;
    char const* noDesc;
    char const* tabFolder;
    char const* tabGlobal;
    char const* globalOff;
    char const* globalOn;
    char const* globalNone;
    char const* globalRest;
    char const* globalNote;
    char const* badge;       // a global pack with Java files Tessera does not read there
    char const* badgeIn;     // ... that Tessera's folder has too
    char const* badgeJava;   // a plain Java pack in Tessera's folder
    char const* javaNote;    // shown while there is one
    char const* copyNote;
    char const* copy;
    char const* move;
    char const* copyTip;
    char const* moveTip;
    char const* moveWarn;    // under moveTip, before the names of packs with Bedrock content
    char const* helpTitle;
    char const* help;
    char const* loading;
    char const* loadingTip;
    char const* zoomTip;
    char const* badRow;      // under the name of a pack with errors; {}: how many
    char const* badLayoutRow; // ... whose pictures lie where Minecraft 1.12 had them
    char const* badLayout;
    char const* badTextures; // {}: how many, their names; the same for the two below
    char const* badModels;
    char const* badFiles;
    char const* badOld;      // {}: the Minecraft version it is for
    char const* badTitle;    // asked when such a pack is switched on
    char const* badBody;     // {}: the pack
    char const* badYes;
    char const* options;     // the gear of a pack with several forms (subpacks)
    char const* pick;
    char const* notSaved;    // after a press of done that could not be written down
};
Texts const& T();
std::array<char const*, 4> titles();
char const* statusText(bool failed);
void languagePicker();
int zoomIndex();
int zoomMaximum();
void chooseZoom(int zoom);
void resetZoom();
void zoomPicker();
float screenScale(float width, float height);
} // namespace tessera::ui::menu
