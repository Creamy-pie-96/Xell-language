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
#include <functional>
#include <set>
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
                {"shell", "KW_SHELL"},
                {"of", "KW_OF"},
                {"get", "KW_GET"},
                {"set", "KW_SET"},
            };
            return map;
        }

        /// A dialect-renamable operator: its generated OP_* rule and the default
        /// PEG body (the canonical spelling plus the lookahead that keeps it
        /// from matching a longer default operator).
        struct OperatorRule
        {
            const char *rule;
            const char *defaultBody;
        };

        /// Canonical operator symbol -> OP_* rule, for [Operators] in .xesy.
        /// Compound assignment (`+=` ...), module paths (`a->b` in bring /
        /// requires) and the return-type arrow keep their canonical spelling.
        inline const std::map<std::string, OperatorRule> &operatorRuleNames()
        {
            static const std::map<std::string, OperatorRule> map = {
                {"||", {"OP_SHELL_OR", "'||'"}},
                {"&&", {"OP_SHELL_AND", "'&&'"}},
                {"|>", {"OP_PIPE", "'|>'"}},
                {"|", {"OP_BIT_OR", "'|' ![|>=]"}},
                {"^", {"OP_BIT_XOR", "'^' !'='"}},
                {"&", {"OP_BIT_AND", "'&' ![&=]"}},
                {"==", {"OP_EQ", "'=='"}},
                {"!=", {"OP_NE", "'!='"}},
                {">=", {"OP_GE", "'>='"}},
                {"<=", {"OP_LE", "'<='"}},
                {">", {"OP_GT", "'>' ![>=]"}},
                {"<", {"OP_LT", "'<' ![<=]"}},
                {"<<", {"OP_SHL", "'<<' !'='"}},
                {">>", {"OP_SHR", "'>>' !'='"}},
                {"+", {"OP_ADD", "'+' ![+=]"}},
                {"-", {"OP_SUB", "'-' ![-=>]"}},
                {"*", {"OP_MUL", "'*' ![*=]"}},
                {"/", {"OP_DIV", "'/' !'='"}},
                {"%", {"OP_MOD", "'%' !'='"}},
                {"**", {"OP_POW", "'**' !'='"}},
                {"!", {"OP_BANG", "'!' !'='"}},
                {"~", {"OP_TILDE", "'~'"}},
                {"++", {"OP_INC", "'++'"}},
                {"--", {"OP_DEC", "'--'"}},
                {"=>", {"OP_LAMBDA", "'=>'"}},
                {"->", {"OP_ARROW", "'->'"}},
            };
            return map;
        }

        /// OP_* rule name -> canonical operator symbol.
        inline const std::map<std::string, std::string> &operatorCanonicalByRule()
        {
            static const std::map<std::string, std::string> map = []
            {
                std::map<std::string, std::string> m;
                for (const auto &[canonical, r] : operatorRuleNames())
                    m[r.rule] = canonical;
                return m;
            }();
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

        /// KW_* rules that a dialect can rename but that are not reserved:
        /// they are excluded from the `Keyword` alternation.
        inline bool isContextualKeywordRule(const std::string &ruleName)
        {
            return ruleName == "KW_GET" || ruleName == "KW_SET";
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

# Whitespace & Comments
#   %whitespace (auto-skipped after literals/tokens) is HS: horizontal space and
#   --> ... <-- block comments only. A newline is skipped only where a rule says
#   `_`, so at statement level a newline ends the expression (legacy NEWLINE
#   token semantics), while inside ( ) [ ] { } the bracket variants of the
#   expression rules (generated `*_B` copies, OpWs -> _) let operands, operators
#   and postfix operators continue across lines.
_               <- ( [ \t\r\n]+ / LineComment / BlockComment )*
HS              <- ( [ \t\r]+ / BlockComment )*
OpWs            <- HS
LineComment     <- '#' [^\n]*
BlockComment    <- '-->' ( !'<--' . )* '<--'
IdentCont       <- [a-zA-Z0-9_]
# `.` is an optional inline statement terminator (D1): `x = y. print(x).`
# Calls always need `(...)`: `print "x"` is two expression statements.
StmtTerm        <- HS '.' !'.'
# Where an optional value of give/break/throw/yield is absent.
ValueEnd        <- HS ( '.' !'.' / '\r'? '\n' / LineComment / !. / ';' / BlockEnd / [})\],] )

# Block delimiters (default Xell `: ... ;` — overridable for brace/indent)
BlockStart      <- ':'
BlockEnd        <- ';'

# =============================================================================
# Statements
# =============================================================================

Statement       <- DebugStmt StmtTerm?
                 / BlockStatement
                 / SimpleStatement StmtTerm?

# Statements that end with their own block end (no terminator needed)
BlockStatement  <- ExportDecl
                 / ModuleDef
                 / DecoratedLoopStmt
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
                 / TryCatchStmt
                 / InCaseStmt
                 / LetStmt

SimpleStatement <- DecoratedBringStmt
                 / DoWhileStmt
                 / ThrowStmt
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
SlotDecl        <- (ModuleDef / DecoratedFnDef / DecoratedClassDef / FnDef / StructDef / ClassDef / InterfaceDef / EnumDef / (ImmutableBinding / Assignment) StmtTerm?) { ast_name: slot_decl }

ModuleDef       <- KW_MODULE SlotName _ BlockStart _ (SlotRequires _)* SlotBody _ BlockEnd { ast_name: ModuleDef }
SlotRequires    <- KW_REQUIRES _ (SlotReqItems / SlotReqMod)           { ast_name: slot_requires }
SlotReqMod      <- < Identifier (_ ',' _ Identifier)* >                { ast_name: slot_req_mods }
SlotReqItems    <- SlotReqItemList _ KW_OF _ SlotReqModPath            { ast_name: slot_req_items }
SlotReqItemList <- < Identifier (_ ',' _ Identifier)* >                { ast_name: slot_req_item_list }
SlotReqModPath  <- < Identifier ('->' Identifier)* >                  { ast_name: slot_req_mod_path }

DecoratedFnDef    <- SlotDecorators SlotFn                             { ast_name: DecoratedFnDef }
DecoratedClassDef <- SlotDecorators SlotClass                          { ast_name: DecoratedClassDef }
SlotDecorators    <- (DecoratorItem _)+                                { ast_name: slot_decorators }
DecoratorItem     <- '@' (DecorImmutable / DecorName)                  { ast_name: slot_decorator }
DecorImmutable    <- KW_IMMUTABLE                                      { ast_name: kw_immutable }
DecorName         <- < Identifier >

