// RecompLauncher for PS5 - The install pipeline from a PC terminal.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The same code the PS5 app runs, with the console's folders swapped for
// local ones, so the network, checksum, unpacking and handoff are tried on a
// PC before a console is involved:
//
//   rl_cli catalog <data root>                    reads the list, prints what the PS5 gets
//   rl_cli install <id> <data root> <games root>  installs one recomp, prints its runner profile
//   rl_cli scan <data root> <games root>          lists what is installed there

#include "rl/catalog.hpp"
#include "rl/files.hpp"
#include "rl/http.hpp"
#include "rl/install.hpp"
#include "rl/play.hpp"
#include "rl/wine.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

namespace
{

bool load_catalog(const rl::Places &places, rl::Catalog *catalog)
{
    const std::string path = rl::files::join(places.cache_folder(), "pc-catalog.json");
    std::string text;
    std::string error;
    if (!rl::files::read_file(path, &text))
    {
        std::printf("downloading %s\n", places.catalog_url().c_str());
        if (!rl::http::get(places.catalog_url(), &text, &error))
        {
            std::printf("catalog: %s\n", error.c_str());
            return false;
        }
        rl::files::make_dirs(places.cache_folder());
        rl::files::write_atomic(path, text);
    }
    if (!rl::parse_catalog(text, catalog, &error))
    {
        std::printf("catalog: %s\n", error.c_str());
        return false;
    }
    return true;
}

const char *stage_name(rl::Progress::Stage stage)
{
    switch (stage)
    {
    case rl::Progress::Stage::release:
        return "release";
    case rl::Progress::Stage::download:
        return "download";
    case rl::Progress::Stage::verify:
        return "verify";
    case rl::Progress::Stage::unpack:
        return "unpack";
    case rl::Progress::Stage::finish:
        return "finish";
    }
    return "?";
}

} // namespace

int main(int argc, char **argv)
{
    if (argc < 3)
    {
        std::printf("usage: rl_cli catalog|install|scan ...\n");
        return 2;
    }
    rl::http::init();
    const std::string command = argv[1];
    rl::Places places;
    places.data_root = command == "install" && argc >= 5 ? argv[3] : argv[2];
    if (command == "catalog")
    {
        rl::Catalog catalog;
        if (!load_catalog(places, &catalog))
            return 1;
        std::printf("listed %zu, playable on PS5 %zu, origins %zu, updated %s\n", catalog.listed,
                    catalog.games.size(), catalog.origins.size(), catalog.updated.c_str());
        for (std::size_t i = 0; i < catalog.games.size() && i < 15; ++i)
        {
            const rl::Game &game = catalog.games[i];
            std::printf("  %-28s %-34s %s | start=%s files=%s\n", game.id.c_str(), game.name.c_str(),
                        game.asset_pattern.c_str(), game.start.c_str(), game.files_how.c_str());
        }
        return 0;
    }
    if (command == "install" && argc >= 5)
    {
        places.games_root = argv[4];
        rl::Catalog catalog;
        if (!load_catalog(places, &catalog))
            return 1;
        const rl::Game *game = catalog.find(argv[2]);
        if (game == nullptr)
        {
            std::printf("%s is not in the PS5 list\n", argv[2]);
            return 1;
        }
        std::atomic<bool> cancel{false};
        int last_percent = -1;
        rl::Progress::Stage last_stage = rl::Progress::Stage::finish;
        const auto report = [&](const rl::Progress &progress)
        {
            const int percent = progress.total > 0 ? static_cast<int>(progress.done * 100 / progress.total) : -1;
            if (percent / 10 == last_percent / 10 && progress.stage == last_stage)
                return;
            last_percent = percent;
            last_stage = progress.stage;
            std::printf("  %-8s %3d%%\n", stage_name(progress.stage), percent);
            std::fflush(stdout);
        };
        rl::Installed installed;
        std::string error;
        if (!rl::install(*game, places, report, cancel, &installed, &error))
        {
            std::printf("failed: %s\n", error.c_str());
            return 1;
        }
        std::printf("installed %s %s (%s) into %s, program %s\n", installed.id.c_str(), installed.version.c_str(),
                    installed.file.c_str(), installed.folder.c_str(), installed.program.c_str());
        for (const rl::PlayStep step : {rl::PlayStep::prepare, rl::PlayStep::play})
        {
            rl::PlayPlan plan;
            if (!rl::make_plan(installed, *game, step, &plan, &error))
            {
                std::printf("plan: %s\n", error.c_str());
                continue;
            }
            std::fputs(rl::wine::profile_text(plan.profile, &error).c_str(), stdout);
            for (const auto &variable : plan.environment)
                std::printf("; registry %s=%s\n", variable.first.c_str(), variable.second.c_str());
        }
        return 0;
    }
    if (command == "scan" && argc >= 4)
    {
        places.games_root = argv[3];
        for (const rl::Installed &installed : rl::scan(places))
            std::printf("%s %s %s program=%s\n", installed.id.c_str(), installed.version.c_str(),
                        installed.folder.c_str(), installed.program.c_str());
        return 0;
    }
    std::printf("unknown command\n");
    return 2;
}
