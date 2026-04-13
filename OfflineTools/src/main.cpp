#include "CommandLine.h"
#include "AssetImporter.h"
#include "AssetExporter.h"
#include "OzzConverter.h"
#include "ModelPack.h"

#include <iostream>
#include <filesystem>

namespace fs = std::filesystem;

int main(int argc, char* argv[]) {
    auto options = spt3d::tools::CommandLine::parse(argc, argv);
    
    if (options.showHelp) {
        spt3d::tools::CommandLine::printHelp();
        return 0;
    }
    
    if (options.listFormats) {
        spt3d::tools::CommandLine::printFormats();
        return 0;
    }
    
    if (options.inputPath.empty()) {
        std::cerr << "Error: No input file specified.\n";
        std::cerr << "Use --help for usage information.\n";
        return 1;
    }
    
    if (!fs::exists(options.inputPath)) {
        std::cerr << "Error: Input file not found: " << options.inputPath << "\n";
        return 1;
    }
    
    fs::path inputPath(options.inputPath);
    std::string ext = inputPath.extension().string();
    
    if (!spt3d::tools::AssetImporter::isSupportedFormat(ext)) {
        std::cerr << "Error: Unsupported format: " << ext << "\n";
        std::cerr << "Use --formats to see supported formats.\n";
        return 1;
    }
    
    if (options.outputDir.empty()) {
        options.outputDir = inputPath.parent_path().string();
    }
    
    if (options.outputName.empty()) {
        options.outputName = inputPath.stem().string();
    }
    
    std::cout << "SPT3D Offline Tool\n";
    std::cout << "==================\n";
    std::cout << "Input:  " << options.inputPath << "\n";
    std::cout << "Output: " << options.outputDir << "\n";
    std::cout << "Name:   " << options.outputName << "\n";
    std::cout << "\n";
    
    spt3d::tools::AssetImporter importer;
    importer.setScaleFactor(options.scaleFactor);
    importer.setFlipUVs(options.flipUVs);
    importer.setCalculateTangents(options.calculateTangents);
    
    if (options.verbose) {
        importer.setProgressCallback([](float progress, const char* stage) {
            std::cout << "[" << static_cast<int>(progress * 100) << "%] " << stage << "\n";
        });
    }
    
    spt3d::tools::ImportedScene scene;
    if (!importer.import(options.inputPath, scene)) {
        std::cerr << "Error: " << importer.lastError() << "\n";
        return 1;
    }
    
    std::cout << "\nImported:\n";
    std::cout << "  Meshes:     " << scene.meshes.size() << "\n";
    std::cout << "  Materials:  " << scene.materials.size() << "\n";
    std::cout << "  Skeletons:  " << scene.skeletons.size() << "\n";
    std::cout << "  Animations: " << scene.animations.size() << "\n";
    std::cout << "  Memory:     " << (scene.totalMemory() / 1024) << " KB\n";
    std::cout << "\n";
    
    spt3d::tools::AssetExporter exporter;
    exporter.setVerbose(options.verbose);
    
    if (!options.exportMeshes) {
        scene.meshes.clear();
    }
    if (!options.exportSkeletons) {
        scene.skeletons.clear();
    }
    if (!options.exportAnimations) {
        scene.animations.clear();
    }
    
    if (!exporter.exportScene(scene, options.outputDir, options.outputName)) {
        std::cerr << "Error: " << exporter.lastError() << "\n";
        return 1;
    }

    if (!exporter.exportManifest(scene, options.outputDir, options.outputName)) {
        std::cerr << "Warning: Manifest export failed: " << exporter.lastError() << "\n";
    }
    
    if (!scene.skeletons.empty()) {
        std::cout << "\nConverting to OZZ format...\n";
        
        spt3d::tools::OzzConverter ozzConverter;
        
        std::string skelPath = options.outputDir + "/" + options.outputName + ".ozz.bin";
        if (ozzConverter.convertSkeleton(scene.skeletons[0], skelPath)) {
            std::cout << "  Skeleton: " << skelPath << "\n";
        } else {
            std::cerr << "  Warning: " << ozzConverter.lastError() << "\n";
        }
        
        if (!scene.animations.empty() && !scene.skeletons.empty()) {
            for (size_t i = 0; i < scene.animations.size(); ++i) {
                std::string animPath = options.outputDir + "/" + options.outputName + 
                    "_anim" + std::to_string(i) + ".ozz.bin";
                
                if (ozzConverter.convertAnimation(scene.animations[i], scene.skeletons[0], animPath)) {
                    std::cout << "  Animation: " << animPath << "\n";
                } else {
                    std::cerr << "  Warning: " << ozzConverter.lastError() << "\n";
                }
            }
        }
    }
    
    std::cout << "\nCreating model package...\n";
    
    spt3d::tools::ModelPackWriter packWriter;
    packWriter.setVerbose(options.verbose);
    
    std::string packPath = options.outputDir + "/" + options.outputName + ".s3d.bin";
    if (!packWriter.write(scene, packPath)) {
        std::cerr << "  Warning: " << packWriter.lastError() << "\n";
    }
    
    std::cout << "\nConversion complete!\n";
    return 0;
}