# @safe_loop / @safe_loop N / @safe_loop(max_iterations=N) before `loop` (D24)
DecoratedLoopStmt <- SlotLoopDecorators _ SlotLoop                     { ast_name: DecoratedLoopStmt }
SlotLoopDecorators <- SafeLoopDecor (_ SafeLoopDecor)*                 { ast_name: slot_decorators }
SafeLoopDecor     <- ~AtSafeLoop (HS SafeLoopArg)?
SafeLoopArg       <- '(' _ (~WordMaxIter _ ('=' / ':') _)? SlotMaxIter _ ')' / SlotMaxIter
SlotMaxIter       <- < [0-9]+ > !IdentCont                             { no_whitespace; ast_name: slot_max_iter }
SlotLoop          <- LoopStmt                                          { ast_name: slot_loop }

# @eager bring ...
DecoratedBringStmt <- ~AtEager _ SlotBring                  { ast_name: DecoratedBringStmt }
SlotBring         <- BringStmt                                         { ast_name: slot_bring }
SlotFn            <- FnDef                                             { ast_name: slot_fn }
SlotClass         <- ClassDef                                          { ast_name: slot_class }

FnDef           <- (SlotAsync _)? KW_FN SlotName '(' _ SlotParams? _ ')' (_ '->' _ SlotReturnType)? _ BlockStart _ SlotBody _ BlockEnd { ast_name: FnDef }
SlotAsync       <- KW_ASYNC                                            { ast_name: slot_async }
SlotParams      <- ParamItem (_ ',' _ ParamItem)* (_ ',')?             { ast_name: slot_params }
# `name`, `name: Type`, or legacy `Type(name)` (type-overloaded functions)
ParamItem       <- (SlotParamVar / (ParamTypeWrap / SlotParamName (_ ':' _ SlotParamType)?) (_ '=' _ SlotValueB)?) { ast_name: param_item }
ParamTypeWrap   <- SlotParamType '(' _ SlotParamName _ ')'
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

GiveStmt        <- KW_GIVE (!ValueEnd SlotValue)?                      { ast_name: GiveStmt }
BreakStmt       <- KW_BREAK (!ValueEnd SlotValue)?                     { ast_name: BreakStmt }
ContinueStmt    <- KW_CONTINUE                                         { ast_name: ContinueStmt }

TryCatchStmt    <- KW_TRY _ BlockStart _ SlotBody _ (SlotCatches FinallyClause? / FinallyClause) BlockEnd { ast_name: TryCatchStmt }
FinallyClause   <- KW_FINALLY _ BlockStart _ SlotFinally _
SlotCatches     <- CatchClause (_ CatchClause)*                        { ast_name: slot_catches }
CatchClause     <- KW_CATCH SlotName (_ KW_BELONG SlotCatchTypes)? _ BlockStart _ SlotBody _ { ast_name: slot_catch_clause }
SlotCatchTypes  <- CatchTypeItem (_ KW_OR _ CatchTypeItem)*            { ast_name: slot_types }
CatchTypeItem   <- < Identifier >                                      { ast_name: slot_catch_type }
SlotFinally     <- (Statement (_ Statement)*)?                         { ast_name: slot_finally }
ThrowStmt       <- KW_THROW (!ValueEnd SlotValue)?                     { ast_name: ThrowStmt }

InCaseStmt      <- KW_INCASE SlotSubject _ BlockStart _ SlotClauses (_ KW_ELSE _ BlockStart _ SlotElseBody _ BlockEnd)? _ BlockEnd { ast_name: InCaseStmt }
SlotSubject     <- Expression                                          { ast_name: slot_subject }
SlotClauses     <- InCaseBranch+                                       { ast_name: slot_clauses }
InCaseBranch    <- (InCaseIs / InCaseBelong / InCaseBind) (_ KW_IF SlotGuard)? _ BlockStart _ SlotBody _ BlockEnd _ { ast_name: slot_incase_clause }
InCaseIs        <- KW_IS InCaseVals                                    { ast_name: slot_kind_is }
# Each value is an and-level expression; `or` separates values (legacy parseLogicalAnd)
InCaseVals      <- LogicalAnd (_ KW_OR _ LogicalAnd)*                 { ast_name: slot_values }
InCaseBelong    <- KW_BELONG (SlotTypeNone / SlotParamType)            { ast_name: slot_kind_belong }
SlotTypeNone    <- KW_NONE                                             { ast_name: slot_type_none }
InCaseBind      <- KW_BIND SlotName                                    { ast_name: slot_kind_bind }
SlotGuard       <- Expression                                          { ast_name: slot_guard }

LetStmt         <- KW_LET SlotBindings _ BlockStart _ SlotBody _ BlockEnd { ast_name: LetStmt }
SlotBindings    <- LetPair (_ ',' _ LetPair)*                          { ast_name: slot_bindings }
LetPair         <- SlotExpr _ KW_BE _ SlotName                         { ast_name: slot_let_pair }

BringStmt       <- (KW_BRING SlotParts (HS KW_FROM HS SlotFrom)? / KW_FROM HS SlotFrom HS KW_BRING SlotParts) (HS KW_AS HS SlotAliases)? { ast_name: BringStmt }
SlotParts       <- BringPart (HS KW_AND HS BringPart)*                 { ast_name: slot_parts }
BringPart       <- ('*' / SlotBringItems) (HS KW_OF HS SlotBringModPath)? (HS KW_FROM HS SlotBringFile)? { ast_name: slot_bring_part }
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
InterfaceSigs   <- (InterfaceSig / NoneMember) (_ (InterfaceSig / NoneMember))* { ast_name: slot_members }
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
                 / NoneMember
# `none` alone: a no-op member, so an otherwise empty body can be written out
# (the indent layout cannot express an empty block). Lowers to nothing.
NoneMember      <- KW_NONE (HS '.' !'.')?                              { ast_name: slot_none_member }
# A section runs until the next `private:` / `protected:` / `public:` header.
AccessSection   <- (AccessPriv / AccessProt / AccessPub) _ ':' _ (SectionMember _)* { ast_name: slot_access_section }
SectionMember   <- PropertyDef / ClassMethodDef / ClassFieldDef / NoneMember
AccessPriv      <- KW_PRIVATE                                          { ast_name: slot_access_private }
AccessProt      <- KW_PROTECTED                                        { ast_name: slot_access_protected }
AccessPub       <- KW_PUBLIC                                           { ast_name: slot_access_public }
ClassMethodDef  <- (SlotStatic _)? (SlotAbstract _)? (AbstractSig / FnDef) { ast_name: slot_class_method }
# Abstract method: signature only, `fn name(params) ;` (legacy, abstract classes)
AbstractSig     <- KW_FN SlotName '(' _ SlotParams? _ ')' _ ';'        { ast_name: slot_abstract_sig }
SlotStatic      <- KW_STATIC                                           { ast_name: slot_static }
SlotAbstract    <- KW_ABSTRACT                                         { ast_name: slot_abstract }
ClassFieldDef   <- (SlotStatic _)? SlotName HS '=' !'=' _ SlotValue (HS '.' !'.')? { ast_name: slot_class_field }
PropertyDef     <- (PropertyGet / PropertySet)                         { ast_name: slot_property }
PropertyGet     <- KW_GET SlotName '(' _ SlotParams? _ ')' _ BlockStart _ SlotBody _ BlockEnd { ast_name: slot_prop_get }
PropertySet     <- KW_SET SlotName '(' _ SlotParams? _ ')' _ BlockStart _ SlotBody _ BlockEnd { ast_name: slot_prop_set }

