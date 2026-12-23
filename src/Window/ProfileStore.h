#pragma once

#include "DisplayMenu.h"
#include <filesystem>

namespace R2BOY::Window
{
    // Opções da sessão, sem callbacks nem estado transitório do hardware.
    struct SessionSettings
    {
        bool invertBAYB = false;
        bool vsyncEnabled = true;
        bool masterSound = true;
        std::uint8_t soundChannels = 0x0F;
        int soundVolume = 100;
        std::array<int, 4> channelVolumes{100, 100, 100, 100};
        bool fastForwardEnabled = true;
        bool cpuOverclockEnabled = false;
        int cpuOverclockPercent = 200;
        bool unlimitedSpritesEnabled = true;
        bool renderTiles = true, renderSprites = true, renderWindow = true;
        bool serialOutputEnabled = false;
        bool rewindEnabled = false;
        int rewindLevel = 1;
    };

    struct Profile : SessionSettings
    {
        VideoOptions video;
        System::KeyboardMapping keys = System::defaultKeyboardMapping();
        int resolution = -1;
        int renderer = -1;
        bool gpu = false;
    };

    enum class ProfileScope
    {
        Emulator,
        Game
    };

    class ProfileStore
    {
    public:
        explicit ProfileStore(const std::filesystem::path &directory);
        void selectGame(const std::string &identity);
        bool hasGame() const { return !game_.empty(); }
        bool exists(ProfileScope scope = ProfileScope::Emulator) const;
        bool automatic(ProfileScope scope = ProfileScope::Emulator) const;
        void setAutomatic(bool enabled, ProfileScope scope = ProfileScope::Emulator);
        bool autoLoad(ProfileScope scope) const;
        void setAutoLoad(bool enabled, ProfileScope scope);
        bool shouldAutoLoad() const { return hasGame() && (globalAutoLoad_ || gameAutoLoad_); }
        void save(Profile profile, ProfileScope scope = ProfileScope::Emulator) const;
        Profile restore(ProfileScope scope = ProfileScope::Emulator) const;
        void erase(ProfileScope scope = ProfileScope::Emulator);

    private:
        const std::filesystem::path &path(ProfileScope scope) const;
        std::filesystem::path snapshot_, preferences_, game_;
        bool automatic_ = false, automaticGame_ = false;
        bool globalAutoLoad_ = false, gameAutoLoad_ = false;
        std::filesystem::path gamePreferences() const;
    };
}