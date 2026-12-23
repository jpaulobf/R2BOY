#pragma once

#include "ProfileStore.h"
#include <optional>

namespace R2BOY::Window
{
    enum class ProfileAction
    {
        None,
        Save,
        Restore,
        ToggleAuto,
        Delete,
        Defaults
    };

    struct ProfileCommand
    {
        ProfileAction action = ProfileAction::None;
        ProfileScope scope = ProfileScope::Emulator;
    };

    struct ProfileMenu
    {
        std::optional<ProfileStore> store;
        ProfileCommand pending;
        void draw();
        void drawAutoLoad(bool gameLoaded);
    };
}