ImmutableBinding <- KW_IMMUTABLE SlotName _ '=' _ SlotValue            { ast_name: ImmutableBinding }

# Assignment targets (lookahead prevents greedy consumption of final ->member or [index])
AssignChain     <- AssignChainBase (HS AssignChainStep)*
AssignChainBase <- Primary
AssignChainStep <- !(OP_ARROW Identifier HS SlotAssignOp / '[' _ Expression_B _ ']' HS SlotAssignOp)
                   ( AssignStepCall / AssignStepIndex / AssignStepMember )
AssignStepCall  <- '(' _ SlotArgs? _ ')'                               { ast_name: slot_step_call }
AssignStepIndex <- '[' _ SlotIndex _ ']'                               { ast_name: slot_step_index }
AssignStepMember <- OP_ARROW SlotMember                                  { ast_name: slot_step_member }
MemberAssignment <- SlotAssignTarget HS OP_ARROW SlotMember HS SlotAssignOp _ SlotValue { ast_name: MemberAssignment }
IndexAssignment  <- SlotAssignTarget HS '[' _ SlotIndex _ ']' HS SlotAssignOp _ SlotValue { ast_name: IndexAssignment }
SlotAssignTarget <- AssignChain                                        { ast_name: slot_object }
SlotAssignOp    <- < ('**' / '<<' / '>>' / '+' / '-' / '*' / '/' / '%' / '&' / '|' / '^')? '=' !'=' > { ast_name: slot_op }

DestructuringAssignment <- SlotPattern HS '=' !'=' _ SlotValue        { ast_name: DestructuringAssignment }
SlotPattern     <- ( DestructList / DestructMap / DestructTuple )      { ast_name: slot_pattern }
DestructList    <- '[' _ DestructItem (_ ',' _ DestructItem)* _ ']'    { ast_name: slot_destruct_list }
DestructMap     <- '{' _ DestructMapItem (_ ',' _ DestructMapItem)* _ '}' { ast_name: slot_destruct_map }
DestructTuple   <- DestructItem (HS ',' HS DestructItem)+              { ast_name: slot_destruct_tuple }
DestructItem    <- DestructRest / DestructList / DestructMap / DestructName
DestructRest    <- '...' < Identifier >                                { ast_name: slot_destruct_rest }
DestructName    <- < Identifier >                                      { ast_name: slot_destruct_name }
DestructMapItem <- (SlotDestructKey _ ':' _ DestructItem / SlotName)  { ast_name: slot_destruct_map_item }
SlotDestructKey <- Expression_B                                        { ast_name: slot_key }

Assignment      <- SlotName HS SlotAssignOp _ SlotValue                { ast_name: Assignment }

DebugStmt       <- DebugToggleStmt / DebugSampleStmt / BreakpointStmt / WatchStmt / CheckpointStmt / TrackStmt / ProfileStmt / LogStmt
# Directives skip newlines between their parts (legacy skipNewlines), except
# @track / @notrack, whose clauses must stay on the directive's line.
DebugToggleStmt <- ~AtDebug _ < ('on' / 'off') !IdentCont >            { ast_name: DebugToggleStmt }
DebugSampleStmt <- ~AtDebug _ ~WordSample _ SlotValue                  { ast_name: DebugSampleStmt }
BreakpointStmt  <- ~AtBreakpoint ( _ '(' _ SlotBpName? _ ')' (_ KW_IF? _ ~WordWhen _ SlotCond)?
                                 / _ SlotBpPause (_ IntLiteral)?
                                 / !(_ '(') ) { ast_name: BreakpointStmt }
SlotBpName      <- StringLitRaw                                        { ast_name: slot_name }
SlotBpPause     <- 'pause' !IdentCont                                  { no_whitespace; ast_name: slot_bp_pause }
WatchStmt       <- ~AtWatch _ '(' _ StringLitRaw _ ')'                 { ast_name: WatchStmt }
CheckpointStmt  <- ~AtCheckpoint _ '(' _ StringLitRaw _ ')'           { ast_name: CheckpointStmt }
TrackStmt       <- (TrackNotrack / ~AtTrack) (HS TrackClause)* { ast_name: TrackStmt }
TrackNotrack    <- '@notrack' !IdentCont                               { no_whitespace; ast_name: slot_notrack }
TrackClause     <- TrackVars / TrackFns / TrackClasses / TrackObjs / TrackCat
TrackVars       <- 'var' '(' _ < Identifier (_ ',' _ Identifier)* > _ ')'   { ast_name: slot_track_vars }
TrackFns        <- 'fn' '(' _ < Identifier (_ ',' _ Identifier)* > _ ')'    { ast_name: slot_track_fns }
TrackClasses    <- 'class' '(' _ < Identifier (_ ',' _ Identifier)* > _ ')' { ast_name: slot_track_classes }
TrackObjs       <- 'obj' '(' _ < Identifier (_ ',' _ Identifier)* > _ ')'   { ast_name: slot_track_objs }
TrackCat        <- < 'loop' / 'conditions' / 'scope' / 'perf' / Identifier > { ast_name: slot_track_cat }
ProfileStmt     <- ~AtProfile (_ KW_FN _ SlotName)?                    { ast_name: ProfileStmt }
LogStmt         <- ~AtLog (_ ~WordWhen _ SlotCond)? _ SlotLogMsg      { ast_name: LogStmt }
SlotLogMsg      <- StringLitRaw                                        { ast_name: slot_value }

ExprStmt        <- SlotExpr                                            { ast_name: ExprStmt }

# Directive words (whole-word, no trailing whitespace skip before the check)
AtDebug         <- '@debug' !IdentCont { no_whitespace }
AtBreakpoint    <- '@breakpoint' !IdentCont { no_whitespace }
AtWatch         <- '@watch' !IdentCont { no_whitespace }
AtCheckpoint    <- '@checkpoint' !IdentCont { no_whitespace }
AtTrack         <- '@track' !IdentCont { no_whitespace }
AtProfile       <- '@profile' !IdentCont { no_whitespace }
AtLog           <- '@log' !IdentCont { no_whitespace }
AtSafeLoop      <- '@safe_loop' !IdentCont { no_whitespace }
AtEager         <- '@eager' !IdentCont { no_whitespace }
WordMaxIter     <- 'max_iterations' !IdentCont { no_whitespace }
WordSample      <- 'sample' !IdentCont { no_whitespace }
WordWhen        <- 'when' !IdentCont { no_whitespace }

