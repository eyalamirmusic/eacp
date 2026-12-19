#pragma once

#include "MultiArray.h"
#include "ComputePlan.h"
#include "Options.h"

#include "../MIL/Package.h"

#include <eacp/Core/Threads/Async.h>
#include <eacp/Core/Utils/FilePath.h>

#include <ea_data_structures/Structures/MapVector.h>

namespace eacp::ML
{
// macOS 13 / iOS 16.
bool isSupported();

// version as MIL::Specification::specificationVersion gives it.
bool supportsSpecification(int version);

// macOS 14.4 / iOS 17.4.
bool hasComputePlan();

// False before macOS 14 / iOS 17 and in the simulator.
bool hasNeuralEngine();

// When false, Model::load refuses a model with enumerated shapes where
// isCpuOnly(units).
bool enumeratedShapesRunOnTheCpu();

bool isCpuOnly(ComputeUnits units);

FilePath defaultCacheDirectory();
FilePath defaultCacheDirectory(std::string_view company, std::string_view app);

// Keyed by the names given to Graph::input and Graph::output.
using Features = EA::MapVector<std::string, MultiArray>;
using Inputs = Features;
using Outputs = Features;

struct FeatureInfo
{
    std::string name;

    // The default member when enumeratedShapes is not empty.
    Shape shape;
    DType type = DType::float32;
    Vector<Shape> enumeratedShapes;
};

// Timings are taken on the model's queue, excluding the hop to the main thread.
struct Prediction : Result
{
    Outputs outputs;
    double queueWaitSeconds = 0.0;
    double predictSeconds = 0.0;
};

// Blocking forms run on the caller's thread and pump no loop; async forms are
// called from the main thread and resolve there. Destroyable on any thread,
// which abandons every Async it handed out.
class Model
{
public:
    Model();
    ~Model();

    Model(const Model&) = delete;
    Model& operator=(const Model&) = delete;

    Result load(const Package& package, const Options& options = {});

    // An .mlpackage or an .mlmodelc directory.
    Result load(const FilePath& modelDirectory, const Options& options = {});

    Threads::Async<Result> loadAsync(const Package& package,
                                     const Options& options = {});
    Threads::Async<Result> loadAsync(const FilePath& modelDirectory,
                                     const Options& options = {});

    bool isLoaded() const;

    // False for an .mlmodelc.
    bool wasCacheHit() const;
    FilePath compiledPath() const;
    ComputeUnits units() const;

    // Sorted by name.
    Vector<FeatureInfo> inputs() const;
    Vector<FeatureInfo> outputs() const;

    // Arrays in outputs are written in place; unbound outputs are added.
    Result predict(const Inputs& inputs, Outputs& outputs);

    Threads::Async<Prediction> predictAsync(const Inputs& inputs,
                                            const Outputs& outputs = {});

    // Blocks, possibly as long as a first load.
    ComputePlan computePlan() const;

private:
    struct Native;

    Pimpl<Native> impl;
};
} // namespace eacp::ML
