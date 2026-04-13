#pragma once

#include <string>
#include <vector>

namespace spt3d {
namespace tools {

struct CommandLineOptions {
    std::string inputPath;
    std::string outputDir;
    std::string outputName;
    
    bool verbose = false;
    bool showHelp = false;
    bool listFormats = false;
    
    float scaleFactor = 1.0f;
    bool flipUVs = true;
    bool calculateTangents = true;
    
    bool exportMeshes = true;
    bool exportSkeletons = true;
    bool exportAnimations = true;
};

class CommandLine {
public:
    static CommandLineOptions parse(int argc, char* argv[]);
    static void printHelp();
    static void printFormats();
};

}
}