# =============================================================================
# Semantic Slot Wrappers (Order-Independent Extraction)
# =============================================================================
# *B slots: the same tags, for expressions inside brackets (newline-tolerant)
SlotValueB      <- Expression_B                                        { ast_name: slot_value }
SlotKeyB        <- Expression_B                                        { ast_name: slot_key }
SlotCondB       <- Expression_B                                        { ast_name: slot_cond }
SlotElseValue   <- Expression                                          { ast_name: slot_else_value }

SlotCond        <- Expression                                          { ast_name: slot_cond }
SlotBody        <- (Statement (_ Statement)*)?                         { ast_name: slot_body }
# Body of a loop *expression*: a statement-level `give` starts its default value
SlotLoopExprBody <- (!KW_GIVE Statement (_ !KW_GIVE Statement)*)?      { ast_name: slot_body }
SlotElseBody    <- (Statement (_ Statement)*)?                         { ast_name: slot_else_body }
SlotName        <- < Identifier >                                      { ast_name: slot_name }
SlotValue       <- Expression                                          { ast_name: slot_value }
SlotExpr        <- Expression                                          { ast_name: slot_expr }
SlotObject      <- PostfixAtom                                         { ast_name: slot_object }
SlotIndex       <- Expression_B                                        { ast_name: slot_index }
SlotMember      <- < Identifier >                                      { ast_name: slot_member }

# =============================================================================
# Expressions (Precedence Hierarchy + Left Recursion)
# =============================================================================

# @bracket-variants-begin
# Every rule from here to @bracket-variants-end also exists as `<Name>_B`
# (generated by composePegGrammarWithMap): references to rules of this block
# get the _B suffix and OpWs becomes `_`. Operator leaves are OpSym* / OpKw*
# rules so an operator slot never becomes a token rule (which would drop the
# kw_* tags the lowerer reads).
Expression      <- TernaryExpr / ShellOr

TernaryExpr     <- SlotTernValue ~OpWs KW_IF SlotTernCond ~OpWs KW_ELSE SlotTernElse { ast_name: TernaryExpr }
SlotTernValue   <- ShellOr                                             { ast_name: slot_value }
SlotTernCond    <- ShellOr                                             { ast_name: slot_cond }
SlotTernElse    <- Expression                                          { ast_name: slot_else_value }

ShellOr         <- ShellOr_Bin / ShellAnd
ShellOr_Bin     <- SlotShellOrLhs SlotShellOrOp SlotShellAndRhs        { ast_name: BinaryExpr }
SlotShellOrLhs  <- ShellOr                                             { ast_name: slot_lhs }
SlotShellOrOp   <- ~OpWs OpSymShellOr ~OpWs                            { ast_name: slot_op }
SlotShellAndRhs <- ShellAnd                                            { ast_name: slot_rhs }

ShellAnd        <- ShellAnd_Bin / PipeExpr
ShellAnd_Bin    <- SlotShellAndLhs SlotShellAndOp SlotPipeRhs          { ast_name: BinaryExpr }
SlotShellAndLhs <- ShellAnd                                            { ast_name: slot_lhs }
SlotShellAndOp  <- ~OpWs OpSymShellAnd ~OpWs                           { ast_name: slot_op }
SlotPipeRhs     <- PipeExpr                                            { ast_name: slot_rhs }

PipeExpr        <- Pipe_Bin / LogicalOr
Pipe_Bin        <- SlotPipeLhs SlotPipeOp SlotLogOrRhs                 { ast_name: BinaryExpr }
SlotPipeLhs     <- PipeExpr                                            { ast_name: slot_lhs }
SlotPipeOp      <- ~OpWs OpSymPipe ~OpWs                               { ast_name: slot_op }
SlotLogOrRhs    <- LogicalOr                                           { ast_name: slot_rhs }

LogicalOr       <- LogicalOr_Bin / LogicalAnd
LogicalOr_Bin   <- SlotLogOrLhs SlotLogOrOp SlotLogAndRhs              { ast_name: BinaryExpr }
SlotLogOrLhs    <- LogicalOr                                           { ast_name: slot_lhs }
SlotLogOrOp     <- ~OpWs OpKwOr ~OpWs                                  { ast_name: slot_op }
SlotLogAndRhs   <- LogicalAnd                                          { ast_name: slot_rhs }

LogicalAnd      <- LogicalAnd_Bin / BitwiseOr
LogicalAnd_Bin  <- SlotLogAndLhs SlotLogAndOp SlotBitOrRhs             { ast_name: BinaryExpr }
SlotLogAndLhs   <- LogicalAnd                                          { ast_name: slot_lhs }
SlotLogAndOp    <- ~OpWs OpKwAnd ~OpWs                                 { ast_name: slot_op }
SlotBitOrRhs    <- BitwiseOr                                           { ast_name: slot_rhs }

BitwiseOr       <- BitwiseOr_Bin / BitwiseXor
BitwiseOr_Bin   <- SlotBitOrLhs SlotBitOrOp SlotBitXorRhs              { ast_name: BinaryExpr }
SlotBitOrLhs    <- BitwiseOr                                           { ast_name: slot_lhs }
SlotBitOrOp     <- ~OpWs OpSymBitOr ~OpWs                              { ast_name: slot_op }
SlotBitXorRhs   <- BitwiseXor                                          { ast_name: slot_rhs }

BitwiseXor      <- BitwiseXor_Bin / BitwiseAnd
BitwiseXor_Bin  <- SlotBitXorLhs SlotBitXorOp SlotBitAndRhs            { ast_name: BinaryExpr }
SlotBitXorLhs   <- BitwiseXor                                          { ast_name: slot_lhs }
SlotBitXorOp    <- ~OpWs OpSymBitXor ~OpWs                             { ast_name: slot_op }
SlotBitAndRhs   <- BitwiseAnd                                          { ast_name: slot_rhs }

BitwiseAnd      <- BitwiseAnd_Bin / Equality
BitwiseAnd_Bin  <- SlotBitAndLhs SlotBitAndOp SlotEqRhs                { ast_name: BinaryExpr }
SlotBitAndLhs   <- BitwiseAnd                                          { ast_name: slot_lhs }
SlotBitAndOp    <- ~OpWs OpSymBitAnd ~OpWs                             { ast_name: slot_op }
SlotEqRhs       <- Equality                                            { ast_name: slot_rhs }

