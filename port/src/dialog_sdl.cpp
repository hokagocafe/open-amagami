// The dialog service and the folder picker on SDL3 (D-059, LX-14): SDL's message boxes and its folder dialog (the system's own:
// the portal or zenity on Linux, IFileDialog on Windows). Used by the SDL front end on every system.

#include <SDL3/SDL.h>

#include <atomic>
#include <string>

#include "dialog.hpp"
#include "ui_text.hpp"

namespace amg::dialog {

namespace {

class SdlService : public Service {
public:
    Reply show(const std::string& message, Buttons buttons, Icon icon, bool default_no) override {
        const std::string yes = ui::tr("Yes"), no = ui::tr("No"), cancel = ui::tr("Cancel"), ok = ui::tr("OK");
        SDL_MessageBoxButtonData data[3];
        int count = 0;
        auto add = [&](Reply r, const std::string& text, Uint32 flags) { data[count++] = {flags, int(r), text.c_str()}; };
        // SDL lays the buttons out in the order given; the safe one answers Esc, the default one Enter.
        if (buttons == Buttons::Ok) {
            add(Reply::Ok, ok, SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT);
        } else {
            const bool with_cancel = buttons == Buttons::YesNoCancel;
            add(Reply::Yes, yes, default_no ? 0 : SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT);
            add(Reply::No, no, (default_no ? SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT : 0) | (with_cancel ? 0 : SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT));
            if (with_cancel) add(Reply::Cancel, cancel, SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT);
        }
        const SDL_MessageBoxFlags kind = icon == Icon::Error ? SDL_MESSAGEBOX_ERROR : icon == Icon::Warning ? SDL_MESSAGEBOX_WARNING : SDL_MESSAGEBOX_INFORMATION;
        const SDL_MessageBoxData box{kind | SDL_MESSAGEBOX_BUTTONS_LEFT_TO_RIGHT, owner_, "Amagami", message.c_str(), count, data, nullptr};
        int pressed = -1;
        if (!SDL_ShowMessageBox(&box, &pressed) || pressed < 0)
            return buttons == Buttons::Ok ? Reply::Ok : buttons == Buttons::YesNo ? Reply::No : Reply::Cancel;
        return Reply(pressed);
    }
    void set_owner(void* window) override { owner_ = static_cast<SDL_Window*>(window); }

private:
    SDL_Window* owner_ = nullptr;
};

}  // namespace

std::unique_ptr<Service> make_sdl() { return std::make_unique<SdlService>(); }

std::string pick_folder_sdl(const std::string& title) {
    SDL_InitSubSystem(SDL_INIT_VIDEO);
    struct Result {
        std::atomic<bool> done{false};
        std::string path;
    } result;
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_TITLE_STRING, title.c_str());
    SDL_ShowFileDialogWithProperties(
        SDL_FILEDIALOG_OPENFOLDER,
        [](void* user, const char* const* list, int) {
            auto* r = static_cast<Result*>(user);
            if (list && list[0]) r->path = list[0];
            r->done = true;
        },
        &result, props);
    while (!result.done) {  // the dialog answers through the event loop
        SDL_PumpEvents();
        SDL_Delay(15);
    }
    SDL_DestroyProperties(props);
    return result.path;
}

}  // namespace amg::dialog
