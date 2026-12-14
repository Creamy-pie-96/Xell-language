#pragma once

// =============================================================================
// Default Xell Grammar (cpp-peglib) & Grammar Composition Engine
// =============================================================================
// Expresses Xell's full canonical syntax in scannerless PEG form with:
//   - { ast_name: CanonicalNode } tags matching ast_schema.hpp
//   - Named semantic slot rules (slot_cond, slot_body, slot_lhs, slot_rhs, ...)
//   - KW_* word-boundary keyword terminals overridable by [KeyWords]
//   - Left-recursive / precedence-tiered expressions + ChainedComparisonExpr
//   - Full support for xell (: ... ;), brace ({ ... }), and indent layouts
// =============================================================================

#include "../common/dialect_convert.hpp"
#include <cctype>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace xell
{
    namespace peg_frontend
    {

        /// Canonical keyword -> PEG rule name mapping
        inline const std::map<std::string, std::string> &keywordRuleNames()
        {
            static const std::map<std::string, std::string> map = {
                {"fn", "KW_FN"},
                {"give", "KW_GIVE"},
                {"if", "KW_IF"},
                {"elif", "KW_ELIF"},
                {"else", "KW_ELSE"},
                {"for", "KW_FOR"},
                {"while", "KW_WHILE"},
                {"in", "KW_IN"},
                {"break", "KW_BREAK"},
                {"continue", "KW_CONTINUE"},
                {"try", "KW_TRY"},
                {"catch", "KW_CATCH"},
                {"finally", "KW_FINALLY"},
                {"throw", "KW_THROW"},
                {"incase", "KW_INCASE"},
                {"let", "KW_LET"},
                {"be", "KW_BE"},
                {"loop", "KW_LOOP"},
                {"do", "KW_DO"},
                {"bring", "KW_BRING"},
                {"from", "KW_FROM"},
                {"as", "KW_AS"},
                {"module", "KW_MODULE"},
                {"export", "KW_EXPORT"},
                {"requires", "KW_REQUIRES"},
                {"enum", "KW_ENUM"},
                {"struct", "KW_STRUCT"},
                {"class", "KW_CLASS"},
                {"inherits", "KW_INHERITS"},
                {"immutable", "KW_IMMUTABLE"},
                {"private", "KW_PRIVATE"},
                {"protected", "KW_PROTECTED"},
                {"public", "KW_PUBLIC"},
                {"static", "KW_STATIC"},
                {"interface", "KW_INTERFACE"},
                {"implements", "KW_IMPLEMENTS"},
                {"abstract", "KW_ABSTRACT"},
                {"mixin", "KW_MIXIN"},
                {"with", "KW_WITH"},
                {"yield", "KW_YIELD"},
                {"async", "KW_ASYNC"},
                {"await", "KW_AWAIT"},
                {"true", "KW_TRUE"},
                {"false", "KW_FALSE"},
                {"none", "KW_NONE"},
                {"and", "KW_AND"},
                {"or", "KW_OR"},
                {"not", "KW_NOT"},
                {"is", "KW_IS"},
                {"belong", "KW_BELONG"},
                {"bind", "KW_BIND"},
                {"eq", "KW_EQ"},
                {"ne", "KW_NE"},
                {"gt", "KW_GT"},
                {"lt", "KW_LT"},
                {"ge", "KW_GE"},
                {"le", "KW_LE"},
                {"shell", "KW_SHELL"},
                {"of", "KW_OF"},
            };
            return map;
        }

        /// Escape a custom keyword for single-quoted PEG literal '...'
        inline std::string escapePegSingleQuoted(const std::string &s)
        {
            std::string out;
            out.reserve(s.size());
            for (char c : s)
            {
                if (c == '\\')
                    out += "\\\\";
                else if (c == '\'')
                    out += "\\'";
                else if (c == '\n')
                    out += "\\n";
                else if (c == '\r')
                    out += "\\r";
                else if (c == '\t')
                    out += "\\t";
                else
                    out += c;
            }
            return out;
        }

        inline bool endsWithIdentChar(const std::string &s)
        {
            if (s.empty())
                return false;
            unsigned char c = static_cast<unsigned char>(s.back());
            return std::isalnum(c) || c == '_';
        }

        /// Core default Xell PEG grammar (excluding the generated KW_* block).
        inline const std::string &defaultGrammarBody()
        {
            static const std::string grammar = R"PEG(
# =============================================================================
# Xell Reference PEG Grammar
# =============================================================================

Program         <- _ (Statement (_ Statement)*)? _   { ast_name: Program }

# Whitespace & Comments (horizontal + newlines + # line comments + --> ... <-- block comments)
_               <- ( [ \t\r\n]+ / LineComment / BlockComment )*
HS              <- ( [ \t]+ / BlockComment )*
LineComment     <- '#' [^\n]*
BlockComment    <- '-->' ( !'<--' . )* '<--'
IdentCont       <- [a-zA-Z0-9_]
StmtEnd         <- ( '.' / [ \t]* LineComment? '\r'? '\n' / [ \t]* LineComment? !. )

# Block delimiters (default Xell `: ... ;` — overridable for brace/indent)
BlockStart      <- ':'
BlockEnd        <- ';'

# =============================================================================
# Statements
# =============================================================================

Statement       <- ExportDecl
                 / ModuleDef
                 / DebugStmt
                 / DecoratedFnDef
                 / DecoratedClassDef
                 / FnDef
                 / StructDef
                 / ClassDef
                 / InterfaceDef
                 / EnumDef
                 / IfStmt
                 / ForStmt
                 / WhileStmt
                 / LoopStmt
                 / DoWhileStmt
                 / TryCatchStmt
                 / ThrowStmt
                 / InCaseStmt
                 / LetStmt
                 / GiveStmt
                 / BreakStmt
                 / ContinueStmt
                 / BringStmt
                 / ImmutableBinding
                 / MemberAssignment
                 / IndexAssignment
                 / DestructuringAssignment
                 / Assignment
                 / ExprStmt

ExportDecl      <- KW_EXPORT SlotDecl                                  { ast_name: ExportDecl }
SlotDecl        <- (ModuleDef / DecoratedFnDef / DecoratedClassDef / FnDef / StructDef / ClassDef / InterfaceDef / EnumDef / ImmutableBinding / Assignment) { ast_name: slot_decl }

ModuleDef       <- KW_MODULE SlotName _ BlockStart _ SlotRequires* SlotBody _ BlockEnd { ast_name: ModuleDef }
SlotRequires    <- KW_REQUIRES _ (SlotReqItems / SlotReqMod)           { ast_name: slot_requires }
SlotReqMod      <- < Identifier (_ ',' _ Identifier)* >                { ast_name: slot_req_mods }
SlotReqItems    <- SlotReqItemList _ KW_OF _ SlotReqModPath            { ast_name: slot_req_items }
SlotReqItemList <- < Identifier (_ ',' _ Identifier)* >                { ast_name: slot_req_item_list }
SlotReqModPath  <- < Identifier ('->' Identifier)* >                  { ast_name: slot_req_mod_path }

DecoratedFnDef    <- SlotDecorators SlotFn                             { ast_name: DecoratedFnDef }
DecoratedClassDef <- SlotDecorators SlotClass                          { ast_name: DecoratedClassDef }
SlotDecorators    <- (DecoratorItem _)+                                { ast_name: slot_decorators }
DecoratorItem     <- '@' < Identifier >                                { ast_name: slot_decorator }
SlotFn            <- FnDef                                             { ast_name: slot_fn }
SlotClass         <- ClassDef                                          { ast_name: slot_class }

FnDef           <- (SlotAsync _)? KW_FN SlotName '(' _ SlotParams? _ ')' (_ '->' _ SlotReturnType)? _ BlockStart _ SlotBody _ BlockEnd { ast_name: FnDef }
SlotAsync       <- KW_ASYNC                                            { ast_name: slot_async }
SlotParams      <- ParamItem (_ ',' _ ParamItem)*                      { ast_name: slot_params }
ParamItem       <- (SlotParamVar / SlotParamName (_ ':' _ SlotParamType)? (_ '=' _ SlotValue)?) { ast_name: param_item }
SlotParamVar    <- '...' < Identifier >                                { ast_name: slot_variadic }
SlotParamName   <- < Identifier >                                      { ast_name: slot_name }
SlotParamType   <- < Identifier >                                      { ast_name: slot_type }
SlotReturnType  <- < Identifier >                                      { ast_name: slot_return_type }

IfStmt          <- KW_IF SlotCond _ BlockStart _ SlotBody _ (ElifBranch)* (KW_ELSE _ BlockStart _ SlotElseBody _)? BlockEnd { ast_name: IfStmt }
ElifBranch      <- KW_ELIF SlotCond _ BlockStart _ SlotBody _          { ast_name: slot_elif }

ForStmt         <- KW_FOR SlotVars _ KW_IN SlotIterables _ BlockStart _ SlotBody _ BlockEnd { ast_name: ForStmt }
SlotVars        <- < ('...'? Identifier) (_ ',' _ '...'? Identifier)* > { ast_name: slot_vars }
SlotIterables   <- Expression (_ ',' _ Expression)*                    { ast_name: slot_iterables }

WhileStmt       <- KW_WHILE SlotCond _ BlockStart _ SlotBody _ BlockEnd { ast_name: WhileStmt }
LoopStmt        <- KW_LOOP _ BlockStart _ SlotBody _ BlockEnd          { ast_name: LoopStmt }
DoWhileStmt     <- KW_DO _ BlockStart _ SlotBody _ BlockEnd _ KW_WHILE SlotCond { ast_name: DoWhileStmt }

GiveHasValue    <- KW_GIVE [ \t]+ !(';' / '\r'? '\n' / '#' / '-->' / BlockEnd) { no_whitespace }
GiveStmt        <- (GiveHasValue SlotValue / KW_GIVE)                  { ast_name: GiveStmt }
BreakHasValue   <- KW_BREAK [ \t]+ !(';' / '\r'? '\n' / '#' / '-->' / BlockEnd) { no_whitespace }
BreakStmt       <- (BreakHasValue SlotValue / KW_BREAK)                { ast_name: BreakStmt }
ContinueStmt    <- KW_CONTINUE                                         { ast_name: ContinueStmt }

TryCatchStmt    <- KW_TRY _ BlockStart _ SlotBody _ SlotCatches (_ KW_FINALLY _ BlockStart _ SlotFinally _)? BlockEnd { ast_name: TryCatchStmt }
SlotCatches     <- CatchClause (_ CatchClause)*                        { ast_name: slot_catches }
CatchClause     <- KW_CATCH SlotName (_ KW_BELONG SlotCatchTypes)? _ BlockStart _ SlotBody _ { ast_name: slot_catch_clause }
SlotCatchTypes  <- CatchTypeItem (_ KW_OR _ CatchTypeItem)*            { ast_name: slot_types }
CatchTypeItem   <- < Identifier >                                      { ast_name: slot_catch_type }
SlotFinally     <- (Statement (_ Statement)*)?                         { ast_name: slot_finally }
ThrowHasValue   <- KW_THROW [ \t]+ !(';' / '\r'? '\n' / '#' / '-->' / BlockEnd) { no_whitespace }
ThrowStmt       <- (ThrowHasValue SlotValue / KW_THROW)                { ast_name: ThrowStmt }

InCaseStmt      <- KW_INCASE SlotSubject _ BlockStart _ SlotClauses (_ KW_ELSE _ BlockStart _ SlotElseBody _ BlockEnd)? _ BlockEnd { ast_name: InCaseStmt }
SlotSubject     <- Expression                                          { ast_name: slot_subject }
SlotClauses     <- InCaseBranch+                                       { ast_name: slot_clauses }
InCaseBranch    <- (InCaseIs / InCaseBelong / InCaseBind) (_ KW_IF SlotGuard)? _ BlockStart _ SlotBody _ BlockEnd _ { ast_name: slot_incase_clause }
InCaseIs        <- KW_IS InCaseVals                                    { ast_name: slot_kind_is }
InCaseVals      <- Expression (_ KW_OR Expression)*                    { ast_name: slot_values }
InCaseBelong    <- KW_BELONG SlotParamType                             { ast_name: slot_kind_belong }
InCaseBind      <- KW_BIND SlotName                                    { ast_name: slot_kind_bind }
SlotGuard       <- Expression                                          { ast_name: slot_guard }

LetStmt         <- KW_LET SlotBindings _ BlockStart _ SlotBody _ BlockEnd { ast_name: LetStmt }
SlotBindings    <- LetPair (_ ',' _ LetPair)*                          { ast_name: slot_bindings }
LetPair         <- SlotExpr _ KW_BE _ SlotName                         { ast_name: slot_let_pair }

BringStmt       <- KW_BRING SlotParts (_ KW_FROM _ SlotFrom)? (_ KW_AS _ SlotAliases)? { ast_name: BringStmt }
SlotParts       <- BringPart (_ KW_AND _ BringPart)*                   { ast_name: slot_parts }
BringPart       <- ('*' / SlotBringItems) (_ KW_OF _ SlotBringModPath)? (_ KW_FROM _ SlotBringFile)? { ast_name: slot_bring_part }
SlotBringItems  <- < Identifier (_ ',' _ Identifier)* >                { ast_name: slot_bring_items }
SlotBringModPath <- < Identifier ('->' Identifier)* >                  { ast_name: slot_bring_mod }
SlotBringFile   <- StringLitRaw                                        { ast_name: slot_bring_file }
SlotFrom        <- StringLitRaw                                        { ast_name: slot_from }
SlotAliases     <- < Identifier (_ ',' _ Identifier)* >                { ast_name: slot_aliases }

EnumDef         <- KW_ENUM SlotName _ BlockStart _ SlotMembers _ BlockEnd { ast_name: EnumDef }
SlotMembers     <- EnumMember (_ ','? _ EnumMember)* _ ','?            { ast_name: slot_members }
EnumMember      <- SlotName (_ '=' _ SlotValue)?                       { ast_name: slot_enum_member }

StructDef       <- KW_STRUCT SlotName _ BlockStart _ ClassBody? _ BlockEnd { ast_name: StructDef }
InterfaceDef    <- KW_INTERFACE SlotName _ BlockStart _ InterfaceSigs? _ BlockEnd { ast_name: InterfaceDef }
InterfaceSigs   <- InterfaceSig (_ InterfaceSig)*                      { ast_name: slot_members }
InterfaceSig    <- KW_FN SlotName '(' _ SlotParams? _ ')' _ ';'?       { ast_name: slot_iface_sig }

ClassDef        <- SlotClassKind _ SlotName (_ KW_INHERITS _ SlotParents)? (_ KW_WITH _ SlotMixins)? (_ KW_IMPLEMENTS _ SlotInterfaces)? _ BlockStart _ ClassBody? _ BlockEnd { ast_name: ClassDef }
SlotClassKind   <- (ClassKindAbstract / ClassKindMixin / ClassKindClass)
ClassKindAbstract <- KW_ABSTRACT                                       { ast_name: slot_kind_abstract }
ClassKindMixin  <- KW_MIXIN                                            { ast_name: slot_kind_mixin }
ClassKindClass  <- KW_CLASS                                            { ast_name: slot_kind_class }
SlotParents     <- < Identifier (_ ',' _ Identifier)* >                { ast_name: slot_parents }
SlotMixins      <- < Identifier (_ ',' _ Identifier)* >                { ast_name: slot_mixins }
SlotInterfaces  <- < Identifier (_ ',' _ Identifier)* >                { ast_name: slot_interfaces }

ClassBody       <- ClassMember (_ ClassMember)*                        { ast_name: slot_body }
ClassMember     <- AccessSection
                 / PropertyDef
                 / ClassMethodDef
                 / ClassFieldDef
AccessSection   <- (AccessPriv / AccessProt / AccessPub) _ ':' _ ClassMember* { ast_name: slot_access_section }
AccessPriv      <- KW_PRIVATE                                          { ast_name: slot_access_private }
AccessProt      <- KW_PROTECTED                                        { ast_name: slot_access_protected }
AccessPub       <- KW_PUBLIC                                           { ast_name: slot_access_public }
ClassMethodDef  <- (SlotStatic _)? (SlotAbstract _)? FnDef             { ast_name: slot_class_method }
SlotStatic      <- KW_STATIC                                           { ast_name: slot_static }
SlotAbstract    <- KW_ABSTRACT                                         { ast_name: slot_abstract }
ClassFieldDef   <- (SlotStatic _)? SlotName _ '=' _ SlotValue          { ast_name: slot_class_field }
PropertyDef     <- (PropertyGet / PropertySet)                         { ast_name: slot_property }
PropertyGet     <- 'get' !IdentCont _ SlotName '(' _ SlotParams? _ ')' _ BlockStart _ SlotBody _ BlockEnd { ast_name: slot_prop_get }
PropertySet     <- 'set' !IdentCont _ SlotName '(' _ SlotParams? _ ')' _ BlockStart _ SlotBody _ BlockEnd { ast_name: slot_prop_set }

ImmutableBinding <- KW_IMMUTABLE SlotName _ '=' _ SlotValue            { ast_name: ImmutableBinding }

# Assignment targets (lookahead prevents greedy consumption of final ->member or [index])
AssignChain     <- AssignChainBase (_ AssignChainStep)*
AssignChainBase <- Primary
AssignChainStep <- !('->' Identifier _ SlotAssignOp / '[' _ Expression _ ']' _ SlotAssignOp)
                   ( '(' _ SlotArgs? _ ')' / '[' _ Expression _ ']' / '->' Identifier )
MemberAssignment <- SlotAssignTarget _ '->' SlotMember _ SlotAssignOp _ SlotValue { ast_name: MemberAssignment }
IndexAssignment  <- SlotAssignTarget _ '[' _ SlotIndex _ ']' _ SlotAssignOp _ SlotValue { ast_name: IndexAssignment }
SlotAssignTarget <- AssignChain                                        { ast_name: slot_object }
SlotAssignOp    <- < ('+' / '-' / '*' / '/' / '%')? '=' >               { ast_name: slot_op }

DestructuringAssignment <- SlotPattern _ '=' _ SlotValue               { ast_name: DestructuringAssignment }
SlotPattern     <- ( DestructList / DestructMap / DestructTuple )      { ast_name: slot_pattern }
DestructList    <- '[' _ DestructItem (_ ',' _ DestructItem)* _ ']'    { ast_name: slot_destruct_list }
DestructMap     <- '{' _ DestructMapItem (_ ',' _ DestructMapItem)* _ '}' { ast_name: slot_destruct_map }
DestructTuple   <- DestructItem (_ ',' _ DestructItem)+                { ast_name: slot_destruct_tuple }
DestructItem    <- DestructRest / DestructList / DestructMap / DestructName
DestructRest    <- '...' < Identifier >                                { ast_name: slot_destruct_rest }
DestructName    <- < Identifier >                                      { ast_name: slot_destruct_name }
DestructMapItem <- SlotName (_ ':' _ DestructItem)?                    { ast_name: slot_destruct_map_item }

Assignment      <- SlotName _ SlotAssignOp _ SlotValue                 { ast_name: Assignment }

DebugStmt       <- DebugToggleStmt / DebugSampleStmt / BreakpointStmt / WatchStmt / CheckpointStmt / TrackStmt / ProfileStmt / LogStmt
DebugToggleStmt <- '@debug' _ < 'on' / 'off' >                         { ast_name: DebugToggleStmt }
DebugSampleStmt <- '@debug' _ 'sample' _ SlotValue                     { ast_name: DebugSampleStmt }
BreakpointStmt  <- '@breakpoint' (_ '(' _ SlotBpName _ ')' / _ SlotBpPause (_ IntLiteral)?) (_ KW_IF? _ 'when' _ SlotCond)? { ast_name: BreakpointStmt }
SlotBpName      <- StringLitRaw                                        { ast_name: slot_name }
SlotBpPause     <- 'pause' !IdentCont                                  { no_whitespace; ast_name: slot_bp_pause }
WatchStmt       <- '@watch' _ '(' _ StringLitRaw _ ')'                 { ast_name: WatchStmt }
CheckpointStmt  <- '@checkpoint' _ '(' _ StringLitRaw _ ')'            { ast_name: CheckpointStmt }
TrackStmt       <- (TrackNotrack / '@track' (_ TrackClause)*)          { ast_name: TrackStmt }
TrackNotrack    <- '@notrack'                                          { ast_name: slot_notrack }
TrackClause     <- TrackVars / TrackFns / TrackClasses / TrackObjs / TrackCat
TrackVars       <- 'var' '(' _ < Identifier (_ ',' _ Identifier)* > _ ')'   { ast_name: slot_track_vars }
TrackFns        <- 'fn' '(' _ < Identifier (_ ',' _ Identifier)* > _ ')'    { ast_name: slot_track_fns }
TrackClasses    <- 'class' '(' _ < Identifier (_ ',' _ Identifier)* > _ ')' { ast_name: slot_track_classes }
TrackObjs       <- 'obj' '(' _ < Identifier (_ ',' _ Identifier)* > _ ')'   { ast_name: slot_track_objs }
TrackCat        <- < 'loop' / 'conditions' / 'scope' / 'perf' / Identifier > { ast_name: slot_track_cat }
ProfileStmt     <- '@profile' (_ KW_FN _ SlotName)?                    { ast_name: ProfileStmt }
LogStmt         <- '@log' (_ 'when' _ SlotCond)? _ SlotLogMsg          { ast_name: LogStmt }
SlotLogMsg      <- StringLitRaw                                        { ast_name: slot_value }

ExprStmt        <- SlotExpr                                            { ast_name: ExprStmt }

# =============================================================================
# Semantic Slot Wrappers (Order-Independent Extraction)
# =============================================================================

SlotCond        <- Expression                                          { ast_name: slot_cond }
SlotBody        <- (Statement (_ Statement)*)?                         { ast_name: slot_body }
SlotElseBody    <- (Statement (_ Statement)*)?                         { ast_name: slot_else_body }
SlotName        <- < Identifier >                                      { ast_name: slot_name }
SlotValue       <- Expression                                          { ast_name: slot_value }
SlotExpr        <- Expression                                          { ast_name: slot_expr }
SlotObject      <- PostfixAtom                                         { ast_name: slot_object }
SlotIndex       <- Expression                                          { ast_name: slot_index }
SlotMember      <- < Identifier >                                      { ast_name: slot_member }

# =============================================================================
# Expressions (Precedence Hierarchy + Left Recursion)
# =============================================================================

Expression      <- TernaryExpr / ShellOr

TernaryExpr     <- SlotValue _ KW_IF SlotCond _ KW_ELSE SlotElseValue  { ast_name: TernaryExpr }
SlotElseValue   <- Expression                                          { ast_name: slot_else_value }

ShellOr         <- ShellOr_Bin / ShellAnd
ShellOr_Bin     <- SlotShellOrLhs SlotShellOrOp SlotShellAndRhs        { ast_name: BinaryExpr }
SlotShellOrLhs  <- ShellOr                                             { ast_name: slot_lhs }
SlotShellOrOp   <- < '||' >                                            { ast_name: slot_op }
SlotShellAndRhs <- ShellAnd                                            { ast_name: slot_rhs }

ShellAnd        <- ShellAnd_Bin / PipeExpr
ShellAnd_Bin    <- SlotShellAndLhs SlotShellAndOp SlotPipeRhs          { ast_name: BinaryExpr }
SlotShellAndLhs <- ShellAnd                                            { ast_name: slot_lhs }
SlotShellAndOp  <- < '&&' >                                            { ast_name: slot_op }
SlotPipeRhs     <- PipeExpr                                            { ast_name: slot_rhs }

PipeExpr        <- Pipe_Bin / LogicalOr
Pipe_Bin        <- SlotPipeLhs SlotPipeOp SlotLogOrRhs                 { ast_name: BinaryExpr }
SlotPipeLhs     <- PipeExpr                                            { ast_name: slot_lhs }
SlotPipeOp      <- < '|>' >                                            { ast_name: slot_op }
SlotLogOrRhs    <- LogicalOr                                           { ast_name: slot_rhs }

LogicalOr       <- LogicalOr_Bin / LogicalAnd
LogicalOr_Bin   <- SlotLogOrLhs SlotLogOrOp SlotLogAndRhs              { ast_name: BinaryExpr }
SlotLogOrLhs    <- LogicalOr                                           { ast_name: slot_lhs }
SlotLogOrOp     <- OpKwOr                                              { ast_name: slot_op }
OpKwOr          <- KW_OR                                               { ast_name: kw_or }
SlotLogAndRhs   <- LogicalAnd                                          { ast_name: slot_rhs }

LogicalAnd      <- LogicalAnd_Bin / BitwiseOr
LogicalAnd_Bin  <- SlotLogAndLhs SlotLogAndOp SlotBitOrRhs             { ast_name: BinaryExpr }
SlotLogAndLhs   <- LogicalAnd                                          { ast_name: slot_lhs }
SlotLogAndOp    <- OpKwAnd                                             { ast_name: slot_op }
OpKwAnd         <- KW_AND                                              { ast_name: kw_and }
SlotBitOrRhs    <- BitwiseOr                                           { ast_name: slot_rhs }

BitwiseOr       <- BitwiseOr_Bin / BitwiseXor
BitwiseOr_Bin   <- SlotBitOrLhs SlotBitOrOp SlotBitXorRhs              { ast_name: BinaryExpr }
SlotBitOrLhs    <- BitwiseOr                                           { ast_name: slot_lhs }
SlotBitOrOp     <- _ < '|' ![|>] >                                     { no_whitespace; ast_name: slot_op }
SlotBitXorRhs   <- BitwiseXor                                          { ast_name: slot_rhs }

BitwiseXor      <- BitwiseXor_Bin / BitwiseAnd
BitwiseXor_Bin  <- SlotBitXorLhs SlotBitXorOp SlotBitAndRhs            { ast_name: BinaryExpr }
SlotBitXorLhs   <- BitwiseXor                                          { ast_name: slot_lhs }
SlotBitXorOp    <- < '^' >                                             { ast_name: slot_op }
SlotBitAndRhs   <- BitwiseAnd                                          { ast_name: slot_rhs }

BitwiseAnd      <- BitwiseAnd_Bin / Equality
BitwiseAnd_Bin  <- SlotBitAndLhs SlotBitAndOp SlotEqRhs                { ast_name: BinaryExpr }
SlotBitAndLhs   <- BitwiseAnd                                          { ast_name: slot_lhs }
SlotBitAndOp    <- _ < '&' !'&' >                                      { no_whitespace; ast_name: slot_op }
SlotEqRhs       <- Equality                                            { ast_name: slot_rhs }

Equality        <- Equality_Belong / Equality_Bin / Comparison
Equality_Belong <- SlotEqLhs SlotBelongOp SlotBelongRhs                 { ast_name: BinaryExpr }
SlotBelongOp    <- OpKwBelong                                           { ast_name: slot_op }
OpKwBelong      <- KW_BELONG                                            { ast_name: kw_belong }
SlotBelongRhs   <- < Identifier >                                       { ast_name: slot_rhs }
Equality_Bin    <- SlotEqLhs SlotEqOp SlotCompRhs                      { ast_name: BinaryExpr }
SlotEqLhs       <- Equality                                            { ast_name: slot_lhs }
SlotEqOp        <- (OpKwIs / OpKwEq / OpKwNe / < '==' / '!=' >)        { ast_name: slot_op }
OpKwIs          <- KW_IS                                               { ast_name: kw_is }
OpKwEq          <- KW_EQ                                               { ast_name: kw_eq }
OpKwNe          <- KW_NE                                               { ast_name: kw_ne }
SlotCompRhs     <- Comparison                                          { ast_name: slot_rhs }

Comparison      <- Comparison_Chain / Shift
Comparison_Chain <- SlotCmpFirst (SlotCmpOp SlotCmpNext)+              { ast_name: ChainedComparisonExpr }
SlotCmpFirst    <- Shift                                               { ast_name: slot_lhs }
SlotCmpNext     <- Shift                                               { ast_name: slot_rhs }
SlotCmpOp       <- (OpKwGe / OpKwLe / OpKwGt / OpKwLt / < '>=' / '<=' / '>' / '<' >) { ast_name: slot_op }
OpKwGe          <- KW_GE                                               { ast_name: kw_ge }
OpKwLe          <- KW_LE                                               { ast_name: kw_le }
OpKwGt          <- KW_GT                                               { ast_name: kw_gt }
OpKwLt          <- KW_LT                                               { ast_name: kw_lt }

Shift           <- Shift_Bin / Addition
Shift_Bin       <- SlotShiftLhs SlotShiftOp SlotAddRhs                 { ast_name: BinaryExpr }
SlotShiftLhs    <- Shift                                               { ast_name: slot_lhs }
SlotShiftOp     <- < '<<' / '>>' >                                     { ast_name: slot_op }
SlotAddRhs      <- Addition                                            { ast_name: slot_rhs }

Addition        <- Addition_Bin / Multiplication
Addition_Bin    <- SlotAddLhs SlotAddOp SlotMulRhs                     { ast_name: BinaryExpr }
SlotAddLhs      <- Addition                                            { ast_name: slot_lhs }
SlotAddOp       <- _ < '+' !'+' / '-' !('-' / '>') >                   { no_whitespace; ast_name: slot_op }
SlotMulRhs      <- Multiplication                                      { ast_name: slot_rhs }

Multiplication  <- Multiplication_Bin / Exponentiation
Multiplication_Bin <- SlotMulLhs SlotMulOp SlotExpRhs                  { ast_name: BinaryExpr }
SlotMulLhs      <- Multiplication                                      { ast_name: slot_lhs }
SlotMulOp       <- _ < '*' !'*' / '/' / '%' >                          { no_whitespace; ast_name: slot_op }
SlotExpRhs      <- Exponentiation                                      { ast_name: slot_rhs }

Exponentiation  <- Exp_Bin / Unary
Exp_Bin         <- SlotExpLhs SlotExpOp SlotExpRight                   { ast_name: BinaryExpr }
SlotExpLhs      <- Unary                                               { ast_name: slot_lhs }
SlotExpOp       <- < '**' >                                            { ast_name: slot_op }
SlotExpRight    <- Exponentiation                                      { ast_name: slot_rhs }

Unary           <- Unary_Op / AwaitExpr / YieldExpr / SpreadExpr / Postfix
Unary_Op        <- SlotUnaryOp SlotOperand                             { ast_name: UnaryExpr }
SlotUnaryOp     <- _ (OpKwNot / < '!' / '-' !'-' / '++' / '--' >)      { no_whitespace; ast_name: slot_op }
OpKwNot         <- KW_NOT                                              { ast_name: kw_not }
SlotOperand     <- Unary                                               { ast_name: slot_operand }

AwaitExpr       <- KW_AWAIT SlotOperand                                { ast_name: AwaitExpr }
YieldHasValue   <- KW_YIELD [ \t]+ !(';' / '\r'? '\n' / '#' / '-->' / BlockEnd) { no_whitespace }
YieldExpr       <- (YieldHasValue SlotValue / KW_YIELD)                { ast_name: YieldExpr }
SpreadExpr      <- '...' SlotOperand                                   { ast_name: SpreadExpr }

Postfix         <- Postfix_Call / Postfix_Index / Postfix_Slice / Postfix_Member / Postfix_IncDec / Primary
Postfix_Call    <- SlotCallee '(' _ SlotArgs? _ ')'                    { ast_name: CallExpr }
SlotCallee      <- Postfix                                             { ast_name: slot_callee }
SlotArgs        <- ArgItem (_ ',' _ ArgItem)*                          { ast_name: slot_args }
ArgItem         <- NamedArgExpr / Expression
NamedArgExpr    <- SlotArgName _ ':' _ SlotValue                       { ast_name: NamedArgExpr }
SlotArgName     <- < Identifier / 'shell' ![a-zA-Z0-9_] >              { ast_name: slot_name }

Postfix_Index   <- SlotPostfixObj '[' _ SlotIndex _ ']'                { ast_name: IndexAccess }
Postfix_Slice   <- SlotPostfixObj '[' _ SlotSliceStart? ':' SlotSliceEnd? (':' SlotSliceStep?)? ']' { ast_name: SliceExpr }
SlotPostfixObj  <- Postfix                                             { ast_name: slot_object }
SlotSliceStart  <- Expression                                          { ast_name: slot_start }
SlotSliceEnd    <- Expression                                          { ast_name: slot_end }
SlotSliceStep   <- Expression                                          { ast_name: slot_step }

Postfix_Member  <- SlotPostfixObj '->' SlotMember                      { ast_name: MemberAccess }
Postfix_IncDec  <- SlotPostfixOperand SlotPostfixOp                    { ast_name: PostfixExpr }
SlotPostfixOperand <- Postfix                                          { ast_name: slot_operand }
SlotPostfixOp   <- < '++' / '--' >                                     { ast_name: slot_op }

PostfixAtom     <- Postfix

# =============================================================================
# Primary & Literals
# =============================================================================

Primary         <- LambdaExpr
                 / IfExpr
                 / ForExpr
                 / WhileExpr
                 / LoopExpr
                 / InCaseExpr
                 / ShellBlock
                 / ShellCmdExpr
                 / '(' _ Expression _ ')'
                 / TupleLiteral
                 / ListComprehension
                 / ListLiteral
                 / FrozenSetLiteral
                 / MapComprehension
                 / SetComprehension
                 / MapLiteral
                 / SetLiteral
                 / FStringExpr
                 / RawStringLiteral
                 / BytesLiteral
                 / StringLiteral
                 / ImaginaryLiteral
                 / FloatLiteral
                 / IntLiteral
                 / BoolLiteral
                 / NoneLiteral
                 / IdentifierNode

LambdaExpr      <- ( '(' _ SlotParams? _ ')' / SlotParams ) _ '=>' _ (BlockStart _ SlotBody _ BlockEnd / SlotValue) { ast_name: LambdaExpr }
IfExpr          <- KW_IF SlotCond _ ':' _ SlotValue (_ IfExprElif)* _ KW_ELSE _ ':' _ SlotElseValue { ast_name: IfExpr }
IfExprElif      <- KW_ELIF SlotCond _ ':' _ SlotValue                  { ast_name: slot_elif }
ForExpr         <- KW_FOR SlotVars _ KW_IN SlotIterables _ BlockStart _ SlotBody _ (KW_GIVE SlotDefault _)? BlockEnd { ast_name: ForExpr }
WhileExpr       <- KW_WHILE SlotCond _ BlockStart _ SlotBody _ (KW_GIVE SlotDefault _)? BlockEnd { ast_name: WhileExpr }
LoopExpr        <- KW_LOOP _ BlockStart _ SlotBody _ (KW_GIVE SlotDefault _)? BlockEnd { ast_name: LoopExpr }
SlotDefault     <- Expression                                          { ast_name: slot_default }

InCaseExpr      <- KW_INCASE SlotSubject _ BlockStart _ SlotExprClauses _ KW_ELSE _ ':' _ SlotElseValue _ BlockEnd { ast_name: InCaseExpr }
SlotExprClauses <- InCaseExprBranch+                                   { ast_name: slot_clauses }
InCaseExprBranch <- (InCaseIs / InCaseBelong / InCaseBind) (_ KW_IF SlotGuard)? _ ':' _ SlotValue _ { ast_name: slot_incase_expr_clause }

ShellBlock      <- KW_SHELL ('->' ShellMode)? _ ('(' _ SlotArgs? _ ')')? _ ShellBody { no_whitespace; ast_name: ShellBlock }
ShellBody       <- < '{' ~ShellBraces* '}' >                           { no_whitespace; ast_name: slot_body }
ShellBraces     <- ![{}] . / '{' ~ShellBraces* '}'
ShellMode       <- < Identifier >                                      { ast_name: slot_mode }
ShellCmdExpr    <- '$' < [^\n]* >                                      { no_whitespace; ast_name: ShellCmdExpr }

ListComprehension <- '[' _ SlotValue _ SlotCompClauses _ ']'           { ast_name: ListComprehension }
SetComprehension  <- '{' _ SlotValue _ SlotCompClauses _ '}'           { ast_name: SetComprehension }
MapComprehension  <- '{' _ SlotKey _ ':' _ SlotValue _ SlotCompClauses _ '}' { ast_name: MapComprehension }
SlotKey         <- Expression                                          { ast_name: slot_key }
SlotCompClauses <- CompClause+                                         { ast_name: slot_clauses }
CompClause      <- KW_FOR SlotVars _ KW_IN SlotCompIter (_ KW_IF SlotCond)? { ast_name: slot_comp_clause }
SlotCompIter    <- Expression                                          { ast_name: slot_iterable }

ListLiteral     <- '[' _ SlotElements? _ ']'                           { ast_name: ListLiteral }
TupleLiteral    <- '(' _ Expression _ ',' (_ Expression (_ ',' _ Expression)*)? _ ')' { ast_name: TupleLiteral }
FrozenSetLiteral <- '~{' _ SlotElements? _ '}'                         { ast_name: FrozenSetLiteral }
MapLiteral      <- '{' _ SlotEntries? _ '}'                            { ast_name: MapLiteral }
SetLiteral      <- '{' _ SlotElements _ '}'                            { ast_name: SetLiteral }
SlotElements    <- Expression (_ ',' _ Expression)* _ ','?             { ast_name: slot_elements }
SlotEntries     <- MapEntry (_ ',' _ MapEntry)* _ ','?                 { ast_name: slot_entries }
MapEntry        <- Expression _ ':' _ Expression

ArgList         <- ArgItem (_ ',' _ ArgItem)*

FStringExpr     <- 'f' < ( '"' ( '\\' . / [^"\\] )* '"' / "'" ( '\\' . / [^'\\] )* "'" ) > { no_whitespace; ast_name: FStringExpr }
RawStringLiteral <- 'r' < ( '"' [^"]* '"' / "'" [^']* "'" ) >          { no_whitespace; ast_name: RawStringLiteral }
BytesLiteral    <- 'b' < ( '"' ( '\\' . / [^"\\] )* '"' / "'" ( '\\' . / [^'\\] )* "'" ) > { no_whitespace; ast_name: BytesLiteral }
StringLiteral   <- < ( '"' ( '\\' . / [^"\\] )* '"' / "'" ( '\\' . / [^'\\] )* "'" ) > { no_whitespace; ast_name: StringLiteral }
StringLitRaw    <- < ( '"' ( '\\' . / [^"\\] )* '"' / "'" ( '\\' . / [^'\\] )* "'" ) > { no_whitespace }

ImaginaryLiteral <- < [0-9]+ ('.' [0-9]+)? 'i' > !IdentCont            { no_whitespace; ast_name: ImaginaryLiteral }
FloatLiteral     <- < [0-9]+ '.' [0-9]+ > !IdentCont                   { no_whitespace; ast_name: FloatLiteral }
IntLiteral       <- < [0-9]+ > !IdentCont                              { no_whitespace; ast_name: IntLiteral }

BoolLiteral     <- (BoolTrue / BoolFalse)                              { ast_name: BoolLiteral }
BoolTrue        <- KW_TRUE                                             { ast_name: slot_true }
BoolFalse       <- KW_FALSE                                            { ast_name: slot_false }
NoneLiteral     <- KW_NONE                                             { ast_name: NoneLiteral }

IdentifierNode  <- Identifier                                          { ast_name: Identifier }
Identifier      <- !(Keyword) < [a-zA-Z_][a-zA-Z0-9_]* >               { no_whitespace }

%whitespace     <- [ \t\r\n]*
)PEG";
            return grammar;
        }

        struct ComposedGrammar
        {
            std::string text;
            // Maps 1-based line number in `text` -> 1-based line number in user's .xesy (or 0 if built-in)
            std::vector<int> lineToUserLine;
        };

        /// Parse PEG grammar text into ordered rule blocks (ruleName -> full rule text)
        /// and record the starting source line of each rule block.
        inline void mergePegRulesInto(const std::string &pegText,
                                      std::vector<std::string> &order,
                                      std::map<std::string, std::string> &rules,
                                      std::map<std::string, int> *ruleUserLines = nullptr,
                                      int baseLineOffset = 0)
        {
            std::istringstream iss(pegText);
            std::string line;
            std::string currentRuleName;
            std::ostringstream currentRuleBody;
            int currentRuleLine = 0;
            int lineNum = 0;

            auto flushRule = [&]() {
                if (!currentRuleName.empty())
                {
                    if (rules.find(currentRuleName) == rules.end())
                        order.push_back(currentRuleName);
                    rules[currentRuleName] = currentRuleBody.str();
                    if (ruleUserLines)
                        (*ruleUserLines)[currentRuleName] = currentRuleLine;
                    currentRuleName.clear();
                    currentRuleBody.str("");
                    currentRuleBody.clear();
                }
            };

            while (std::getline(iss, line))
            {
                lineNum++;
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();

                size_t firstNonWs = line.find_first_not_of(" \t");
                if (firstNonWs == std::string::npos)
                {
                    if (!currentRuleName.empty())
                        currentRuleBody << "\n";
                    continue;
                }
                if (line[firstNonWs] == '#')
                    continue;

                bool isNewRule = false;
                std::string ruleName;
                if (firstNonWs == 0)
                {
                    auto arrowPos = line.find("<-");
                    if (arrowPos != std::string::npos)
                    {
                        std::string lhs = dialect::detail::trim(line.substr(0, arrowPos));
                        if (!lhs.empty() && lhs.find(' ') == std::string::npos && lhs.find('\t') == std::string::npos)
                        {
                            isNewRule = true;
                            ruleName = lhs;
                        }
                    }
                }

                if (isNewRule)
                {
                    flushRule();
                    currentRuleName = ruleName;
                    currentRuleLine = (baseLineOffset > 0) ? (baseLineOffset + lineNum - 1) : 0;
                    currentRuleBody << line << "\n";
                }
                else if (!currentRuleName.empty())
                {
                    currentRuleBody << line << "\n";
                }
            }
            flushRule();
        }

        /// Compose a deduplicated cpp-peglib grammar string from a resolved XesyConfig.
        inline ComposedGrammar composePegGrammarWithMap(const dialect::XesyConfig &cfg)
        {
            std::vector<std::string> order;
            std::map<std::string, std::string> rules;
            std::map<std::string, int> ruleUserLines;

            // 1. Base Xell grammar (if inherits != "none")
            if (cfg.meta.inherits != "none")
            {
                mergePegRulesInto(defaultGrammarBody(), order, rules, &ruleUserLines, 0);
            }

            // 2. Keyword terminals (default + [KeyWords] overrides, properly escaped & boundary-checked)
            std::map<std::string, std::string> kwWords;
            for (const auto &[canonical, ruleName] : keywordRuleNames())
                kwWords[ruleName] = canonical;
            for (const auto &[canonical, custom] : cfg.keywords)
            {
                auto it = keywordRuleNames().find(canonical);
                if (it != keywordRuleNames().end() && !custom.empty())
                    kwWords[it->second] = custom;
            }

            std::ostringstream kwSection;
            std::vector<std::string> allRuleNames;
            for (const auto &[ruleName, word] : kwWords)
            {
                std::string esc = escapePegSingleQuoted(word);
                if (endsWithIdentChar(word))
                    kwSection << ruleName << " <- '" << esc << "' !IdentCont { no_whitespace }\n";
                else
                    kwSection << ruleName << " <- '" << esc << "' { no_whitespace }\n";
                allRuleNames.push_back(ruleName);
            }
            kwSection << "Keyword <- ";
            for (size_t i = 0; i < allRuleNames.size(); ++i)
            {
                if (i > 0)
                    kwSection << " / ";
                kwSection << allRuleNames[i];
            }
            kwSection << "\n";
            mergePegRulesInto(kwSection.str(), order, rules, &ruleUserLines, 0);

            // 3. Layout overrides (brace & indent fix BlockStart/BlockEnd + IfStmt/TryCatchStmt/InCaseStmt branch delimiters)
            if (cfg.meta.layout == "brace")
            {
                const char *braceRules =
                    "BlockStart <- '{'\n"
                    "BlockEnd   <- '}'\n"
                    "ElifBranch <- KW_ELIF SlotCond _ BlockStart _ SlotBody _ BlockEnd _ { ast_name: slot_elif }\n"
                    "IfStmt     <- KW_IF SlotCond _ BlockStart _ SlotBody _ BlockEnd (_ ElifBranch)* (_ KW_ELSE _ BlockStart _ SlotElseBody _ BlockEnd)? { ast_name: IfStmt }\n"
                    "TryCatchStmt <- KW_TRY _ BlockStart _ SlotBody _ BlockEnd _ SlotCatches (_ KW_FINALLY _ BlockStart _ SlotFinally _ BlockEnd)? { ast_name: TryCatchStmt }\n"
                    "CatchClause  <- KW_CATCH SlotName (_ KW_BELONG SlotCatchTypes)? _ BlockStart _ SlotBody _ BlockEnd _ { ast_name: slot_catch_clause }\n"
                    "InCaseStmt <- KW_INCASE SlotSubject _ BlockStart _ SlotClauses (_ KW_ELSE _ BlockStart _ SlotElseBody _ BlockEnd)? _ BlockEnd { ast_name: InCaseStmt }\n"
                    "InCaseBranch <- (InCaseIs / InCaseBelong / InCaseBind) (_ KW_IF SlotGuard)? _ BlockStart _ SlotBody _ BlockEnd _ { ast_name: slot_incase_clause }\n";
                mergePegRulesInto(braceRules, order, rules, &ruleUserLines, 0);
            }
            else if (cfg.meta.layout == "indent")
            {
                const char *indentRules =
                    "BlockStart <- ':' HS LineComment? '\\r'? '\\n' ([ \\t]* LineComment? '\\r'? '\\n')* '\\x1E' { no_whitespace }\n"
                    "BlockEnd   <- '\\x1F'\n"
                    "ElifBranch <- KW_ELIF SlotCond _ BlockStart _ SlotBody _ BlockEnd _ { ast_name: slot_elif }\n"
                    "IfStmt     <- KW_IF SlotCond _ BlockStart _ SlotBody _ BlockEnd (_ ElifBranch)* (_ KW_ELSE _ BlockStart _ SlotElseBody _ BlockEnd)? { ast_name: IfStmt }\n"
                    "TryCatchStmt <- KW_TRY _ BlockStart _ SlotBody _ BlockEnd _ SlotCatches (_ KW_FINALLY _ BlockStart _ SlotFinally _ BlockEnd)? { ast_name: TryCatchStmt }\n"
                    "CatchClause  <- KW_CATCH SlotName (_ KW_BELONG SlotCatchTypes)? _ BlockStart _ SlotBody _ BlockEnd _ { ast_name: slot_catch_clause }\n"
                    "InCaseStmt <- KW_INCASE SlotSubject _ BlockStart _ SlotClauses (_ KW_ELSE _ BlockStart _ SlotElseBody _ BlockEnd)? _ BlockEnd { ast_name: InCaseStmt }\n"
                    "InCaseBranch <- (InCaseIs / InCaseBelong / InCaseBind) (_ KW_IF SlotGuard)? _ BlockStart _ SlotBody _ BlockEnd _ { ast_name: slot_incase_clause }\n";
                mergePegRulesInto(indentRules, order, rules, &ruleUserLines, 0);
            }

            // 4. User [PEG] rules (override matching rules or add new ones, tracking .xesy line numbers)
            if (!cfg.pegRules.empty())
            {
                mergePegRulesInto(cfg.pegRules, order, rules, &ruleUserLines, cfg.pegStartLine);
            }

            // 5. Emit deduplicated grammar and build line mapping
            ComposedGrammar out;
            out.lineToUserLine.push_back(0); // 0-index unused
            std::ostringstream full;
            for (const auto &name : order)
            {
                const std::string &rText = rules[name];
                int userLine = ruleUserLines[name];
                int subLine = 0;
                for (char c : rText)
                {
                    if (c == '\n')
                    {
                        out.lineToUserLine.push_back(userLine > 0 ? (userLine + subLine) : 0);
                        subLine++;
                    }
                }
                full << rText;
            }
            out.text = full.str();
            return out;
        }

        inline std::string composePegGrammar(const dialect::XesyConfig &cfg)
        {
            return composePegGrammarWithMap(cfg).text;
        }

    } // namespace peg_frontend
} // namespace xell