Equality        <- Equality_Belong / Equality_Bin / Comparison
Equality_Belong <- SlotEqLhs SlotBelongOp SlotBelongRhs                { ast_name: BinaryExpr }
SlotBelongOp    <- ~OpWs (OpKwNotBelong / OpKwBelong) ~OpWs            { ast_name: slot_op }
SlotBelongRhs   <- < Identifier >                                      { ast_name: slot_rhs }
Equality_Bin    <- SlotEqLhs SlotEqOp SlotCompRhs                      { ast_name: BinaryExpr }
SlotEqLhs       <- Equality                                            { ast_name: slot_lhs }
SlotEqOp        <- ~OpWs (OpKwIsNot / OpKwIs / OpKwNotIn / OpKwIn / OpSymEq) ~OpWs { ast_name: slot_op }
SlotCompRhs     <- Comparison                                          { ast_name: slot_rhs }

Comparison      <- Comparison_Chain / Shift
Comparison_Chain <- SlotCmpFirst (SlotCmpOp SlotCmpNext)+              { ast_name: ChainedComparisonExpr }
SlotCmpFirst    <- Shift                                               { ast_name: slot_lhs }
SlotCmpNext     <- Shift                                               { ast_name: slot_rhs }
SlotCmpOp       <- ~OpWs OpSymCmp ~OpWs                                { ast_name: slot_op }

Shift           <- Shift_Bin / Addition
Shift_Bin       <- SlotShiftLhs SlotShiftOp SlotAddRhs                 { ast_name: BinaryExpr }
SlotShiftLhs    <- Shift                                               { ast_name: slot_lhs }
SlotShiftOp     <- ~OpWs OpSymShift ~OpWs                              { ast_name: slot_op }
SlotAddRhs      <- Addition                                            { ast_name: slot_rhs }

Addition        <- Addition_Bin / Multiplication
Addition_Bin    <- SlotAddLhs SlotAddOp SlotMulRhs                     { ast_name: BinaryExpr }
SlotAddLhs      <- Addition                                            { ast_name: slot_lhs }
SlotAddOp       <- ~OpWs OpSymAdd ~OpWs                                { ast_name: slot_op }
SlotMulRhs      <- Multiplication                                      { ast_name: slot_rhs }

Multiplication  <- Multiplication_Bin / Exponentiation
Multiplication_Bin <- SlotMulLhs SlotMulOp SlotExpRhs                  { ast_name: BinaryExpr }
SlotMulLhs      <- Multiplication                                      { ast_name: slot_lhs }
SlotMulOp       <- ~OpWs OpSymMul ~OpWs                                { ast_name: slot_op }
SlotExpRhs      <- Exponentiation                                      { ast_name: slot_rhs }

Exponentiation  <- Exp_Bin / Unary
Exp_Bin         <- SlotExpLhs SlotExpOp SlotExpRight                   { ast_name: BinaryExpr }
SlotExpLhs      <- Unary                                               { ast_name: slot_lhs }
SlotExpOp       <- ~OpWs OpSymExp ~OpWs                                { ast_name: slot_op }
SlotExpRight    <- Exponentiation                                      { ast_name: slot_rhs }

Unary           <- Unary_Op / AwaitExpr / YieldExpr / SpreadExpr / Postfix
Unary_Op        <- SlotUnaryOp SlotOperand                             { ast_name: UnaryExpr }
SlotUnaryOp     <- (OpKwNot / OpSymUnary)                              { ast_name: slot_op }
SlotOperand     <- Unary                                               { ast_name: slot_operand }

AwaitExpr       <- KW_AWAIT SlotOperand                                { ast_name: AwaitExpr }
YieldExpr       <- KW_YIELD (!ValueEnd SlotYieldValue)?                { ast_name: YieldExpr }
SlotYieldValue  <- Expression                                          { ast_name: slot_value }
SpreadExpr      <- '...' SlotOperand                                   { ast_name: SpreadExpr }

Postfix         <- Postfix_Of / Postfix_Call / Postfix_Index / Postfix_Slice / Postfix_Member / Postfix_IncDec / Primary
# `name of obj` is `obj->name` (legacy); `val of inner of o` nests to the right
Postfix_Of      <- SlotMember ~OpWs KW_OF ~OpWs SlotOfObject           { ast_name: MemberAccess }
SlotOfObject    <- Unary                                               { ast_name: slot_object }
Postfix_Call    <- SlotCallee ~OpWs '(' _ SlotArgs? _ ')'                 { ast_name: CallExpr }
SlotCallee      <- Postfix                                             { ast_name: slot_callee }
Postfix_Index   <- SlotPostfixObj ~OpWs '[' _ SlotIndex _ ']'          { ast_name: IndexAccess }
Postfix_Slice   <- SlotPostfixObj ~OpWs '[' _ SlotSliceStart? _ ':' _ SlotSliceEnd? _ (':' _ SlotSliceStep? _)? ']' { ast_name: SliceExpr }
SlotPostfixObj  <- Postfix                                             { ast_name: slot_object }
Postfix_Member  <- SlotPostfixObj ~OpWs OP_ARROW SlotMember              { ast_name: MemberAccess }
Postfix_IncDec  <- SlotPostfixOperand SlotPostfixOp                    { ast_name: PostfixExpr }
SlotPostfixOperand <- Postfix                                          { ast_name: slot_operand }

Primary         <- LambdaExpr
                 / IfExpr
                 / ForExpr
                 / WhileExpr
                 / LoopExpr
                 / InCaseExpr
                 / ShellBlock
                 / ShellCmdExpr
                 / GroupExpr
                 / TupleLiteral
                 / ListComprehension
                 / ListLiteral
                 / FrozenSetLiteral
                 / SmartCastExpr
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

LambdaExpr      <- ( '(' _ SlotParams? _ ')' / LambdaSingleParam ) ~OpWs OP_LAMBDA _ (BlockStart _ SlotBody _ BlockEnd / SlotLambdaValue) { ast_name: LambdaExpr }
SlotLambdaValue <- Expression                                          { ast_name: slot_value }
# @bracket-variants-end

