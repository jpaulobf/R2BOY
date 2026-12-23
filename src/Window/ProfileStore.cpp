#include "ProfileStore.h"
#include "Common/RomFile.h"
#include "System/AtomicFile.h"
#include <charconv>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace R2BOY::Window
{
    namespace
    {
        // Formato canônico: valida todos os campos antes de publicar o perfil.
        template <class Fields>
        void transfer(const std::filesystem::path &path, bool reading, Fields fields, int latestVersion = 1)
        {
            std::string source, body;
            if (reading)
            {
                if (!std::filesystem::is_regular_file(path) || std::filesystem::file_size(path) > 8192)
                    throw std::runtime_error("Invalid profile file");
                std::ifstream file(path, std::ios::binary);
                source.resize(8193);
                file.read(source.data(), source.size());
                if (file.bad() || !file.eof())
                    throw std::runtime_error("Cannot read profile");
                source.resize(file.gcount());
            }
            const auto field = [&](const std::string &key, auto &value, long long min = 0, long long max = 1)
            {
                body += key + "=";
                long long number = static_cast<long long>(value);
                if (reading)
                {
                    if (source.size() <= body.size())
                        throw std::runtime_error("Incomplete profile");
                    const auto end = source.data() + source.size();
                    const auto result = std::from_chars(source.data() + body.size(), end, number);
                    if (result.ec != std::errc{} || result.ptr == end || *result.ptr != '\n')
                        throw std::runtime_error("Invalid profile field: " + key);
                }
                if (number < min || number > max)
                    throw std::runtime_error("Out of range: " + key);
                value = static_cast<std::decay_t<decltype(value)>>(number);
                body += std::to_string(number) + "\n";
            };
            int version = latestVersion;
            field("version", version, 1, latestVersion);
            fields(field, version);
            body += "checksum=" + Common::RomFile::hash({body.begin(), body.end()}) + "\n";
            if (reading)
            {
                if (source != body)
                    throw std::runtime_error("Invalid profile checksum or format");
            }
            else
                System::writeAtomicFile(path, {body.begin(), body.end()});
        }

        void snapshot(const std::filesystem::path &path, Profile &p, bool reading)
        {
            transfer(path, reading, [&](auto field, int)
                     {
                auto &v = p.video;
                field("renderer", p.renderer, -1, renderBackends.size() - 1);
                field("renderWithGPU", p.gpu);
                field("vsync", p.vsyncEnabled);
                field("scale", v.scale, 1, 5);
                field("fullscreen", v.mode, 0, static_cast<int>(DisplayMode::Fullscreen));
                field("resolution", p.resolution, -1, FullscreenController::count() - 1);
                field("integerScaling", v.integerScaling);
                field("filter", v.filter, SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_PIXELART);
                field("scanlines", v.scanlines);
                field("scanlinesLevel", v.scanlinesLevel, 5, 25);
                if (v.scanlinesLevel % 5)
                    throw std::runtime_error("Invalid scanline level");
                field("palette", v.palettePreset, 0, PaletteCount - 1);
                field("shader", v.shader, 0, static_cast<int>(ShaderType::ScaleFX));
                field("tiles", p.renderTiles);
                field("sprites", p.renderSprites);
                field("window", p.renderWindow);
                field("masterSound", p.masterSound);
                field("channels", p.soundChannels, 0, 15);
                field("volume", p.soundVolume, 0, 100);
                for (unsigned i = 0; i < p.channelVolumes.size(); ++i)
                    field("volume" + std::to_string(i), p.channelVolumes[i], 0, 100);
                field("invertBAYB", p.invertBAYB);
                for (unsigned i = 0; i < p.keys.size(); ++i)
                {
                    field("key" + std::to_string(i), p.keys[i], 0, std::numeric_limits<SDL_Keycode>::max());
                    if (p.keys[i] && !System::assignableKey(p.keys[i]))
                        throw std::runtime_error("Invalid profile key");
                }
                field("fastForward", p.fastForwardEnabled);
                field("rewind", p.rewindEnabled);
                field("rewindLevel", p.rewindLevel, 0, 2);
                field("unlimitedSprites", p.unlimitedSpritesEnabled);
                field("overclock", p.cpuOverclockEnabled);
                field("overclockPercent", p.cpuOverclockPercent, 100, 200);
                field("serial", p.serialOutputEnabled); });
        }

        void preferences(const std::filesystem::path &path, bool reading, bool &emulator, bool &game, bool &autoLoad)
        {
            transfer(path, reading, [&](auto field, int version)
                     {
                field("autoRestoreEmulator", emulator);
                if (version >= 2)
                    field("autoRestoreGame", game);
                if (version >= 3)
                    field("autoLoadLastState", autoLoad); }, 3);
        }
    }

    ProfileStore::ProfileStore(const std::filesystem::path &directory)
        : snapshot_(directory / "emulator.ini"), preferences_(directory / "preferences.ini")
    {
        try
        {
            bool emulator = false, game = false, autoLoad = false;
            if (std::filesystem::exists(preferences_))
                preferences(preferences_, true, emulator, game, autoLoad);
            globalAutoLoad_ = autoLoad;
            automatic_ = emulator;
            automaticGame_ = game;
        }
        catch (const std::exception &error)
        {
            std::cerr << "Profile preferences: " << error.what() << '\n';
        }
    }

    void ProfileStore::selectGame(const std::string &identity)
    {
        game_.clear();
        gameAutoLoad_ = false;
        // Mesmo identificador hexadecimal produzido por Cartridge para os save states.
        if (identity.size() == 64 && identity.find_first_not_of("0123456789ABCDEF") == std::string::npos)
            game_ = snapshot_.parent_path() / "games" / (identity + ".ini");
        if (!hasGame())
            return;
        try
        {
            const auto file = gamePreferences();
            bool enabled = false;
            if (std::filesystem::exists(file))
                transfer(file, true, [&](auto field, int)
                         { field("autoLoadLastState", enabled); });
            gameAutoLoad_ = enabled;
        }
        catch (const std::exception &error)
        {
            std::cerr << "Auto-load Last Save-State: " << error.what() << '\n';
        }
    }

    const std::filesystem::path &ProfileStore::path(ProfileScope scope) const
    {
        if (scope == ProfileScope::Game && !hasGame())
            throw std::runtime_error("No game loaded");
        return scope == ProfileScope::Game ? game_ : snapshot_;
    }

    bool ProfileStore::exists(ProfileScope scope) const
    {
        if (scope == ProfileScope::Game && !hasGame())
            return false;
        std::error_code ec;
        return std::filesystem::is_regular_file(path(scope), ec);
    }

    bool ProfileStore::automatic(ProfileScope scope) const
    {
        return scope == ProfileScope::Game ? automaticGame_ : automatic_;
    }

    void ProfileStore::setAutomatic(bool enabled, ProfileScope scope)
    {
        bool emulator = scope == ProfileScope::Emulator ? enabled : automatic_;
        bool game = scope == ProfileScope::Game ? enabled : automaticGame_;
        preferences(preferences_, false, emulator, game, globalAutoLoad_);
        automatic_ = emulator;
        automaticGame_ = game;
    }

    std::filesystem::path ProfileStore::gamePreferences() const
    {
        return snapshot_.parent_path() / "autoload" / path(ProfileScope::Game).filename();
    }

    bool ProfileStore::autoLoad(ProfileScope scope) const
    {
        return scope == ProfileScope::Game ? gameAutoLoad_ : globalAutoLoad_;
    }

    void ProfileStore::setAutoLoad(bool enabled, ProfileScope scope)
    {
        if (scope == ProfileScope::Game)
        {
            transfer(gamePreferences(), false, [&](auto field, int)
                     { field("autoLoadLastState", enabled); });
            gameAutoLoad_ = enabled;
        }
        else
        {
            preferences(preferences_, false, automatic_, automaticGame_, enabled);
            globalAutoLoad_ = enabled;
        }
    }

    void ProfileStore::save(Profile profile, ProfileScope scope) const { snapshot(path(scope), profile, false); }

    Profile ProfileStore::restore(ProfileScope scope) const
    {
        Profile profile;
        snapshot(path(scope), profile, true);
        return profile;
    }

    void ProfileStore::erase(ProfileScope scope)
    {
        if (scope == ProfileScope::Emulator)
        {
            bool emulator = false, autoLoad = false;
            preferences(preferences_, false, emulator, automaticGame_, autoLoad);
            automatic_ = globalAutoLoad_ = false;
        }
        if (exists(scope))
            std::filesystem::remove(path(scope));
    }
}