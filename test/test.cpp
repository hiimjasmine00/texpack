#include <asp/fs/fs.hpp>
#include <fmt/format.h>
#include <iostream>
#include <texpack.hpp>

int main(int argc, char** argv) {
    try {
        if (argc < 2) {
            std::cout << "Usage: " << argv[0] << " <folder_path>" << std::endl;
            return 0;
        }

        fmt::memory_buffer folderString;
        for (int i = 1; i < argc; i++) {
            if (i > 1) fmt::format_to(std::back_inserter(folderString), " ");
            fmt::format_to(std::back_inserter(folderString), "{}", argv[i]);
        }
        asp::fs::Path folderPath(fmt::to_string(folderString));

        texpack::Packer packer(10000);

        auto iteratorRes = asp::fs::DirectoryIterator::create(folderPath);
        if (iteratorRes.isErr()) {
            std::cerr << "Failed to open directory: " << iteratorRes.unwrapErr() << std::endl;
            return 1;
        }

        for (auto entryRes : iteratorRes.unwrap()) {
            if (entryRes.isErr()) {
                std::cerr << "Failed to get directory entry: " << entryRes.unwrapErr() << std::endl;
                return 1;
            }

            auto& entry = entryRes.unwrap();
            if (!entry.isFile()) continue;

            auto filenameOpt = entry.path.filename();
            if (!filenameOpt.has_value()) continue;

            auto filename = filenameOpt.value();
            if (!filename.view().ends_with(".png")) continue;

            std::cout << "Adding frame: " << filename.view() << std::endl;

            auto frameResult = packer.frame(filename.string(), entry.path);
            if (frameResult.isErr()) {
                std::cerr << "Failed to add frame " << filename.view() << ": " << frameResult.unwrapErr() << std::endl;
                return 1;
            }
        }

        auto packResult = packer.pack();
        if (packResult.isErr()) {
            std::cerr << "Failed to pack frames: " << packResult.unwrapErr() << std::endl;
            return 1;
        }

        auto folderFile = folderPath.filename().value_or("");
        auto outputPath = folderPath.parent().value_or("").toPath().parent().value_or("") / "output";

        if (!outputPath.exists()) {
            if (auto res = asp::fs::createDir(outputPath); res.isErr()) {
                std::cerr << "Failed to create output directory: " << res.unwrapErr() << std::endl;
                return 1;
            }
        }

        auto folderPng = fmt::format("{}.png", folderFile);

        auto pngResult = packer.png(outputPath / folderPng);
        if (pngResult.isErr()) {
            std::cerr << "Failed to create PNG: " << pngResult.unwrapErr() << std::endl;
            return 1;
        }

        auto plistResult = packer.plist(outputPath / fmt::format("{}.plist", folderFile), folderPng, "    ");
        if (plistResult.isErr()) {
            std::cerr << "Failed to create Plist: " << plistResult.unwrapErr() << std::endl;
            return 1;
        }
    } catch (const std::exception& e) {
        std::cerr << "Exception: " << e.what() << std::endl;
        return 1;
    }

    return 0;
}
