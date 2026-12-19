#pragma once

#include "ShaderExpressionPrinter.h"
#include "ShaderGraphAnalysis.h"

#include <functional>
#include <string>

namespace eacp::GPU::ShaderEmission
{
class StageEmitter;

using ReturnPrinter =
    std::function<std::string(const StageEmitter&, const std::string& indent)>;

class StageEmitter
{
public:
    StageEmitter(const ShaderGraph& graphToUse,
                 Backend backend,
                 Vector<int> attributeVaryings = {});

    const ShaderGraph& getGraph() const { return printer.graph; }

    std::string defineLocalsFor(const Vector<int>& roots, std::string_view indent);
    std::string declareArrays(const Vector<int>& roots, std::string_view indent);
    std::string emitBlock(int block, std::string_view indentToUse);

    // For a variable declared outside every block this emits.
    void markInScope(int slot) { variablesInScope[slot] = 1; }

    bool isDeclaredAtModuleScope(int slot) const;
    // Empty on Metal.
    std::string declareModuleVariables() const;

    bool isWgsl() const;

    // `keyword` is WGSL's let or var; the C family ignores it.
    std::string printDeclaration(std::string_view keyword,
                                 const std::string& type,
                                 const std::string& name) const;

    Vector<int> locals; // node id -> local index, -1 = inline
    ExprPrinter printer;
    int localCount = 0;

    Vector<int> returnRoots;
    ReturnPrinter printReturn = [](const StageEmitter&, const std::string& indent)
    { return indent + "return;\n"; };

private:
    struct StatementScope
    {
        const std::string& indent;
        const Vector<int>& uses;
        Vector<int>& open;
    };

    using StatementEmitFunction = std::string (StageEmitter::*)(const Statement&,
                                                                StatementScope&);

    struct StatementEmitEntry
    {
        StatementKind kind;
        StatementEmitFunction emit;
    };

    struct SimdMatrixPatch
    {
        std::string memory;
        std::string offset;
        std::string stride;
    };

    struct AtomicCall
    {
        std::string element;
        std::string operand;
        std::string type;
        std::string name;
        std::string_view indent;
    };

    static StatementEmitFunction findStatementEmitter(StatementKind kind);

    std::string emitStatement(const Statement& statement,
                              const std::string& indent,
                              const Vector<int>& uses,
                              Vector<int>& open);
    std::string emitLoop(const Statement& statement,
                         const std::string& indent,
                         Vector<int>& open);
    std::string emitLoopWithContinuing(const Statement& statement,
                                       const std::string& indent);
    std::string printLoopBlock(int block, const std::string& indent);
    std::string emitVariableWrite(const Statement& statement, StatementScope& scope);
    std::string emitArrayWrite(const Statement& statement, StatementScope& scope);
    std::string emitIf(const Statement& statement, StatementScope& scope);
    std::string emitBreak(const Statement& statement, StatementScope& scope);
    std::string emitContinue(const Statement& statement, StatementScope& scope);
    std::string emitBreakIf(const Statement& statement, StatementScope& scope);
    std::string emitSwitch(const Statement& statement, StatementScope& scope);
    std::string printClause(const Statement& clause,
                            ValueType selector,
                            const std::string& indent);
    std::string printLoopJump(int code, const std::string& indent) const;
    std::string
        printJumpsOutOfSwitch(int flag, int jumps, const std::string& indent) const;
    std::string emitReturn(const Statement& statement, StatementScope& scope);
    std::string emitValueReturn(const Statement& statement, StatementScope& scope);
    std::string emitCall(const Statement& statement, StatementScope& scope);
    bool returnReadsOnlyVariablesInScope();
    bool readsOnlyVariablesInScope(int node);
    std::string emitDiscard(const Statement& statement, StatementScope& scope);
    std::string emitStore(const Statement& statement, StatementScope& scope);
    std::string emitStructStore(const Statement& statement, StatementScope& scope);
    std::string printHlslHalfStore(int slot,
                                   const std::string& index,
                                   const std::string& value,
                                   const StatementScope& scope) const;
    std::string emitVectorStore(const Statement& statement, StatementScope& scope);
    std::string emitAtomic(const Statement& statement, StatementScope& scope);
    std::string emitSharedStore(const Statement& statement, StatementScope& scope);
    std::string emitBarrier(const Statement& statement, StatementScope& scope);
    std::string emitWorkgroupUniformLoad(const Statement& statement,
                                         StatementScope& scope);
    std::string emitGroupReduce(const Statement& statement, StatementScope& scope);
    std::string emitSimdMatrixFill(const Statement& statement,
                                   StatementScope& scope);
    std::string emitSimdMatrixTransfer(const Statement& statement,
                                       StatementScope& scope);
    std::string emitSimdMatrixMultiplyAdd(const Statement& statement,
                                          StatementScope& scope);
    std::string emitTextureStore(const Statement& statement, StatementScope& scope);
    std::string emitStorageStore(const Statement& statement, StatementScope& scope);
    std::string emitRayQuery(const Statement& statement, StatementScope& scope);
    std::string emitRayQueryCommit(const Statement& statement,
                                   StatementScope& scope);
    std::string printRayQueryStart(const Statement& statement,
                                   const std::string& indent) const;
    std::string printRayQueryTraversal(const Statement& statement,
                                       const std::string& indent);
    std::string emitNothing(const Statement& statement, StatementScope& scope);

