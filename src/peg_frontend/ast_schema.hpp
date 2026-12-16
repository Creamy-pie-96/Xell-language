#pragma once

// =============================================================================
// AST Schema — Canonical AST node registry & named semantic slot contracts
// =============================================================================
// Used by GrammarValidator (Layer C) to validate user .xesy PEG grammars
// before parsing, and by AstLowerer to enforce order-independent named slots.
// =============================================================================

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace xell
{
    namespace peg_frontend
    {

        struct AstNodeSchema
        {
            std::string nodeName;
            std::vector<std::string> requiredSlots;
            std::vector<std::string> optionalSlots;
        };

        /// Returns the canonical registry of all valid Xell AST node names
        /// and their required/optional semantic slot tags (`slot_<name>`).
        inline const std::unordered_map<std::string, AstNodeSchema> &canonicalAstSchema()
        {
            static const std::unordered_map<std::string, AstNodeSchema> schema = {
                // ---- Expressions ----
                {"IntLiteral", {"IntLiteral", {}, {"slot_value"}}},
                {"FloatLiteral", {"FloatLiteral", {}, {"slot_value"}}},
                {"NumberLiteral", {"NumberLiteral", {}, {"slot_value"}}},
                {"ImaginaryLiteral", {"ImaginaryLiteral", {}, {"slot_value"}}},
                {"StringLiteral", {"StringLiteral", {}, {"slot_value"}}},
                {"RawStringLiteral", {"RawStringLiteral", {}, {"slot_value"}}},
                {"BytesLiteral", {"BytesLiteral", {}, {"slot_value"}}},
                {"FStringExpr", {"FStringExpr", {}, {"slot_value"}}},
                {"BoolLiteral", {"BoolLiteral", {}, {"slot_value"}}},
                {"NoneLiteral", {"NoneLiteral", {}, {}}},
                {"Identifier", {"Identifier", {}, {"slot_name"}}},
                {"ListLiteral", {"ListLiteral", {}, {"slot_elements"}}},
                {"TupleLiteral", {"TupleLiteral", {}, {"slot_elements"}}},
                {"SetLiteral", {"SetLiteral", {}, {"slot_elements"}}},
                {"FrozenSetLiteral", {"FrozenSetLiteral", {}, {"slot_elements"}}},
                {"SmartCastExpr", {"SmartCastExpr", {"slot_name"}, {"slot_args"}}},
                {"MapLiteral", {"MapLiteral", {}, {"slot_entries"}}},
                {"ListComprehension", {"ListComprehension", {"slot_value", "slot_clauses"}, {}}},
                {"SetComprehension", {"SetComprehension", {"slot_value", "slot_clauses"}, {}}},
                {"MapComprehension", {"MapComprehension", {"slot_key", "slot_value", "slot_clauses"}, {}}},
                {"BinaryExpr", {"BinaryExpr", {"slot_lhs", "slot_op", "slot_rhs"}, {}}},
                {"ChainedComparisonExpr", {"ChainedComparisonExpr", {"slot_lhs", "slot_op", "slot_rhs"}, {}}},
                {"UnaryExpr", {"UnaryExpr", {"slot_op", "slot_operand"}, {}}},
                {"PostfixExpr", {"PostfixExpr", {"slot_operand", "slot_op"}, {}}},
                {"CallExpr", {"CallExpr", {"slot_callee"}, {"slot_args"}}},
                {"IndexAccess", {"IndexAccess", {"slot_object", "slot_index"}, {}}},
                {"SliceExpr", {"SliceExpr", {"slot_object"}, {"slot_start", "slot_end", "slot_step"}}},
                {"MemberAccess", {"MemberAccess", {"slot_object", "slot_member"}, {}}},
                {"TernaryExpr", {"TernaryExpr", {"slot_value", "slot_cond", "slot_else_value"}, {}}},
                {"IfExpr", {"IfExpr", {"slot_cond", "slot_value"}, {"slot_elif", "slot_else_value"}}},
                {"LambdaExpr", {"LambdaExpr", {}, {"slot_params", "slot_body", "slot_value"}}},
                {"SpreadExpr", {"SpreadExpr", {"slot_operand"}, {}}},
                {"ShellCmdExpr", {"ShellCmdExpr", {}, {"slot_command"}}},
                {"ShellBlock", {"ShellBlock", {}, {"slot_options", "slot_body"}}},
                {"NamedArgExpr", {"NamedArgExpr", {"slot_name", "slot_value"}, {}}},
                {"YieldExpr", {"YieldExpr", {}, {"slot_value"}}},
                {"AwaitExpr", {"AwaitExpr", {"slot_operand"}, {}}},
                {"ForExpr", {"ForExpr", {"slot_vars", "slot_iterables", "slot_body"}, {"slot_default"}}},
                {"WhileExpr", {"WhileExpr", {"slot_cond", "slot_body"}, {"slot_default"}}},
                {"LoopExpr", {"LoopExpr", {"slot_body"}, {"slot_default"}}},
                {"InCaseExpr", {"InCaseExpr", {"slot_subject", "slot_clauses", "slot_else_value"}, {}}},

                // ---- Statements ----
                {"Program", {"Program", {}, {"slot_stmts"}}},
                {"ExprStmt", {"ExprStmt", {"slot_expr"}, {}}},
                {"Assignment", {"Assignment", {"slot_name", "slot_value"}, {"slot_op"}}},
                {"ImmutableBinding", {"ImmutableBinding", {"slot_name", "slot_value"}, {}}},
                {"IfStmt", {"IfStmt", {"slot_cond", "slot_body"}, {"slot_elif", "slot_else_body"}}},
                {"ForStmt", {"ForStmt", {"slot_vars", "slot_iterables", "slot_body"}, {}}},
                {"WhileStmt", {"WhileStmt", {"slot_cond", "slot_body"}, {}}},
                {"LoopStmt", {"LoopStmt", {"slot_body"}, {}}},
                {"DoWhileStmt", {"DoWhileStmt", {"slot_body", "slot_cond"}, {}}},
                {"FnDef", {"FnDef", {"slot_name"}, {"slot_params", "slot_body", "slot_return_type"}}},
                {"GiveStmt", {"GiveStmt", {}, {"slot_value"}}},
                {"BreakStmt", {"BreakStmt", {}, {"slot_value"}}},
                {"ContinueStmt", {"ContinueStmt", {}, {}}},
                {"TryCatchStmt", {"TryCatchStmt", {"slot_body"}, {"slot_catches", "slot_finally"}}},
                {"ThrowStmt", {"ThrowStmt", {}, {"slot_value"}}},
                {"InCaseStmt", {"InCaseStmt", {"slot_subject", "slot_clauses"}, {"slot_else_body"}}},
                {"DestructuringAssignment", {"DestructuringAssignment", {"slot_pattern", "slot_value"}, {}}},
                {"BringStmt", {"BringStmt", {"slot_parts"}, {"slot_aliases", "slot_from"}}},
                {"EnumDef", {"EnumDef", {"slot_name", "slot_members"}, {}}},
                {"StructDef", {"StructDef", {"slot_name"}, {"slot_members", "slot_body"}}},
                {"InterfaceDef", {"InterfaceDef", {"slot_name"}, {"slot_members"}}},
                {"ClassDef", {"ClassDef", {"slot_name"}, {"slot_parents", "slot_mixins", "slot_interfaces", "slot_body"}}},
                {"MemberAssignment", {"MemberAssignment", {"slot_object", "slot_member", "slot_value"}, {"slot_op"}}},
                {"IndexAssignment", {"IndexAssignment", {"slot_object", "slot_index", "slot_value"}, {"slot_op"}}},
                {"DecoratedFnDef", {"DecoratedFnDef", {"slot_decorators", "slot_fn"}, {}}},
                {"DecoratedClassDef", {"DecoratedClassDef", {"slot_decorators", "slot_class"}, {}}},
                {"DecoratedLoopStmt", {"DecoratedLoopStmt", {"slot_loop"}, {"slot_decorators", "slot_max_iter"}}},
                {"DecoratedBringStmt", {"DecoratedBringStmt", {"slot_bring"}, {}}},
                {"LetStmt", {"LetStmt", {"slot_bindings", "slot_body"}, {}}},
                {"ModuleDef", {"ModuleDef", {"slot_name", "slot_body"}, {"slot_requires"}}},
                {"ExportDecl", {"ExportDecl", {"slot_decl"}, {}}},
                {"DebugToggleStmt", {"DebugToggleStmt", {}, {"slot_value"}}},
                {"DebugSampleStmt", {"DebugSampleStmt", {"slot_value"}, {}}},
                {"BreakpointStmt", {"BreakpointStmt", {}, {"slot_name", "slot_cond", "slot_value"}}},
                {"WatchStmt", {"WatchStmt", {"slot_value"}, {}}},
                {"CheckpointStmt", {"CheckpointStmt", {"slot_name"}, {}}},
                {"TrackStmt", {"TrackStmt", {}, {"slot_args"}}},
                {"ProfileStmt", {"ProfileStmt", {}, {"slot_name"}}},
                {"LogStmt", {"LogStmt", {"slot_value"}, {"slot_cond"}}},
            };
            return schema;
        }

        inline bool isCanonicalAstNode(const std::string &name)
        {
            return canonicalAstSchema().count(name) > 0;
        }

        inline bool isSemanticSlotTag(const std::string &name)
        {
            return name.rfind("slot_", 0) == 0 ||
                   name.rfind("kw_", 0) == 0 ||
                   name == "param_item";
        }

    } // namespace peg_frontend
} // namespace xell
