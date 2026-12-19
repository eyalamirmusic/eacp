#pragma once

#include "ShaderStruct.h"

#include <cassert>
#include <string>
#include <tuple>
#include <type_traits>

namespace eacp::GPU
{
template <typename T>
concept ShaderFunctionValue =
    ShaderStructLike<T> || requires { ValueTypeOf<T>::value; };

template <typename Signature>
struct ShaderFunction;

namespace detail
{
template <typename T>
int functionValueNode(ShaderGraph& graph, const T& value)
{
    if constexpr (ShaderStructLike<T>)
    {
        return structValueNode(graph, declareStruct<T>(graph), value);
    }
    else
    {
        assert(value.graph == &graph && value.node >= 0
               && "eacp: a function's argument or result is a value of the "
                  "shader declaring it");
        return value.node;
    }
}

template <typename T>
T makeFunctionParameter(ShaderGraph& graph)
{
    if constexpr (ShaderStructLike<T>)
    {
        auto structId = declareStruct<T>(graph);
        auto slot = graph.addParameter(ValueType::Struct, structId);
        auto makeLeaf = [&](int field)
        { return graph.addVarMemberRead(slot, field); };
        return makeStructValue<T>(graph, makeLeaf);
    }
    else
    {
        auto value = T {};
        value.graph = &graph;
        value.node = graph.addVarRead(graph.addParameter(ValueTypeOf<T>::value));
        return value;
    }
}

template <typename T>
T makeFunctionResult(ShaderGraph& graph, const ShaderGraph::FunctionResult& result)
{
    if constexpr (ShaderStructLike<T>)
    {
        auto makeLeaf = [&](int field)
        { return graph.addVarMemberRead(result.variable, field); };
        return makeStructValue<T>(graph, makeLeaf);
    }
    else
    {
        auto value = T {};
        value.graph = &graph;
        value.node = result.node;
        return value;
    }
}

template <typename Signature>
struct FunctionDefinition;

template <typename Result, typename... Args>
struct FunctionDefinition<Result(Args...)>
{
    static constexpr bool returnsValue = !std::is_void_v<Result>;

    static_assert((ShaderFunctionValue<Args> && ...),
                  "eacp: a function's parameters are value handles or shader "
                  "structs");

    static ValueType returnType()
    {
        if constexpr (!returnsValue)
            return ValueType::Bool;
        else if constexpr (ShaderStructLike<Result>)
            return ValueType::Struct;
        else
            return ValueTypeOf<Result>::value;
    }

    static int returnStruct(ShaderGraph& graph)
    {
        if constexpr (returnsValue && ShaderStructLike<Result>)
            return declareStruct<Result>(graph);
        else
            return -1;
    }

    template <typename Body>
    static ShaderFunction<Result(Args...)>
        define(ShaderGraph& graph, const std::string& name, Body& body)
    {
        auto structId = returnStruct(graph);
        auto id = graph.beginFunction(name, returnType(), structId, returnsValue);
        auto parameters =
            std::tuple<Args...> {makeFunctionParameter<Args>(graph)...};

        if constexpr (returnsValue)
        {
            static_assert(ShaderFunctionValue<Result>,
                          "eacp: a function returns a value handle, a shader "
                          "struct or void");

            const Result result = std::apply(body, parameters);
            graph.endFunction(functionValueNode(graph, result));
        }
        else
        {
            std::apply(body, parameters);
            graph.endFunction(-1);
        }

        return {&graph, id};
    }
};
} // namespace detail

template <typename Result, typename... Args>
struct ShaderFunction<Result(Args...)>
{
    Result operator()(const Args&... arguments) const
    {
        auto nodes = Vector<int> {};
        (nodes.add(detail::functionValueNode(*graph, arguments)), ...);

        auto result = graph->addFunctionCall(id, nodes);

        if constexpr (!std::is_void_v<Result>)
            return detail::makeFunctionResult<Result>(*graph, result);
    }

    ShaderGraph* graph = nullptr;
    int id = -1;
};
} // namespace eacp::GPU
