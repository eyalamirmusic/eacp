#include "ShaderAuthoring.h"

namespace eacp::GPU
{
Float ShaderAuthoring::constant(float value)
{
    return builder.constant(value);
}

Half ShaderAuthoring::halfConstant(float value)
{
    return builder.halfConstant(value);
}

UInt ShaderAuthoring::unsignedInteger(unsigned value)
{
    return builder.unsignedInteger(value);
}

Var<Float> ShaderAuthoring::var(float initialValue)
{
    return builder.var(initialValue);
}

Var<Bool> ShaderAuthoring::var(bool initialValue)
{
    return builder.var(initialValue);
}

Var<Int> ShaderAuthoring::var(int initialValue)
{
    return builder.var(initialValue);
}

Var<UInt> ShaderAuthoring::var(unsigned initialValue)
{
    return builder.var(initialValue);
}

void ShaderAuthoring::breakLoop()
{
    builder.breakLoop();
}

void ShaderAuthoring::continueLoop()
{
    builder.continueLoop();
}

void ShaderAuthoring::breakLoopIf(const Bool& condition)
{
    builder.breakLoopIf(condition);
}

void ShaderAuthoring::returnEarly()
{
    builder.returnEarly();
}
} // namespace eacp::GPU
