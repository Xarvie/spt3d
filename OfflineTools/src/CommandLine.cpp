#include "CommandLine.h"
#include "AssetImporter.h"
#include <iostream>
#include <cstring>

namespace spt3d {
namespace tools {

CommandLineOptions CommandLine::parse(int argc, char* argv[]) {
    CommandLineOptions options;
    
    for (int i = 1; i < argc; ++i) {
        std::string_view arg = argv[i];
        
        if (arg == "-h" || arg == "--help") {
            options.showHelp = true;
            return options;
        }
        
        if (arg == "--formats" || arg == "-f") {
            options.listFormats = true;
            return options;
        }
        
        if (arg == "-v" || arg == "--verbose") {
            options.verbose = true;
            continue;
        }
        
        if (arg == "-i" || arg == "--input") {
            if (i + 1 < argc) {
                options.inputPath = argv[++i];
            } else {
                std::cerr << "Error: --input requires a path" << std::endl;
            }
            continue;
        }
        
        if (arg == "-o" || arg == "--output") {
            if (i + 1 < argc) {
                options.outputDir = argv[++i];
            } else {
                std::cerr << "Error: --output requires a path" << std::endl;
            }
            continue;
        }
        
        if (arg == "-n" || arg == "--name") {
            if (i + 1 < argc) {
                options.outputName = argv[++i];
            } else {
                std::cerr << "Error: --name requires a name" << std::endl;
            }
            continue;
        }
        
        if (arg == "--scale") {
            if (i + 1 < argc) {
                options.scaleFactor = std::stof(argv[++i]);
            } else {
                std::cerr << "Error: --scale requires a value" << std::endl;
            }
            continue;
        }
        
        if (arg == "--no-flip-uv") {
            options.flipUVs = false;
            continue;
        }
        
        if (arg == "--no-tangents") {
            options.calculateTangents = false;
            continue;
        }
        
        if (arg == "--meshes-only") {
            options.exportSkeletons = false;
            options.exportAnimations = false;
            continue;
        }
        
        if (arg == "--no-meshes") {
            options.exportMeshes = false;
            continue;
        }
        
        if (arg[0] != '-') {
            if (options.inputPath.empty()) {
                options.inputPath = argv[i];
            } else if (options.outputDir.empty()) {
                options.outputDir = argv[i];
            }
        }
    }
    
    return options;
}

void CommandLine::printHelp() {
    std::cout << R"(
SPT3D Offline Asset Tool
========================

Usage: spt3d-tool [options] <input> [output_dir]

Description:
  Convert 3D model files to SPT3D binary format.
  Supports GLTF, GLB, FBX, OBJ, DAE, and many other formats.

Arguments:
  <input>       Input model file (required)
  [output_dir]  Output directory (default: same as input)

Options:
  -h, --help          Show this help message
  -f, --formats       List supported input formats
  -v, --verbose       Enable verbose output
  
  -i, --input <path>  Input file path
  -o, --output <dir>  Output directory
  -n, --name <name>   Base name for output files (default: input filename)
  
  --scale <value>     Scale factor for geometry (default: 1.0)
  --no-flip-uv        Don't flip UV coordinates
  --no-tangents       Skip tangent space calculation
  
  --meshes-only       Export only meshes (skip skeletons and animations)
  --no-meshes         Skip mesh export

Output Files:
  *.bin  - Binary data files (mesh, skeleton, animation)
    *.mesh.bin  - Mesh data (vertices, indices, submeshes)
    *.skel.bin  - Skeleton data (bone hierarchy, bind poses)
    *.anim.bin  - Animation data (keyframes, channels)
    *.ozz.bin   - OZZ format skeleton/animation (optional)
    *.s3d.bin   - Model package (all resources combined)

Examples:
  spt3d-tool model.fbx ./output
  spt3d-tool -i model.glb -o ./assets -n character -v
  spt3d-tool character.fbx ./output --scale 0.01
  spt3d-tool scene.gltf ./output --meshes-only

)" << std::endl;
}

void CommandLine::printFormats() {
    std::cout << "Supported input formats:\n\n";
    
    auto formats = AssetImporter::getSupportedFormats();
    for (const auto& fmt : formats) {
        std::cout << "  ." << fmt << "\n";
    }
    
    std::cout << "\nNote: Support depends on Assimp build configuration.\n";
    std::cout << "Common formats: gltf, glb, fbx, obj, dae, 3ds, blend\n";
}

}
}
