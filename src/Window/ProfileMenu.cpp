#include "ProfileMenu.h"
#include <imgui.h>
#include <iostream>

namespace R2BOY::Window
{
    void ProfileMenu::drawAutoLoad(bool gameLoaded)
    {
        const bool global = store && store->autoLoad(ProfileScope::Emulator);
        const bool game = store && store->autoLoad(ProfileScope::Game);
        try
        {
            if (ImGui::MenuItem("Auto-load Last Save-State (Global)", nullptr, global, store.has_value()))
                store->setAutoLoad(!global, ProfileScope::Emulator);
            if (ImGui::MenuItem("Auto-load Last Save-State (Current Game)", nullptr, game,
                                gameLoaded && store && store->hasGame() && !global))
                store->setAutoLoad(!game, ProfileScope::Game);
        }
        catch (const std::exception &error)
        {
            std::cerr << "Auto-load Last Save-State: " << error.what() << '\n';
        }
    }

    void ProfileMenu::draw()
    {
        if (!ImGui::BeginMenu("Profiles"))
            return;
        for (auto scope : {ProfileScope::Emulator, ProfileScope::Game})
        {
            const bool game = scope == ProfileScope::Game;
            if (!ImGui::BeginMenu(game ? "Game Profile" : "Emulator Profile"))
                continue;
            const bool available = store && (!game || store->hasGame());
            const bool exists = store && store->exists(scope);
            const bool automatic = store && store->automatic(scope);
            if (ImGui::MenuItem(game ? "Save Game Profile" : "Save Profile",
                                game ? "Ctrl+Shift+G" : "Ctrl+Shift+E", false, available))
                pending = {ProfileAction::Save, scope};
            if (ImGui::MenuItem(game ? "Restore Game Profile" : "Restore Profile", nullptr, false, exists))
                pending = {ProfileAction::Restore, scope};
            if (ImGui::MenuItem(game ? "Auto-Restore Game Profile" : "Auto-Restore Emulator Profile",
                                nullptr, automatic, store && (game || exists || automatic)))
                pending = {ProfileAction::ToggleAuto, scope};
            if (ImGui::MenuItem(game ? "Delete Game Profile" : "Delete Profile", nullptr, false, exists))
                pending = {ProfileAction::Delete, scope};
            if (!game)
            {
                ImGui::Separator();
                if (ImGui::MenuItem("Restore Factory Defaults"))
                    pending = {ProfileAction::Defaults, scope};
            }
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }
}