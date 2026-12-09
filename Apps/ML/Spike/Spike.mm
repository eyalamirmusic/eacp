#import <CoreML/CoreML.h>
#import <CoreVideo/CoreVideo.h>
#include <Accelerate/Accelerate.h>

#include <eacp/Core/App/Args.h>
#include <eacp/Core/Apple/CFRef.h>
#include <eacp/Core/ObjC/Strings.h>
#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Time.h>
#include <eacp/ML/Graph/Graph.h>
#include <eacp/ML/MIL/Blob.h>
#include <eacp/ML/MIL/Half.h>
#include <eacp/ML/Model/ComputePlan.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

// Phase 0 runtime spike: write a [1500, 384] x [384, 384] linear (or matmul) +
// softmax package through ML::Graph, compile it at run time, load it per compute
// unit setting, read the compute plan, predict from plain and IOSurface-backed
// fp16 arrays, and compare against an fp32 reference. Given a package path it
// measures that package instead. MLSpike --help lists the options.
namespace
{
using namespace eacp;
using Half = _Float16;

constexpr auto columns = 384;

struct Options
{
    std::string package;
    std::string weights;
    std::string op = "linear";
    Vector<std::string> variants {"blob", "inline", "enum"};
    Vector<int> rows;
    int runs = 20;
    bool planOnly = false;
    bool keepCompiled = false;
};

struct Setting
{
    const char* name;
    MLComputeUnits units;
};

const Setting settings[] = {
    {"CPUAndNeuralEngine", MLComputeUnitsCPUAndNeuralEngine},
    {"All", MLComputeUnitsAll},
    {"CPUAndGPU", MLComputeUnitsCPUAndGPU},
    {"CPUOnly", MLComputeUnitsCPUOnly},
};

struct Stats
{
    double median = 0.0;
    double min = 0.0;
};

struct Errors
{
    double maxAbs = 0.0;
    double maxRel = 0.0;
};

[[noreturn]] void fail(const std::string& what, const std::string& reason)
{
    Console::printError(Strings::format("{} failed: {}", what, reason));
    std::exit(1);
}

[[noreturn]] void fail(const char* what, NSError* error)
{
    fail(what, error ? Strings::toStdString(error) : "(no error)");
}

NSURL* toURL(const FilePath& path)
{
    return [NSURL fileURLWithPath:Strings::toNSString(path.str())];
}

FilePath toPath(NSURL* url)
{
    return Strings::toStdString(url.path);
}

std::optional<int> parseOptions(int argc, const char* argv[], Options& options)
{
    auto cli = Args::Parser {
        "MLSpike",
        "Writes linear (or matmul) + softmax packages, compiles and loads them "
        "per compute unit setting, reads the compute plan and times "
        "predictions against an fp32 reference."};
    cli.positional(options.package,
                   "package",
                   "an .mlpackage or .mlmodelc to measure instead");
    cli.option("--op", options.op, "the generated layer")
        .choices({"linear", "matmul"});
    cli.option("--variant", options.variants, "how the weights are stored")
        .choices({"blob", "inline", "enum"})
        .unique();
    cli.option("--rows", options.rows, "an input row count to predict")
        .atLeast(1)
        .defaultText("the variant's or the model's own");
    cli.option("--runs", options.runs, "predictions timed per row count")
        .atLeast(1);
    cli.option("--weights", options.weights, "the package's fp16 weights")
        .hint("<file>")
        .defaultText("the end of the package's weight.bin");
    cli.flag("--plan-only", options.planOnly, "read the plan, skip predicting");
    cli.flag("--keep-compiled",
             options.keepCompiled,
             "reuse the compiled model an earlier run kept");
    cli.epilogue("--op and --variant apply to the generated packages, "
                 "--weights to a given one.");

    return cli.exitCodeFor(cli.parse(argc, argv));
}

// A single-weight package keeps its fp16 tensor at the end of weight.bin.
std::vector<float> loadWeights(const Options& options)
{
    auto path = options.weights.empty() ? FilePath {options.package} / "Data"
                                              / "com.apple.CoreML" / "weights"
                                              / "weight.bin"
                                        : FilePath {options.weights};
    auto bytes = Files::readFile(path);
    auto count = columns * columns;
    auto byteCount = count * (int) sizeof(std::uint16_t);

    if ((int) bytes.size() < byteCount)
        fail("loading weights", path.str() + " is too small");

    auto halves = reinterpret_cast<const std::uint16_t*>(
        bytes.data() + bytes.size() - (size_t) byteCount);
    auto weights = std::vector<float>((size_t) count);

    for (auto index = 0; index < count; ++index)
        weights[(size_t) index] = ML::halfToFloat(halves[index]);

    return weights;
}

// Rounded through fp16, so the fp32 reference sees the weights the package
// stores.
std::vector<float> generateWeights()
{
    auto engine = std::mt19937 {1234u};
    auto normal = std::normal_distribution<float> {0.0f, 0.05f};
    auto values = std::vector<float>((size_t) (columns * columns));

    for (auto& value: values)
        value = ML::halfToFloat(ML::floatToHalf(normal(engine)));

    return values;
}

std::vector<float> transposed(const std::vector<float>& weights)
{
    auto result = std::vector<float>(weights.size());

    for (auto in = 0; in < columns; ++in)
        for (auto out = 0; out < columns; ++out)
            result[(size_t) (out * columns + in)] =
                weights[(size_t) (in * columns + out)];

    return result;
}

struct Variant
{
    std::string name;
    bool inlineConstants = false;
    Vector<ML::Shape> shapes;
    std::vector<int> rows;
};

Variant makeVariant(const std::string& name)
{
    if (name == "inline")
        return {name, true, {{1500, columns}}, {1500}};

    if (name == "enum")
        return {name,
                false,
                {{1500, columns}, {448, columns}, {512, columns}, {1024, columns}},
                {1500, 448}};

    return {name, false, {{1500, columns}}, {1500}};
}

ML::Graph buildGraph(const std::string& op,
                     const Variant& variant,
                     const std::vector<float>& weights)
{
    auto graph = ML::Graph {};
    auto x = graph.input("x", variant.shapes[0], variant.shapes, ML::DType::float16);
    auto square = ML::Shape {columns, columns};

    if (op == "matmul")
    {
        auto y = graph.halfConstant("mm_y", square, weights);
        graph.output(graph.softmax(graph.matmul(x, y), -1), "y");
        return graph;
    }

    auto weightOutIn = transposed(weights);
    auto weight = graph.halfConstant("mm_weight", square, weightOutIn);
    graph.output(graph.softmax(graph.linear(x, weight), -1), "y");
    return graph;
}

ML::MIL::RawBytes blobEntry(const ML::Bytes& blob,
                            const ML::MIL::TensorType& type,
                            std::uint64_t offset)
{
    auto count = std::int64_t {1};

    for (auto dimension: type.dimensions)
        count *= dimension;

    auto& bytes = blob.getVector();
    auto first = bytes.begin() + (std::ptrdiff_t) (offset + ML::Blob::metadataSize);
    auto raw = ML::MIL::RawBytes {};
    raw.values.getVector().assign(first,
                                  first + count * ML::MIL::sizeOf(type.dataType));
    return raw;
}

// ML::Graph keeps every tensor constant in the weight blob. The inline variant
// moves each into the program as raw little-endian elements instead, to
// measure what that costs against the blob.
void moveConstantsInline(ML::Package& package, ML::MIL::Specification specification)
{
    for (auto& operation: specification.program.main.block.operations)
    {
        for (auto& attribute: operation.attributes)
        {
            auto& value = attribute.value;

            if (auto* blob = std::get_if<ML::MIL::BlobFileValue>(&value.value))
            {
                auto raw = blobEntry(package.weights, value.type, blob->offset);
                value.value = ML::MIL::ImmediateValue {raw};
            }
        }
    }

    package.model = ML::MIL::serialize(specification);
    package.weights = {};
}

ML::Package buildPackage(const std::string& op,
                         const Variant& variant,
                         const std::vector<float>& weights)
{
    auto graph = buildGraph(op, variant, weights);

    if (!graph.isValid())
        fail("building the graph", graph.errors()[0]);

    auto package = graph.build();

    if (variant.inlineConstants)
        moveConstantsInline(package, graph.specification());

    return package;
}

void writePackageTimed(const FilePath& path,
                       const std::string& op,
                       const Variant& variant,
                       const std::vector<float>& weights,
                       int attempt)
{
    auto stopwatch = Time::Stopwatch {};

    if (!buildPackage(op, variant, weights).write(path))
        fail("writing the package", path.str());

    auto elapsed = stopwatch.elapsedMilliseconds();

    auto data = path / "Data" / "com.apple.CoreML";
    Console::print(Strings::format(
        "write #{}: {:.2f} ms (model.mlmodel {} bytes, weight.bin {} bytes)",
        attempt,
        elapsed,
        File {data / "model.mlmodel"}.size(),
        File {data / "weights" / "weight.bin"}.size()));
}

std::vector<float> randomInput(int rows, unsigned seed)
{
    auto engine = std::mt19937 {seed};
    auto normal = std::normal_distribution<float> {0.0f, 1.0f};
    auto values = std::vector<float>((size_t) (rows * columns));

    for (auto& value: values)
        value = (float) (Half) normal(engine);

    return values;
}

std::vector<float> reference(const std::vector<float>& x,
                             const std::vector<float>& weights,
                             int rows)
{
    auto y = std::vector<float>(x.size());
    cblas_sgemm(CblasRowMajor,
                CblasNoTrans,
                CblasNoTrans,
                rows,
                columns,
                columns,
                1.0f,
                x.data(),
                columns,
                weights.data(),
                columns,
                0.0f,
                y.data(),
                columns);

    for (auto r = 0; r < rows; ++r)
    {
        auto row = y.data() + r * columns;
        auto top = *std::max_element(row, row + columns);
        auto sum = 0.0;

        for (auto c = 0; c < columns; ++c)
        {
            row[c] = std::exp(row[c] - top);
            sum += row[c];
        }

        for (auto c = 0; c < columns; ++c)
            row[c] = (float) (row[c] / sum);
    }

    return y;
}

Errors compare(const std::vector<float>& actual, const std::vector<float>& expected)
{
    auto errors = Errors {};

    for (size_t i = 0; i < actual.size(); ++i)
    {
        auto diff = std::abs((double) actual[i] - expected[i]);
        errors.maxAbs = std::max(errors.maxAbs, diff);

        if (expected[i] >= 1e-4f)
            errors.maxRel = std::max(errors.maxRel, diff / expected[i]);
    }

    return errors;
}

MLModelConfiguration* makeConfiguration(MLComputeUnits units)
{
    auto configuration = [MLModelConfiguration new];
    configuration.computeUnits = units;
    return configuration;
}

MLMultiArray* plainArray(int rows)
{
    NSError* error = nil;
    auto array = [[MLMultiArray alloc] initWithShape:@[@(rows), @(columns)]
                                            dataType:MLMultiArrayDataTypeFloat16
                                               error:&error];
    if (!array)
        fail("MLMultiArray initWithShape", error);

    return array;
}

MLMultiArray* surfaceArray(int rows)
{
    NSDictionary* attributes = @{
        (id) kCVPixelBufferIOSurfacePropertiesKey: @{},
        (id) kCVPixelBufferMetalCompatibilityKey: @YES,
    };

    CVPixelBufferRef created = nullptr;
    auto status = CVPixelBufferCreate(kCFAllocatorDefault,
                                      columns,
                                      (size_t) rows,
                                      kCVPixelFormatType_OneComponent16Half,
                                      (__bridge CFDictionaryRef) attributes,
                                      &created);
    if (status != kCVReturnSuccess)
        fail("CVPixelBufferCreate", std::to_string(status));

    auto buffer = CFRef<CVPixelBufferRef> {created};
    return [[MLMultiArray alloc] initWithPixelBuffer:buffer
                                               shape:@[@(rows), @(columns)]];
}

void fill(MLMultiArray* array, const std::vector<float>& values)
{
    [array getMutableBytesWithHandler:^(
               void* bytes, NSInteger, NSArray<NSNumber*>* strides) {
        auto rowStride = strides[0].integerValue;
        auto rows = array.shape[0].intValue;
        auto out = static_cast<Half*>(bytes);

        for (auto r = 0; r < rows; ++r)
            for (auto c = 0; c < columns; ++c)
                out[r * rowStride + c] = (Half) values[(size_t) (r * columns + c)];
    }];
}

std::vector<float> read(MLMultiArray* array)
{
    auto rows = array.shape[0].intValue;
    auto rowStride = array.strides[0].integerValue;
    auto values = std::vector<float>((size_t) (rows * columns));
    auto out = values.data();

    [array getBytesWithHandler:^(const void* bytes, NSInteger) {
        auto in = static_cast<const Half*>(bytes);

        for (auto r = 0; r < rows; ++r)
            for (auto c = 0; c < columns; ++c)
                out[r * columns + c] = (float) in[r * rowStride + c];
    }];

    return values;
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
NSURL* compileTimed(NSURL* package, int attempt)
{
    NSError* error = nil;
    auto stopwatch = Time::Stopwatch {};
    auto compiled = [MLModel compileModelAtURL:package error:&error];
    auto elapsed = stopwatch.elapsedMilliseconds();

    if (!compiled)
        fail("compileModelAtURL", error);

    Console::print(Strings::format(
        "compile #{}: {:.1f} ms -> {}", attempt, elapsed, compiled.path.UTF8String));
    return compiled;
}
#pragma clang diagnostic pop

NSURL* compileToStablePath(NSURL* package,
                           const FilePath& directory,
                           bool keepCompiled)
{
    auto first = toPath(compileTimed(package, 1));
    Files::removeAll(toPath(compileTimed(package, 2)));
    Files::createDirectories(directory);

    auto name =
        Strings::toStdString(package.lastPathComponent.stringByDeletingPathExtension);
    auto stable = directory / (name + ".mlmodelc");

    if (keepCompiled && Files::exists(stable))
    {
        Files::removeAll(first);
        Console::print(
            Strings::format("reusing compiled model at {}", stable.str()));
        return toURL(stable);
    }

    Files::removeAll(stable);

    if (!Files::moveFile(first, stable))
        fail("move compiled model", first.str() + " -> " + stable.str());

    Console::print(Strings::format("compiled model at {}", stable.str()));
    return toURL(stable);
}

MLModel* loadTimed(NSURL* compiled, const Setting& setting, int attempt)
{
    NSError* error = nil;
    auto stopwatch = Time::Stopwatch {};
    auto model = [MLModel modelWithContentsOfURL:compiled
                                   configuration:makeConfiguration(setting.units)
                                           error:&error];
    auto elapsed = stopwatch.elapsedMilliseconds();

    if (!model)
        fail("modelWithContentsOfURL", error);

    Console::print(Strings::format("  load #{}: {:.1f} ms", attempt, elapsed));
    return model;
}

ML::ComputePlan::Device toDevice(id<MLComputeDeviceProtocol> device)
{
    auto object = (NSObject*) device;

    if ([object isKindOfClass:MLNeuralEngineComputeDevice.class])
        return ML::ComputePlan::Device::neuralEngine;

    if ([object isKindOfClass:MLGPUComputeDevice.class])
        return ML::ComputePlan::Device::gpu;

    if ([object isKindOfClass:MLCPUComputeDevice.class])
        return ML::ComputePlan::Device::cpu;

    return ML::ComputePlan::Device::unknown;
}

std::string deviceName(id<MLComputeDeviceProtocol> device)
{
    return ML::toString(toDevice(device));
}

std::string supportedNames(MLComputePlanDeviceUsage* usage)
{
    auto names = std::string {};

    for (id<MLComputeDeviceProtocol> device in usage.supportedComputeDevices)
    {
        if (!names.empty())
            names += ",";

        names += deviceName(device);
    }

    return names;
}

MLComputePlan* loadPlan(NSURL* compiled, MLComputeUnits units)
{
    __block MLComputePlan* plan = nil;
    __block NSError* planError = nil;
    auto done = dispatch_semaphore_create(0);

    [MLComputePlan loadContentsOfURL:compiled
                       configuration:makeConfiguration(units)
                   completionHandler:^(MLComputePlan* result, NSError* error) {
                       plan = result;
                       planError = error;
                       dispatch_semaphore_signal(done);
                   }];

    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);

    if (!plan)
        fail("MLComputePlan loadContentsOfURL", planError);

    return plan;
}

void printPlan(NSURL* compiled, const Setting& setting)
{
    auto stopwatch = Time::Stopwatch {};
    auto plan = loadPlan(compiled, setting.units);
    Console::print(
        Strings::format("  plan ({:.1f} ms):", stopwatch.elapsedMilliseconds()));

    auto function = plan.modelStructure.program.functions[@"main"];

    for (MLModelStructureProgramOperation* operation in function.block.operations)
    {
        auto usage = [plan computeDeviceUsageForMLProgramOperation:operation];
        auto cost = [plan estimatedCostOfMLProgramOperation:operation];
        auto output = operation.outputs.firstObject.name;

        Console::print(Strings::format(
            "    {:<8} {:<18} preferred {:<12} supported {:<22} cost {}",
            operation.operatorName.UTF8String,
            output ? output.UTF8String : "-",
            usage ? deviceName(usage.preferredComputeDevice) : "-",
            usage ? supportedNames(usage) : "-",
            cost ? Strings::format("{:.4f}", cost.weight) : "-"));
    }
}

Stats summarize(std::vector<double> times)
{
    EA::Vectors::sort(times);
    return {times[times.size() / 2], times.front()};
}

struct Prediction
{
    std::vector<float> values;
    Stats stats;
};

Prediction predict(MLModel* model,
                   MLMultiArray* input,
                   MLMultiArray* outputBacking,
                   int runs)
{
    auto inputName = model.modelDescription.inputDescriptionsByName.allKeys.firstObject;
    auto outputName =
        model.modelDescription.outputDescriptionsByName.allKeys.firstObject;

    NSError* error = nil;
    auto features = [[MLDictionaryFeatureProvider alloc]
        initWithDictionary:@{inputName: [MLFeatureValue featureValueWithMultiArray:input]}
                     error:&error];
    if (!features)
        fail("MLDictionaryFeatureProvider", error);

    auto options = [MLPredictionOptions new];
    auto result = (id<MLFeatureProvider>) nil;

    auto runOnce = [&]
    {
        if (outputBacking)
            options.outputBackings = @{outputName: outputBacking};

        NSError* predictError = nil;
        result = [model predictionFromFeatures:features
                                       options:options
                                         error:&predictError];
        if (!result)
            fail("predictionFromFeatures", predictError);
    };

    for (auto i = 0; i < 3; ++i)
        runOnce();

    auto times = std::vector<double> {};

    for (auto i = 0; i < runs; ++i)
    {
        auto stopwatch = Time::Stopwatch {};
        runOnce();
        times.push_back(stopwatch.elapsedMilliseconds());
    }

    auto output = [result featureValueForName:outputName].multiArrayValue;

    if (outputBacking && output != outputBacking)
        Console::print("    (output did not come back in the backing array)");

    return {read(output), summarize(times)};
}

void runShape(MLModel* model,
              const std::vector<float>& weights,
              int rows,
              int runs)
{
    auto x = randomInput(rows, 42u + (unsigned) rows);
    auto expected = reference(x, weights, rows);

    auto plain = plainArray(rows);
    fill(plain, x);
    auto surface = surfaceArray(rows);
    fill(surface, x);

    struct Form
    {
        const char* name;
        MLMultiArray* input;
        MLMultiArray* output;
    };

    const Form forms[] = {
        {"plain", plain, nil},
        {"surface-in", surface, nil},
        {"surface-in+out", surface, surfaceArray(rows)},
    };

    for (const auto& form: forms)
    {
        auto prediction = predict(model, form.input, form.output, runs);
        auto errors = compare(prediction.values, expected);

        Console::print(Strings::format(
            "    rows {:<5} {:<15} median {:7.3f} ms  min {:7.3f} ms  "
            "maxAbs {:.3g}  maxRel {:.3g}",
            rows,
            form.name,
            prediction.stats.median,
            prediction.stats.min,
            errors.maxAbs,
            errors.maxRel));
    }
}

std::vector<int> defaultRows(MLModel* model)
{
    auto input = model.modelDescription.inputDescriptionsByName.allValues.firstObject;
    return {input.multiArrayConstraint.shape[0].intValue};
}

void describeInput(MLModel* model)
{
    auto input = model.modelDescription.inputDescriptionsByName.allValues.firstObject;
    auto constraint = input.multiArrayConstraint;
    auto line =
        Strings::format("input {} shape {}",
                        input.name.UTF8String,
                        [constraint.shape componentsJoinedByString:@"x"].UTF8String);

    for (NSArray<NSNumber*>* shape in constraint.shapeConstraint.enumeratedShapes)
        line += Strings::concat(" | ",
                                [shape componentsJoinedByString:@"x"].UTF8String);

    Console::print(line);
}
void measure(NSURL* package,
             const FilePath& compiledDirectory,
             const std::vector<float>& weights,
             const std::vector<int>& variantRows,
             const Options& options)
{
    Console::print(Strings::format("package {}", package.path.UTF8String));
    auto isCompiled = [package.pathExtension isEqualToString:@"mlmodelc"];
    auto compiled =
        isCompiled ? package
                   : compileToStablePath(
                         package, compiledDirectory, options.keepCompiled);

    for (const auto& setting: settings)
    {
        Console::print("");
        Console::print(Strings::format("[{}]", setting.name));
        loadTimed(compiled, setting, 1);
        auto model = loadTimed(compiled, setting, 2);

        if (&setting == &settings[0])
            describeInput(model);

        printPlan(compiled, setting);

        if (options.planOnly)
            continue;

        auto rows = !options.rows.empty() ? options.rows.getVector()
                    : !variantRows.empty() ? variantRows
                                           : defaultRows(model);

        for (auto count: rows)
            runShape(model, weights, count, options.runs);
    }
}

void measureGenerated(const Options& options)
{
    auto weights = generateWeights();
    auto root = FilePath::appCacheDirectory() / "Spike";

    for (const auto& name: options.variants)
    {
        auto variant = makeVariant(name);
        auto path = root / (options.op + "_softmax_" + name + ".mlpackage");

        Console::print("");
        Console::print(Strings::format("==== {} {} ====", options.op, name));
        writePackageTimed(path, options.op, variant, weights, 1);
        writePackageTimed(path, options.op, variant, weights, 2);

        measure(toURL(path), root / "Compiled", weights, variant.rows, options);
    }
}
} // namespace

int main(int argc, const char* argv[])
{
    @autoreleasepool
    {
        auto options = Options {};

        if (auto code = parseOptions(argc, argv, options))
            return *code;

        if (options.package.empty())
        {
            measureGenerated(options);
            return 0;
        }

        measure(toURL(options.package),
                FilePath::tempDirectory() / "eacp-ml-spike",
                loadWeights(options),
                {},
                options);
    }

    return 0;
}
