#pragma once

#include "ShaderBuilder.h"

#include <cstdint>
#include <initializer_list>
#include <string>
#include <type_traits>
#include <utility>

namespace eacp::GPU
{
// The authoring calls ComputeKernel and ShaderProgram share.
class ShaderAuthoring
{
public:
    ShaderAuthoring(const ShaderAuthoring&) = delete;
    ShaderAuthoring& operator=(const ShaderAuthoring&) = delete;

protected:
    ShaderAuthoring() = default;
    ~ShaderAuthoring() = default;

    Float constant(float value);
    Half halfConstant(float value);
    UInt unsignedInteger(unsigned value);

    // Its value is given at prepare() (OverrideValues.h).
    template <OverridableHandle T>
    T overrideConstant(const std::string& name)
    {
        return builder.overrideConstant<T>(name);
    }

    template <OverridableHandle T>
    T overrideConstant(const std::string& name,
                       typename detail::OverrideDefault<T>::type defaultValue)
    {
        return builder.overrideConstant<T>(name, defaultValue);
    }

    template <ShaderHandleLike T>
    Var<ShaderHandle<T>> var(const T& initialValue)
    {
        return builder.var(initialValue);
    }

    template <typename T>
        requires(isMatrix(ValueTypeOf<T>::value))
    Var<T> var(const T& initialValue)
    {
        return builder.var(initialValue);
    }

    template <ShaderStructLike T>
    Var<T> var(const T& initialValue)
    {
        return builder.var(initialValue);
    }

    Var<Float> var(float initialValue);
    Var<Bool> var(bool initialValue);
    Var<Int> var(int initialValue);

    Var<UInt> var(unsigned initialValue);

    template <ShaderStructLike T>
    T structZero()
    {
        return builder.structZero<T>();
    }

    // Per invocation, in the stage open when it is created.
    template <typename T, int Size>
    PrivateArray<T, Size> privateArray()
    {
        return builder.privateArray<T, Size>();
    }

    template <typename T, typename... Rest>
        requires(ShaderHandleLike<T> || ShaderMatrixLike<T>)
    PrivateArray<detail::StoredHandle<T>, 1 + (int) sizeof...(Rest)>
        privateArray(const T& first, const Rest&... rest)
    {
        return builder.privateArray(first, rest...);
    }

    template <typename Body>
    void ifThen(const Bool& condition, Body&& body)
    {
        builder.ifThen(condition, std::forward<Body>(body));
    }

    template <typename Then, typename Else>
    void ifThen(const Bool& condition, Then&& whenTrue, Else&& whenFalse)
    {
        builder.ifThen(
            condition, std::forward<Then>(whenTrue), std::forward<Else>(whenFalse));
    }

    template <typename Body>
    void loop(const Bool& condition, Body&& body)
    {
        builder.loop(condition, std::forward<Body>(body));
    }

    template <typename Body, typename Continuing>
    void loop(const Bool& condition, Body&& body, Continuing&& continuing)
    {
        builder.loop(condition,
                     std::forward<Body>(body),
                     std::forward<Continuing>(continuing));
    }

    template <typename Update, typename Body>
    void forLoop(const Bool& condition, Update&& update, Body&& body)
    {
        builder.forLoop(
            condition, std::forward<Update>(update), std::forward<Body>(body));
    }

    void breakLoop();
    void continueLoop();
    void breakLoopIf(const Bool& condition);

    template <typename Selector, typename... Bodies>
    void switchOn(const Selector& selector, const SwitchClause<Bodies>&... clauses)
    {
        builder.switchOn(selector, clauses...);
    }

    template <typename Selector, typename Body>
    void switchOn(const Selector& selector,
                  const Vector<SwitchClause<Body>>& clauses)
    {
        builder.switchOn(selector, clauses);
    }

    template <typename Body>
    static SwitchClause<std::decay_t<Body>> caseOf(std::int64_t value, Body&& body)
    {
        return GPU::caseOf(value, std::forward<Body>(body));
    }

    template <typename Body>
    static SwitchClause<std::decay_t<Body>>
        caseOf(std::initializer_list<std::int64_t> values, Body&& body)
    {
        return GPU::caseOf(values, std::forward<Body>(body));
    }

    template <typename Body>
    static SwitchClause<std::decay_t<Body>>
        caseOf(const Vector<std::int64_t>& values, Body&& body)
    {
        return GPU::caseOf(values, std::forward<Body>(body));
    }

    template <typename Body>
    static SwitchClause<std::decay_t<Body>> defaultCase(Body&& body)
    {
        return GPU::defaultCase(std::forward<Body>(body));
    }

    // Ends the invocation, or the enclosing function. In a kernel, every thread
    // must still reach any later barrier or group fold.
    void returnEarly();

    template <ShaderFunctionValue T>
    void returnEarly(const T& value)
    {
        builder.returnEarly(value);
    }

    // Emitted once; the handle is callable from either stage of a ShaderProgram.
    template <typename Signature, typename Body>
    ShaderFunction<Signature> function(const std::string& name, Body&& body)
    {
        return builder.function<Signature>(name, std::forward<Body>(body));
    }

private:
    friend class ComputeKernel;
    friend class ShaderProgram;

    ShaderBuilder builder;
};
} // namespace eacp::GPU