# Operator leaves (shared by both variants). Each symbol is a generated OP_*
# rule (default spelling, or the [Operators] spelling of a .xesy dialect);
# the lowerer maps OP_* back to the canonical symbol.
OpSymShellOr    <- OP_SHELL_OR
OpSymShellAnd   <- OP_SHELL_AND
OpSymPipe       <- OP_PIPE
OpSymBitOr      <- OP_BIT_OR
OpSymBitXor     <- OP_BIT_XOR
OpSymBitAnd     <- OP_BIT_AND
OpSymEq         <- OP_EQ / OP_NE
OpSymCmp        <- OP_GE / OP_LE / OP_GT / OP_LT
OpSymShift      <- OP_SHL / OP_SHR
OpSymAdd        <- OP_ADD / OP_SUB
OpSymMul        <- OP_MUL / OP_DIV / OP_MOD
OpSymExp        <- OP_POW
OpSymUnary      <- OP_BANG / OP_SUB / OP_INC / OP_DEC / OP_TILDE !'{' !(Identifier _ '(')
LambdaSingleParam <- LambdaParam                                       { ast_name: slot_params }
LambdaParam     <- SlotParamName                                       { ast_name: param_item }
OpKwOr          <- KW_OR                                               { ast_name: kw_or }
OpKwAnd         <- KW_AND                                              { ast_name: kw_and }
OpKwNot         <- KW_NOT                                              { ast_name: kw_not }
OpKwIs          <- KW_IS                                               { ast_name: kw_is }
OpKwIsNot       <- KW_IS (KW_NOT / OP_BANG)                           { ast_name: kw_is_not }
OpKwIn          <- KW_IN                                               { ast_name: kw_in }
OpKwNotIn       <- (KW_NOT / OP_BANG) KW_IN                                { ast_name: kw_not_in }
OpKwBelong      <- KW_BELONG                                           { ast_name: kw_belong }
OpKwNotBelong   <- KW_NOT KW_BELONG                                    { ast_name: kw_not_belong }

SlotArgs        <- ArgItem (_ ',' _ ArgItem)* (_ ',')?                 { ast_name: slot_args }
ArgItem         <- NamedArgExpr / Expression_B
NamedArgExpr    <- SlotArgName _ ':' _ SlotValueB                      { ast_name: NamedArgExpr }
SlotArgName     <- < Identifier / 'shell' ![a-zA-Z0-9_] >              { ast_name: slot_name }
SlotSliceStart  <- Expression_B                                        { ast_name: slot_start }
SlotSliceEnd    <- Expression_B                                        { ast_name: slot_end }
SlotSliceStep   <- Expression_B                                        { ast_name: slot_step }
SlotPostfixOp   <- (OP_INC / OP_DEC)                                    { ast_name: slot_op }

PostfixAtom     <- Postfix

# =============================================================================
# Primary & Literals
# =============================================================================

GroupExpr       <- '(' _ Expression_B _ ')'
IfExpr          <- KW_IF SlotCond _ ':' _ SlotValue (_ IfExprElif)* _ KW_ELSE _ ':' _ SlotElseValue { ast_name: IfExpr }
IfExprElif      <- KW_ELIF SlotCond _ ':' _ SlotValue                  { ast_name: slot_elif }
ForExpr         <- KW_FOR SlotVars _ KW_IN SlotIterables _ BlockStart _ SlotLoopExprBody _ (KW_GIVE SlotDefault _)? BlockEnd { ast_name: ForExpr }
WhileExpr       <- KW_WHILE SlotCond _ BlockStart _ SlotLoopExprBody _ (KW_GIVE SlotDefault _)? BlockEnd { ast_name: WhileExpr }
LoopExpr        <- KW_LOOP _ BlockStart _ SlotLoopExprBody _ (KW_GIVE SlotDefault _)? BlockEnd { ast_name: LoopExpr }
SlotDefault     <- Expression                                          { ast_name: slot_default }

InCaseExpr      <- KW_INCASE SlotSubject _ BlockStart _ SlotExprClauses _ KW_ELSE _ ':' _ SlotElseValue _ BlockEnd { ast_name: InCaseExpr }
SlotExprClauses <- InCaseExprBranch+                                   { ast_name: slot_clauses }
InCaseExprBranch <- (InCaseIs / InCaseBelong / InCaseBind) (_ KW_IF SlotGuard)? _ ':' _ SlotIncaseValue _ { ast_name: slot_incase_expr_clause }
SlotIncaseValue <- Expression_I                                        { ast_name: slot_value }