    std::string defineLocalsInScope(const Vector<int>& roots, StatementScope& scope);
    std::string printBody(int block, const std::string& indent);

    std::string formatCompareExchange(const Statement& statement,
                                      const AtomicCall& call);
    std::string formatAtomicWithResult(std::string_view function,
                                       const AtomicCall& call) const;
    std::string formatAtomicWithoutResult(std::string_view function,
                                          const AtomicCall& call) const;

    std::string formatGroupReduction(const Statement& statement,
                                     const StatementScope& scope);
    std::string formatMetalGroupReduction(const Statement& statement,
                                          const StatementScope& scope);
    std::string formatTreeGroupReduction(const Statement& statement,
                                         const StatementScope& scope);

    bool isMetal() const;
    std::string formatSimdMatrixDeclaration(int slot) const;
    std::string formatSimdMatrixFill(const Statement& statement,
                                     const StatementScope& scope);
    std::string formatSimdMatrixLaneElement(const Statement& statement,
                                            const SimdMatrixPatch& patch,
                                            int which) const;
    std::string formatSimdMatrixTransfer(const Statement& statement,
                                         const StatementScope& scope);
    std::string formatMetalSimdMatrixTransfer(const Statement& statement,
                                              const SimdMatrixPatch& patch,
                                              const StatementScope& scope);
    std::string nameSimdMatrixProductStep(int accumulatorSlot);
    std::string formatSimdMatrixMultiplyAdd(const Statement& statement,
                                            const StatementScope& scope);
    std::string stageSimdMatrixOperands(const Statement& statement,
                                        const StatementScope& scope);

    Vector<char> findUsedArrays(const Vector<int>& roots) const;
    std::string printArrayDeclaration(int slot, std::string_view indent) const;
    std::string printWgslArrayDeclaration(int slot, std::string_view indent) const;
    std::string printWgslArrayFill(int slot,
                                   const std::string& type,
                                   int size,
                                   const Statement& statement,
                                   const StatementScope& scope) const;
    bool isRecordStillUnnamed(const Statement& statement) const;
    Vector<int> countUsesOver(const Vector<int>& roots) const;
    Vector<int> countBlockUses(int block) const;
    std::string defineLocals(const Vector<int>& roots,
                             const std::string& indent,
                             const Vector<int>& uses,
                             Vector<int>& open);
    std::string bindLocal(int node, const std::string& indent, Vector<int>& open);
    std::string holdTheRecord(const Statement& statement,
                              const std::string& indent,
                              Vector<int>& open);
    std::string holdTheVector(const Statement& statement,
                              const std::string& indent,
                              Vector<int>& open);
    std::string holdOperand(int node,
                            int slot,
                            const std::string& indent,
                            Vector<int>& open);
    bool doesReadSlot(int node, int slot);
    bool hasNothingStale(bool sharedMoved) const;
    void retireLocals(Vector<int>& open);
    void dropStaleLocals(const Statement& statement, Vector<int>& open);

    VisitSet visited;
    Vector<char> written;
    Vector<char> buffersWritten;

    // Innermost last: jumpsToLoop, or a switch's jump flag, or noJumpFlag.
    static constexpr int jumpsToLoop = -1;
    static constexpr int noJumpFlag = -2;
    Vector<int> jumpTargets;
    int controlCount = 0;

    Vector<char> variablesInScope;
    Vector<char> readVariables;
    Vector<int> simdMatrixProductCounts;
};
} // namespace eacp::GPU::ShaderEmission
