#pragma once

#include "Backends.h"

namespace ComputeBackendsDemo
{
struct BackendAgreement
{
    BackendKind backend {};
    bool isAvailable = false;
    double maxDifference = 0.0;

    bool agrees() const;
};

struct Agreement
{
    // An unavailable backend is left out.
    bool allAgree() const;
    std::string describe() const;

    Vector<BackendAgreement> backends;
};

// Core ML computes in fp16, every other backend in fp32.
double agreementTolerance(BackendKind backend);

// The one block every backend is given, spanning -1.5 to 1.5.
Vector<float> makeInputBlock(int elements);

// Runs the block once on every backend, each made for it, against the
// interpreter's output. Sleeps until the slowest is done.
Agreement checkAgreement(KernelKind kernel,
                         CoreMLUnits units,
                         const BlockFormat& format,
                         const KernelParameters& parameters);
} // namespace ComputeBackendsDemo