ShellBlock      <- KW_SHELL ('->' ShellMode)? _ ('(' _ ShellArgs? _ ')')? _ ShellBody { no_whitespace; ast_name: ShellBlock }
ShellArgs       <- ShellArgItem (_ ',' _ ShellArgItem)* (_ ',')?       { ast_name: slot_args }
ShellArgItem    <- ShellNamedArg / Expression_B
ShellNamedArg   <- SlotArgName _ (':' _ ShellOptType _ '=' !'=' / '=' !'=' / ':') _ SlotValueB { ast_name: NamedArgExpr }
ShellOptType    <- < Identifier >
ShellBody       <- < '{' ShellChunk* '}' >                             { no_whitespace; ast_name: slot_body }
# Quotes, comments, escapes and @{...} interpolations are skipped whole, so a
# brace inside them does not open or close the block (legacy readShellBlock).
ShellChunk      <- "'" [^']* "'"
                 / '"' ( '\\' . / '@{' ShellInterp* '}' / [^"\\] )* '"'
                 / '#' [^\n]*
                 / '\\' .
                 / '@{' ShellInterp* '}'
                 / '{' ShellChunk* '}'
                 / [^{}]
ShellInterp     <- InterpQuoted
                 / '-->' ( !'<--' . )* '<--'
                 / '#' [^\n]*
                 / '{' ShellInterp* '}'
                 / [^{}]
InterpQuoted    <- '"""' ( '\\' . / !'"""' . )* '"""'
                 / "'''" ( '\\' . / !"'''" . )* "'''"
                 / '"' ( '\\' . / [^"\\] )* '"'
                 / "'" ( '\\' . / [^'\\] )* "'"
ShellMode       <- < Identifier >                                      { ast_name: slot_mode }
ShellCmdExpr    <- '$' < [^\n]* >                                      { no_whitespace; ast_name: ShellCmdExpr }

ListComprehension <- '[' _ SlotValueB _ SlotCompClauses _ ']'          { ast_name: ListComprehension }
SetComprehension  <- '{' _ SlotValueB _ SlotCompClauses _ '}'          { ast_name: SetComprehension }
MapComprehension  <- '{' _ SlotKeyB _ ':' _ SlotValueB _ SlotCompClauses _ '}' { ast_name: MapComprehension }
SlotCompClauses <- CompClause+                                         { ast_name: slot_clauses }
CompClause      <- KW_FOR SlotVars _ KW_IN _ SlotCompIter (_ KW_IF _ SlotCondB)? { ast_name: slot_comp_clause }
SlotCompIter    <- Expression_B                                        { ast_name: slot_iterable }

ListLiteral     <- '[' _ SlotElements? _ ']'                           { ast_name: ListLiteral }
TupleLiteral    <- '(' _ ')' / '(' _ Expression_B _ ',' (_ Expression_B (_ ',' _ Expression_B)* (_ ',')?)? _ ')' { ast_name: TupleLiteral }
FrozenSetLiteral <- '~{' _ SlotElements? _ '}'                         { ast_name: FrozenSetLiteral }
# Smart cast ~Name(args) (legacy): a call of the function named "~Name"
SmartCastExpr   <- '~' SlotCastName _ '(' _ SlotArgs? _ ')'            { ast_name: SmartCastExpr }
SlotCastName    <- < Identifier >                                      { ast_name: slot_name }
MapLiteral      <- '{' _ SlotEntries? _ '}'                            { ast_name: MapLiteral }
SetLiteral      <- '{' _ SlotElements _ '}'                            { ast_name: SetLiteral }
SlotElements    <- Expression_B (_ ',' _ Expression_B)* (_ ',')?       { ast_name: slot_elements }
SlotEntries     <- MapEntry (_ ',' _ MapEntry)* (_ ',')?               { ast_name: slot_entries }
MapEntry        <- Expression_B _ ':' _ Expression_B

FStringExpr     <- 'f' < FStrBody >                                    { no_whitespace; ast_name: FStringExpr }
FStrBody        <- '"""' ( !'"""' FStrChar )* '"""'
                 / "'''" ( !"'''" FStrChar )* "'''"
                 / '"' ( !'"' FStrChar )* '"'
                 / "'" ( !"'" FStrChar )* "'"
FStrChar        <- '\\' . / '{{' / '{' FStrInner* '}' / .
FStrInner       <- '\\' . / '"' ( '\\' . / [^"\\] )* '"' / "'" ( '\\' . / [^'\\] )* "'" / '{' FStrInner* '}' / [^{}"'\\]
RawStringLiteral <- 'r' < ( '"' [^"]* '"' / "'" [^']* "'" ) >          { no_whitespace; ast_name: RawStringLiteral }
BytesLiteral    <- 'b' < ( '"' ( '\\' . / [^"\\] )* '"' / "'" ( '\\' . / [^'\\] )* "'" ) > { no_whitespace; ast_name: BytesLiteral }
StringLiteral   <- < StrBody >                                         { no_whitespace; ast_name: StringLiteral }
StringLitRaw    <- < StrBody >                                         { no_whitespace }
StrBody         <- '"""' ( !'"""' . )* '"""'
                 / "'''" ( !"'''" . )* "'''"
                 / '"' ( '\\' . / [^"\\] )* '"'
                 / "'" ( '\\' . / [^'\\] )* "'"

ImaginaryLiteral <- < (PrefixedInt / DecDigits ('.' DecDigits)? ExpPart?) 'i' > !IdentCont { no_whitespace; ast_name: ImaginaryLiteral }
FloatLiteral     <- < DecDigits ('.' DecDigits ExpPart? / ExpPart) > !IdentCont { no_whitespace; ast_name: FloatLiteral }
IntLiteral       <- < PrefixedInt / DecDigits > !IdentCont !'.'        { no_whitespace; ast_name: IntLiteral }
PrefixedInt      <- '0' [xX] [0-9a-fA-F] [0-9a-fA-F_]* / '0' [oO] [0-7] [0-7_]* / '0' [bB] [01] [01_]*
DecDigits        <- [0-9] [0-9_]*
ExpPart          <- [eE] [+-]? [0-9] [0-9_]*

BoolLiteral     <- (BoolTrue / BoolFalse)                              { ast_name: BoolLiteral }
BoolTrue        <- KW_TRUE                                             { ast_name: slot_true }
BoolFalse       <- KW_FALSE                                            { ast_name: slot_false }
NoneLiteral     <- KW_NONE                                             { ast_name: NoneLiteral }

IdentifierNode  <- Identifier                                          { ast_name: Identifier }
Identifier      <- !(Keyword) < [a-zA-Z_][a-zA-Z0-9_]* >               { no_whitespace }

%whitespace     <- HS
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

        /// Names of the rules between `# @bracket-variants-begin` and
        /// `# @bracket-variants-end` in the default grammar: the expression
        /// rules that also exist as a `<Name>_B` bracket variant.
        inline const std::vector<std::string> &bracketVariantRuleNames()
        {
            static const std::vector<std::string> names = []
            {
                const std::string &g = defaultGrammarBody();
                auto b = g.find("# @bracket-variants-begin");
                auto e = g.find("# @bracket-variants-end");
                std::vector<std::string> order;
                std::map<std::string, std::string> rules;
                if (b != std::string::npos && e != std::string::npos && b < e)
                    mergePegRulesInto(g.substr(b, e - b), order, rules);
                return order;
            }();
            return names;
        }

        /// Rewrite rule-name references in PEG rule text (outside quoted
        /// literals, character classes and `{ ... }` instruction blocks).
        inline std::string renamePegIdentifiers(const std::string &text,
                                                const std::function<std::string(const std::string &)> &rename)
        {
            std::string out;
            out.reserve(text.size() + 32);
            size_t i = 0;
            const size_t n = text.size();
            auto copyDelimited = [&](char close) {
                out += text[i++];
                while (i < n)
                {
                    char c = text[i];
                    out += c;
                    i++;
                    if (c == '\\' && i < n)
                    {
                        out += text[i++];
                        continue;
                    }
                    if (c == close)
                        break;
                }
            };
            while (i < n)
            {
                char c = text[i];
                if (c == '\'' || c == '"')
                    copyDelimited(c);
                else if (c == '[')
                    copyDelimited(']');
                else if (c == '{')
                    copyDelimited('}');
                else if (c == '#')
                {
                    while (i < n && text[i] != '\n')
                        out += text[i++];
                }
                else if (std::isalpha(static_cast<unsigned char>(c)) || c == '_')
                {
                    size_t j = i;
                    while (j < n && (std::isalnum(static_cast<unsigned char>(text[j])) || text[j] == '_'))
                        j++;
                    out += rename(text.substr(i, j - i));
                    i = j;
                }
                else
                    out += text[i++];
            }
            return out;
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
                // Contextual keywords stay usable as identifiers (get = 1).
                if (!isContextualKeywordRule(ruleName))
                    allRuleNames.push_back(ruleName);
            }
            // Custom block delimiters ([Meta] block_start / block_end, xell
            // layout): word-like ones are reserved like keywords, so `end`
            // never parses as an identifier and `endpoint` never as `end`.
            const bool customDelims = cfg.meta.layout == "xell" && !cfg.meta.blockStart.empty() && !cfg.meta.blockEnd.empty();
            if (customDelims)
            {
                const std::pair<const char *, const std::string *> delims[] = {
                    {"BlockWordOpen", &cfg.meta.blockStart}, {"BlockWordClose", &cfg.meta.blockEnd}};
                for (const auto &[rule, word] : delims)
                {
                    kwSection << rule << " <- '" << escapePegSingleQuoted(*word) << "'"
                              << (endsWithIdentChar(*word) ? " !IdentCont" : "") << " { no_whitespace }\n";
                    if (endsWithIdentChar(*word))
                        allRuleNames.push_back(rule);
                }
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

            // 2b. Operator terminals (default spelling + [Operators] overrides).
            //     A token rule each, so the parse tree keeps an OP_* leaf whose
            //     text is exactly the operator as written.
            {
                std::ostringstream opSection;
                for (const auto &[canonical, r] : operatorRuleNames())
                {
                    auto it = cfg.operators.find(canonical);
                    if (it == cfg.operators.end() || it->second.empty() || it->second == canonical)
                    {
                        opSection << r.rule << " <- < " << r.defaultBody << " >\n";
                        continue;
                    }
                    const std::string &word = it->second;
                    opSection << r.rule << " <- < '" << escapePegSingleQuoted(word) << "'"
                              << (endsWithIdentChar(word) ? " !IdentCont" : "") << " >\n";
                }
                mergePegRulesInto(opSection.str(), order, rules, &ruleUserLines, 0);
            }

            // 3. Layout overrides (brace & indent fix BlockStart/BlockEnd + IfStmt/TryCatchStmt/InCaseStmt branch delimiters)
            if (customDelims)
            {
                mergePegRulesInto("BlockStart <- BlockWordOpen\nBlockEnd   <- BlockWordClose\n", order, rules, &ruleUserLines, 0);
            }
            else if (cfg.meta.layout == "brace")
            {
                const char *braceRules =
                    "BlockStart <- '{'\n"
                    "BlockEnd   <- '}'\n"
                    "ElifBranch <- KW_ELIF SlotCond _ BlockStart _ SlotBody _ BlockEnd _ { ast_name: slot_elif }\n"
                    "IfStmt     <- KW_IF SlotCond _ BlockStart _ SlotBody _ BlockEnd (_ ElifBranch)* (_ KW_ELSE _ BlockStart _ SlotElseBody _ BlockEnd)? { ast_name: IfStmt }\n"
                    "TryCatchStmt <- KW_TRY _ BlockStart _ SlotBody _ BlockEnd _ (SlotCatches FinallyClause? / FinallyClause) { ast_name: TryCatchStmt }\n"
                    "FinallyClause <- KW_FINALLY _ BlockStart _ SlotFinally _ BlockEnd\n"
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
                    "TryCatchStmt <- KW_TRY _ BlockStart _ SlotBody _ BlockEnd _ (SlotCatches FinallyClause? / FinallyClause) { ast_name: TryCatchStmt }\n"
                    "FinallyClause <- KW_FINALLY _ BlockStart _ SlotFinally _ BlockEnd\n"
                    "CatchClause  <- KW_CATCH SlotName (_ KW_BELONG SlotCatchTypes)? _ BlockStart _ SlotBody _ BlockEnd _ { ast_name: slot_catch_clause }\n"
                    "InCaseStmt <- KW_INCASE SlotSubject _ BlockStart _ SlotClauses (_ KW_ELSE _ BlockStart _ SlotElseBody _ BlockEnd)? _ BlockEnd { ast_name: InCaseStmt }\n"
                    "InCaseBranch <- (InCaseIs / InCaseBelong / InCaseBind) (_ KW_IF SlotGuard)? _ BlockStart _ SlotBody _ BlockEnd _ { ast_name: slot_incase_clause }\n"
                    // `private:` with its members indented under it (or flat, as in the other layouts)
                    "AccessSection <- (AccessPriv / AccessProt / AccessPub) _ (BlockStart _ (SectionMember _)* BlockEnd / ':' _ (SectionMember _)*) { ast_name: slot_access_section }\n";
                mergePegRulesInto(indentRules, order, rules, &ruleUserLines, 0);
            }

            // 4. User [PEG] rules (override matching rules or add new ones, tracking .xesy line numbers)
            if (!cfg.pegRules.empty())
            {
                mergePegRulesInto(cfg.pegRules, order, rules, &ruleUserLines, cfg.pegStartLine);
            }

            // 5. Bracket variants of the expression rules, generated from the
            //    final (possibly user-overridden) rule text: references to
            //    other block rules get the _B suffix and OpWs becomes `_`.
            //    A user rule named `<Name>_B` takes precedence.
            {
                std::set<std::string> userDefined;
                if (!cfg.pegRules.empty())
                {
                    std::vector<std::string> uo;
                    std::map<std::string, std::string> ur;
                    mergePegRulesInto(cfg.pegRules, uo, ur);
                    userDefined.insert(uo.begin(), uo.end());
                }
                const auto &blockNames = bracketVariantRuleNames();
                std::set<std::string> block(blockNames.begin(), blockNames.end());
                auto rename = [&](const std::string &id) -> std::string
                {
                    if (id == "OpWs")
                        return "_";
                    if (block.count(id))
                        return id + "_B";
                    return id;
                };
                for (const auto &name : blockNames)
                {
                    auto it = rules.find(name);
                    const std::string bName = name + "_B";
                    if (it == rules.end() || userDefined.count(bName))
                        continue;
                    if (rules.find(bName) == rules.end())
                        order.push_back(bName);
                    rules[bName] = renamePegIdentifiers(it->second, rename);
                    ruleUserLines[bName] = 0;
                }

                // 5b. `<Name>_I` copies of the levels Expression .. Equality for the
                //     result of an incase *expression* branch: there `is` / `belong`
                //     begin the next branch instead of being operators (legacy
                //     stopAtInCaseIs_), so `is 1 : "one" is 2 : "two"` stays three parts.
                std::vector<std::string> iNames;
                for (const auto &name : blockNames)
                {
                    if (name == "Comparison")
                        break;
                    iNames.push_back(name);
                }
                std::set<std::string> iSet(iNames.begin(), iNames.end());
                auto renameI = [&](const std::string &id) -> std::string
                { return iSet.count(id) ? id + "_I" : id; };
                for (const auto &name : iNames)
                {
                    auto it = rules.find(name);
                    const std::string iName = name + "_I";
                    if (it == rules.end() || userDefined.count(iName))
                        continue;
                    std::string text = renamePegIdentifiers(it->second, renameI);
                    if (name == "Equality")
                    {
                        auto pos = text.find("Equality_Belong_I /");
                        if (pos != std::string::npos)
                            text.erase(pos, std::string("Equality_Belong_I /").size());
                    }
                    else if (name == "SlotEqOp")
                    {
                        for (const char *op : {"OpKwIsNot /", "OpKwIs /"})
                        {
                            auto pos = text.find(op);
                            if (pos != std::string::npos)
                                text.erase(pos, std::string(op).size());
                        }
                    }
                    if (rules.find(iName) == rules.end())
                        order.push_back(iName);
                    rules[iName] = text;
                    ruleUserLines[iName] = 0;
                }
            }

            // 6. Emit deduplicated grammar and build line mapping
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
