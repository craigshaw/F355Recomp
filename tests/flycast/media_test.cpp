// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/media/import.h"
#include "../../src/runtime/app/installation.h"
#include <cstdio>
#include <future>
#include <stdexcept>

int wmain(int argc, wchar_t** argv) {
    using namespace f355::media;
    if (argc != 4) return 2;
    std::wstring mode = argv[1];
    try {
        if (mode == L"files") {
            installFiles(argv[2], argv[3]);
            return 0;
        }
        if (mode == L"verify") {
            f355::app::checkedSeeds(argv[3]);
            return 0;
        }
        if (mode != L"check" && mode != L"install" && mode != L"cancel" && mode != L"identify") return 2;
        Progress progress;
        if (mode == L"cancel") {
            auto task = std::async(std::launch::async,[&] {
                importImage(argv[2],argv[3],Action::install,progress);
            });
            while (!progress.percent && task.wait_for(std::chrono::milliseconds(1)) != std::future_status::ready) {}
            progress.cancel = true;
            task.get();
        } else {
            auto action = mode == L"check" ? Action::check : mode == L"identify" ? Action::identify : Action::install;
            importImage(argv[2],argv[3],action,progress);
        }
        return progress.percent == 100 && progress.copied == (mode == L"install" ? 467 : 0) ? 0 : 3;
    } catch (const std::exception& e) {
        std::fprintf(stderr,"%s\n",e.what());
        return 1;
    }
}
