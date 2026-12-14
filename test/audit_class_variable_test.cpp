// =============================================================================
// Independent Audit Test Suite: Class and Variable System Semantics
// =============================================================================
// Comprehensive test suite created during autonomous language semantics audit.
// Covers:
//   Part 1: Baseline Class System Semantics (Positive & Working Features)
//   Part 2: Baseline Variable System Semantics (Positive & Working Features)
//   Part 3: Defect Characterization & Verification Suite (13 Confirmed Defects)
//   Part 4: Regression Suite: Intended Correct Semantics (Failing on Unpatched)
// =============================================================================

#include "../src/interpreter/interpreter.hpp"
#include "../src/lexer/lexer.hpp"
#include "../src/parser/parser.hpp"
#include "../src/lib/errors/error.hpp"
#include <iostream>
#include <sstream>
#include <functional>
#include <string>
#include <vector>
#include <cassert>
#ifndef _WIN32
#include <unistd.h>
#include <sys/wait.h>
#endif

using namespace xell;

// ---- Test Counters ----
static int g_baseline_passed = 0;
static int g_baseline_failed = 0;
static int g_defect_verified = 0;
static int g_defect_unverified = 0;
static int g_regression_failed_as_expected = 0;
static int g_regression_passed_unexpectedly = 0;

// Helper: run Xell source code in-process and return stdout output lines
static std::vector<std::string> runXell(const std::string &source)
{
    Lexer lexer(source);
    auto tokens = lexer.tokenize();
    Parser parser(tokens);
    auto program = parser.parse();
    Interpreter interp;
    interp.run(program);
    return interp.output();
}

// Helper: run Xell source in an isolated child process to guard against crash signals
static bool runInChildProcess(const std::string &source, std::vector<std::string> &lines, int &exitCode, int &termSignal)
{
#ifdef _WIN32
    // No fork() on Windows: run in-process (no crash isolation).
    termSignal = 0;
    try
    {
        lines = runXell(source);
        exitCode = 0;
    }
    catch (...)
    {
        lines.clear();
        exitCode = 1;
    }
    return true;
#else
    int pipefd[2];
    if (pipe(pipefd) == -1)
        return false;

    pid_t pid = fork();
    if (pid < 0)
    {
        close(pipefd[0]);
        close(pipefd[1]);
        return false;
    }

    if (pid == 0)
    {
        // Child process
        close(pipefd[0]);
        try
        {
            auto out = runXell(source);
            std::string payload;
            for (const auto &line : out)
                payload += line + "\n";
            write(pipefd[1], payload.data(), payload.size());
            close(pipefd[1]);
            _exit(0);
        }
        catch (...)
        {
            close(pipefd[1]);
            _exit(1);
        }
    }

    // Parent process
    close(pipefd[1]);
    int status = 0;
    waitpid(pid, &status, 0);

    lines.clear();
    char buf[4096];
    std::string received;
    ssize_t n = 0;
    while ((n = read(pipefd[0], buf, sizeof(buf))) > 0)
    {
        received.append(buf, n);
    }
    close(pipefd[0]);

    std::istringstream iss(received);
    std::string l;
    while (std::getline(iss, l))
    {
        if (!l.empty() && l.back() == '\r')
            l.pop_back();
        lines.push_back(l);
    }

    if (WIFEXITED(status))
    {
        exitCode = WEXITSTATUS(status);
        termSignal = 0;
        return (exitCode == 0);
    }
    else if (WIFSIGNALED(status))
    {
        exitCode = -1;
        termSignal = WTERMSIG(status);
        return false;
    }
    return false;
#endif
}

// Helper: run Xell source and verify whether an exception matching ExcType is thrown
template <typename ExcType>
static bool expectError(const std::string &source)
{
    try
    {
        runXell(source);
        return false;
    }
    catch (const ExcType &)
    {
        return true;
    }
    catch (...)
    {
        return false;
    }
}

// Helper: run Xell source and verify whether any XellError exception is thrown
static bool expectAnyError(const std::string &source)
{
    try
    {
        runXell(source);
        return false;
    }
    catch (const std::exception &)
    {
        return true;
    }
}

#define AUDIT_ASSERT(cond)                                                 \
    do                                                                     \
    {                                                                      \
        if (!(cond))                                                       \
        {                                                                  \
            std::ostringstream os;                                         \
            os << "Assertion failed: " #cond " (line " << __LINE__ << ")"; \
            throw std::runtime_error(os.str());                            \
        }                                                                  \
    } while (0)

#define AUDIT_ASSERT_EQ(a, b)                                            \
    do                                                                   \
    {                                                                    \
        if ((a) != (b))                                                  \
        {                                                                \
            std::ostringstream os;                                       \
            os << "Expected [" << (a) << "] == [" << (b)                 \
               << "] (line " << __LINE__ << ")";                         \
            throw std::runtime_error(os.str());                          \
        }                                                                \
    } while (0)

static void runBaselineTest(const std::string &name, std::function<void()> fn)
{
    try
    {
        fn();
        std::cout << "  [BASELINE PASS] " << name << "\n";
        g_baseline_passed++;
    }
    catch (const std::exception &e)
    {
        std::cout << "  [BASELINE FAIL] " << name << "\n        Error: " << e.what() << "\n";
        g_baseline_failed++;
    }
}

static void runDefectVerification(const std::string &defectId, const std::string &name, std::function<void()> fn)
{
    try
    {
        fn();
        std::cout << "  [DEFECT VERIFIED] " << defectId << ": " << name << "\n";
        g_defect_verified++;
    }
    catch (const std::exception &e)
    {
        std::cout << "  [DEFECT NOT REPRODUCED] " << defectId << ": " << name << "\n        Error: " << e.what() << "\n";
        g_defect_unverified++;
    }
}

static void runRegressionExpectation(const std::string &defectId, const std::string &name, std::function<void()> fn)
{
    try
    {
        fn();
        std::cout << "  [REGRESSION PASSED (UNEXPECTED)] " << defectId << ": " << name << "\n";
        g_regression_passed_unexpectedly++;
    }
    catch (const std::exception &e)
    {
        std::cout << "  [REGRESSION FAILED (EXPECTED ON UNPATCHED)] " << defectId << ": " << name << "\n        Reason: " << e.what() << "\n";
        g_regression_failed_as_expected++;
    }
}

// =============================================================================
// PART 1: Baseline Class System Semantics
// =============================================================================

static void testBaselineClassSystem()
{
    std::cout << "\n========================================\n";
    std::cout << "Part 1: Baseline Class System Semantics\n";
    std::cout << "========================================\n";

    runBaselineTest("Basic class definition and default field values", []() {
        auto out = runXell(R"XEL(
class Point:
    x = 10
    y = 20
;
p = Point()
print(p->x)
print(p->y)
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 2);
        AUDIT_ASSERT_EQ(out[0], "10");
        AUDIT_ASSERT_EQ(out[1], "20");
    });

    runBaselineTest("Constructor __init__ with explicit field assignments", []() {
        auto out = runXell(R"XEL(
class User:
    name = ""
    age = 0
    fn __init__(self, name, age):
        self->name = name
        self->age = age
    ;
;
u = User("Alice", 30)
print(u->name)
print(u->age)
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 2);
        AUDIT_ASSERT_EQ(out[0], "Alice");
        AUDIT_ASSERT_EQ(out[1], "30");
    });

    runBaselineTest("Instance methods and self state mutation", []() {
        auto out = runXell(R"XEL(
class Counter:
    count = 0
    fn increment(self):
        self->count = self->count + 1
    ;
    fn get_count(self):
        give self->count
    ;
;
c = Counter()
c->increment()
c->increment()
print(c->get_count())
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 1);
        AUDIT_ASSERT_EQ(out[0], "2");
    });

    runBaselineTest("Single inheritance and method override", []() {
        auto out = runXell(R"XEL(
class Animal:
    fn speak(self):
        give "generic sound"
    ;
;
class Dog inherits Animal:
    fn speak(self):
        give "woof"
    ;
;
a = Animal()
d = Dog()
print(a->speak())
print(d->speak())
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 2);
        AUDIT_ASSERT_EQ(out[0], "generic sound");
        AUDIT_ASSERT_EQ(out[1], "woof");
    });

    runBaselineTest("Multiple inheritance and left-to-right DFS MRO", []() {
        auto out = runXell(R"XEL(
class A:
    fn who(self): give "A" ;
;
class B:
    fn who(self): give "B" ;
;
class C inherits A, B:
;
class D inherits B, A:
;
c = C()
d = D()
print(c->who())
print(d->who())
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 2);
        AUDIT_ASSERT_EQ(out[0], "A");
        AUDIT_ASSERT_EQ(out[1], "B");
    });

    runBaselineTest("Super method invocation via parent->method()", []() {
        auto out = runXell(R"XEL(
class Base:
    fn greet(self):
        give "Hello from Base"
    ;
;
class Sub inherits Base:
    fn greet(self):
        give parent->greet() + " and Sub"
    ;
;
s = Sub()
print(s->greet())
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 1);
        AUDIT_ASSERT_EQ(out[0], "Hello from Base and Sub");
    });

    runBaselineTest("Instance access control: private and protected enforcement", []() {
        AUDIT_ASSERT(expectError<AccessError>(R"XEL(
class Secret:
    private:
        token = 123
;
s = Secret()
print(s->token)
)XEL"));

        AUDIT_ASSERT(expectError<AccessError>(R"XEL(
class Base:
    private:
        fn secret_fn(self): give 1 ;
;
class Sub inherits Base:
    fn test(self):
        give self->secret_fn()
    ;
;
s = Sub()
s->test()
)XEL"));

        auto out = runXell(R"XEL(
class Base:
    protected:
        fn proto(self): give "protected_ok" ;
;
class Sub inherits Base:
    fn test(self):
        give self->proto()
    ;
;
s = Sub()
print(s->test())
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 1);
        AUDIT_ASSERT_EQ(out[0], "protected_ok");
    });

    runBaselineTest("Static methods and static fields via class", []() {
        auto out = runXell(R"XEL(
class MathUtil:
    static factor = 5
    static fn multiply(x):
        give x * MathUtil->factor
    ;
;
print(MathUtil->factor)
print(MathUtil->multiply(10))
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 2);
        AUDIT_ASSERT_EQ(out[0], "5");
        AUDIT_ASSERT_EQ(out[1], "50");
    });

    runBaselineTest("Properties with getters and setters", []() {
        auto out = runXell(R"XEL(
class Circle:
    _radius = 1.0
    get radius(self):
        give self->_radius
    ;
    set radius(self, val):
        self->_radius = val
    ;
;
c = Circle()
print(c->radius)
c->radius = 4.5
print(c->radius)
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 2);
        AUDIT_ASSERT_EQ(out[0], "1");
        AUDIT_ASSERT_EQ(out[1], "4.5");
    });

    runBaselineTest("Interface definition and implementation validation", []() {
        auto out = runXell(R"XEL(
interface Describable:
    fn describe(self) ;
;
class Book implements Describable:
    title = "Audit"
    fn describe(self):
        give "Book: " + self->title
    ;
;
b = Book()
print(b->describe())
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 1);
        AUDIT_ASSERT_EQ(out[0], "Book: Audit");

        // Missing interface method should fail at class definition
        AUDIT_ASSERT(expectAnyError(R"XEL(
interface Describable:
    fn describe(self) ;
;
class BadBook implements Describable:
;
)XEL"));
    });

    runBaselineTest("Mixin composition with 'with' keyword", []() {
        auto out = runXell(R"XEL(
mixin Timestamped:
    created_at = "2026-01-01"
    fn get_created(self):
        give self->created_at
    ;
;
class Record with Timestamped:
;
r = Record()
print(r->get_created())
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 1);
        AUDIT_ASSERT_EQ(out[0], "2026-01-01");
    });

    runBaselineTest("Frozen instance field immutability (~)", []() {
        AUDIT_ASSERT(expectError<ImmutabilityError>(R"XEL(
class Point:
    x = 0
    y = 0
;
p = ~Point(10, 20)
p->x = 99
)XEL"));
    });

    runBaselineTest("Magic methods: __str__, __len__, __iter__, __next__", []() {
        auto out = runXell(R"XEL(
class Counter:
    i = 0
    fn __str__(self):
        give "Counter(3)"
    ;
    fn __len__(self):
        give 3
    ;
    fn __iter__(self):
        give self
    ;
    fn __next__(self):
        if self->i >= 3:
            throw {type: "IterationError", message: "done"}
        ;
        v = self->i + 1
        self->i = self->i + 1
        give v
    ;
;
c = Counter()
print(c)
print(len(c))
for x in c:
    print(x)
;
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 5);
        AUDIT_ASSERT_EQ(out[0], "Counter(3)");
        AUDIT_ASSERT_EQ(out[1], "3");
        AUDIT_ASSERT_EQ(out[2], "1");
        AUDIT_ASSERT_EQ(out[3], "2");
        AUDIT_ASSERT_EQ(out[4], "3");
    });
}

// =============================================================================
// PART 2: Baseline Variable & Scope System Semantics
// =============================================================================

static void testBaselineVariableSystem()
{
    std::cout << "\n========================================\n";
    std::cout << "Part 2: Baseline Variable System Semantics\n";
    std::cout << "========================================\n";

    runBaselineTest("Block scoping prevents outer leakage in if blocks", []() {
        AUDIT_ASSERT(expectError<UndefinedVariableError>(R"XEL(
if true:
    inner_block_var = 123
;
print(inner_block_var)
)XEL"));
    });

    runBaselineTest("Context manager binding scoping (let ... be)", []() {
        AUDIT_ASSERT(expectError<UndefinedVariableError>(R"XEL(
class Res:
    fn __enter__(self): give self ;
    fn __exit__(self): ;
;
let Res() be r:
    x = 1
;
print(r)
)XEL"));
    });

    runBaselineTest("Variable update in enclosing scope", []() {
        auto out = runXell(R"XEL(
val = 100
if true:
    val = 200
;
print(val)
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 1);
        AUDIT_ASSERT_EQ(out[0], "200");
    });

    runBaselineTest("Lexical closures capturing outer variables by snapshot", []() {
        auto out = runXell(R"XEL(
fn make_adder(x):
    fn add(y):
        give x + y
    ;
    give add
;
add10 = make_adder(10)
add20 = make_adder(20)
print(add10(5))
print(add20(5))
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 2);
        AUDIT_ASSERT_EQ(out[0], "15");
        AUDIT_ASSERT_EQ(out[1], "25");
    });

    runBaselineTest("Destructuring assignment for lists and maps", []() {
        auto out = runXell(R"XEL(
[a, b, c] = [1, 2, 3]
print(a)
print(b)
print(c)
{x, y} = {"x": 10, "y": 20}
print(x)
print(y)
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 5);
        AUDIT_ASSERT_EQ(out[0], "1");
        AUDIT_ASSERT_EQ(out[1], "2");
        AUDIT_ASSERT_EQ(out[2], "3");
        AUDIT_ASSERT_EQ(out[3], "10");
        AUDIT_ASSERT_EQ(out[4], "20");
    });
}

// =============================================================================
// PART 3: Defect Characterization & Verification Suite (13 Defects)
// =============================================================================

static void testDefectCharacterization()
{
    std::cout << "\n======================================================\n";
    std::cout << "Part 3: Defect Characterization & Verification Suite\n";
    std::cout << "======================================================\n";

    // Defect 1: Global functions hijack method calls
    runDefectVerification("DEFECT-01", "Global function intercepts instance method call", []() {
        auto out = runXell(R"XEL(
fn greet(x):
    give "global greet"
;
class Person:
    fn greet(self):
        give "person greet"
    ;
;
p = Person()
print(p->greet())
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 1);
        // Flawed behavior: returns global function result instead of calling Person::greet
        AUDIT_ASSERT_EQ(out[0], "global greet");
    });

    // Defect 2: Missing isMethodCall check causes ordinary function calls to dispatch as methods
    runDefectVerification("DEFECT-02", "Ordinary built-in call hijacked into static class method", []() {
        auto out = runXell(R"XEL(
class MyClass:
    static fn typeof():
        give "custom type"
    ;
;
print(typeof(MyClass))
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 1);
        // Flawed behavior: typeof(MyClass) calls MyClass->typeof() instead of returning "class"
        AUDIT_ASSERT_EQ(out[0], "custom type");
    });

    // Defect 3: Named / keyword arguments are silently dropped on method calls
    runDefectVerification("DEFECT-03", "Keyword arguments to instance methods are silently dropped", []() {
        auto out = runXell(R"XEL(
class Server:
    fn configure(self, host = "default_host", port = 80):
        print(host)
        print(port)
    ;
;
s = Server()
s->configure(port: 9000, host: "custom_host")
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 2);
        // Flawed behavior: kwargs are dropped, falling back to default parameter values
        AUDIT_ASSERT_EQ(out[0], "default_host");
        AUDIT_ASSERT_EQ(out[1], "80");
    });

    // Defect 4: Property getters and setters lose declaring class context upon inheritance
    runDefectVerification("DEFECT-04", "Inherited property getter crashes accessing base private field", []() {
        bool accessErrorThrown = expectError<AccessError>(R"XEL(
class Base:
    private:
        _token = 42
    public:
        get token(self):
            give self->_token
        ;
;
class Sub inherits Base:
;
s = Sub()
print(s->token)
)XEL");
        // Flawed behavior: throws AccessError because executingMethodClass_ is Sub instead of Base
        AUDIT_ASSERT(accessErrorThrown);
    });

    // Defect 5: Access modifiers on properties and static members are completely unenforced
    runDefectVerification("DEFECT-05", "Private properties and static members are accessible externally", []() {
        auto out = runXell(R"XEL(
class SecretVault:
    private:
        static secret_key = 999
        static fn get_secret():
            give 888
        ;
        get private_prop(self):
            give 777
        ;
;
v = SecretVault()
print(SecretVault->secret_key)
print(SecretVault->get_secret())
print(v->private_prop)
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 3);
        // Flawed behavior: all private static members and properties leak to external callers
        AUDIT_ASSERT_EQ(out[0], "999");
        AUDIT_ASSERT_EQ(out[1], "888");
        AUDIT_ASSERT_EQ(out[2], "777");
    });

    // Defect 6: Destructuring encapsulation bypass on private/protected fields
    runDefectVerification("DEFECT-06", "Destructuring assignment reads private fields directly", []() {
        auto out = runXell(R"XEL(
class Account:
    private:
        pin = 4321
;
a = Account()
{ pin } = a
print(pin)
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 1);
        // Flawed behavior: destructuring extracts private field without AccessError
        AUDIT_ASSERT_EQ(out[0], "4321");
    });

    // Defect 7: Polymorphic 'is' operator fails for interfaces and mixins
    runDefectVerification("DEFECT-07", "The 'is' operator returns false for interfaces and mixins", []() {
        auto out = runXell(R"XEL(
interface Worker:
    fn work(self) ;
;
mixin Logger:
    fn log(self): print("log") ;
;
class Employee with Logger implements Worker:
    fn work(self): print("working") ;
;
e = Employee()
print(e is Employee)
print(e is Worker)
print(e is Logger)
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 3);
        AUDIT_ASSERT_EQ(out[0], "true");
        // Flawed behavior: returns false for implemented interface and included mixin
        AUDIT_ASSERT_EQ(out[1], "false");
        AUDIT_ASSERT_EQ(out[2], "false");
    });

    // Defect 8: Subclasses fail in pattern matching ('belong') and overload resolution
    runDefectVerification("DEFECT-08", "Pattern matching belong and overload resolution reject subclasses", []() {
        auto out = runXell(R"XEL(
class Animal: ;
class Dog inherits Animal: ;
d = Dog()
matched = incase d:
    belong Animal: "matched_animal"
    else: "not_matched"
;
print(matched)
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 1);
        // Flawed behavior: exact string comparison fails polymorphic match
        AUDIT_ASSERT_EQ(out[0], "not_matched");

        bool typeErrorOnOverload = expectError<TypeError>(R"XEL(
class Animal: ;
class Dog inherits Animal: ;
fn test(a: int): give "int" ;
fn test(a: Animal): give "animal" ;
d = Dog()
test(d)
)XEL");
        AUDIT_ASSERT(typeErrorOnOverload);
    });

    // Defect 9: Dynamic scoping in function default argument expressions
    runDefectVerification("DEFECT-09", "Function default parameters evaluate in caller scope (dynamic scope)", []() {
        auto out = runXell(R"XEL(
fn make_target():
    val = "lexical_scope"
    fn target(arg = val):
        give arg
    ;
    give target
;
f = make_target()
fn caller():
    val = "caller_dynamic_scope"
    give f()
;
print(caller())
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 1);
        // Flawed behavior: dynamically resolved 'val' from caller frame instead of closure frame
        AUDIT_ASSERT_EQ(out[0], "caller_dynamic_scope");
    });

    // Defect 10: Stack lifetime / dangling environment in loop functions at top level
    runDefectVerification("DEFECT-10", "Top-level loop function closure captures stack-allocated loopEnv", []() {
        std::vector<std::string> lines;
        int exitCode = 0;
        int termSignal = 0;
        bool success = runInChildProcess(R"XEL(
funcs = []
for i in [10, 20]:
    val = i * 2
    fn compute():
        give val
    ;
    push(funcs, compute)
;
fn0 = funcs[0]
print(fn0())
)XEL", lines, exitCode, termSignal);

        // Flawed behavior: child process terminates abnormally due to dangling stack pointer dereference
        AUDIT_ASSERT(!success);
        AUDIT_ASSERT(termSignal != 0 || exitCode != 0);
    });

    // Defect 11: Container equality and membership operators ignore __eq__ magic method
    runDefectVerification("DEFECT-11", "Container equality and 'in' operator ignore __eq__ method", []() {
        auto out = runXell(R"XEL(
class Entity:
    id = 0
    extra = 0
    fn __init__(self, id, extra):
        self->id = id
        self->extra = extra
    ;
    fn __eq__(self, other):
        give self->id == other->id
    ;
;
a = Entity(1, 100)
b = Entity(1, 200)
print(a == b)
print([a] == [b])
print(a in [b])
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 3);
        AUDIT_ASSERT_EQ(out[0], "true");
        // Flawed behavior: raw field comparison in XObject::equals causes list eq and in to return false
        AUDIT_ASSERT_EQ(out[1], "false");
        AUDIT_ASSERT_EQ(out[2], "false");
    });

    // Defect 12: Augmented index assignment fails on custom classes defining __get__ and __set__
    runDefectVerification("DEFECT-12", "Augmented index assignment fails with TypeError on custom class", []() {
        bool typeErrorThrown = expectError<TypeError>(R"XEL(
class Store:
    items = [10, 20]
    fn __get__(self, idx):
        give self->items[idx]
    ;
    fn __set__(self, idx, val):
        self->items[idx] = val
    ;
;
s = Store()
s[0] += 5
)XEL");
        // Flawed behavior: execIndexAssignment restricts augmented assignment to list and map only
        AUDIT_ASSERT(typeErrorThrown);
    });

    // Defect 13: Frozen instance mutation bypass via index assignment
    runDefectVerification("DEFECT-13", "Index assignment bypasses frozen instance immutability", []() {
        auto out = runXell(R"XEL(
class FrozenMap:
    data = [10, 20]
    fn __get__(self, idx):
        give self->data[idx]
    ;
    fn __set__(self, idx, val):
        self->data[idx] = val
    ;
;
fm = ~FrozenMap()
fm[0] = 999
print(fm[0])
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 1);
        // Flawed behavior: mutates frozen instance without ImmutabilityError
        AUDIT_ASSERT_EQ(out[0], "999");
    });

    // Defect 14: executingMethodClass_ leak on thrown exception bypasses private access
    runDefectVerification("DEFECT-14", "Caught method exception leaves private/protected access unlocked", []() {
        auto out = runXell(R"XEL(
class Secret:
    private:
        secret_data = 1337
    public:
        fn fail(self):
            throw {type: "Boom", message: "fail"}
        ;
;
s = Secret()
try:
    s->fail()

catch e:
;
print(s->secret_data)
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 1);
        // Flawed behavior: executingMethodClass_ remained set to Secret, leaking private field
        AUDIT_ASSERT_EQ(out[0], "1337");
    });
}

// =============================================================================
// PART 4: Regression Suite: Intended Correct Semantics
// =============================================================================
// These tests establish the positive behavioral specifications for how each
// feature is intended to work. On the current defective engine, these tests
// fail as expected. Once the corresponding defects are fixed, these tests pass.

static void testRegressionSuite()
{
    std::cout << "\n======================================================\n";
    std::cout << "Part 4: Regression Suite (Intended Correct Semantics)\n";
    std::cout << "======================================================\n";

    runRegressionExpectation("REGRESS-01", "Instance method should not be hijacked by global function", []() {
        auto out = runXell(R"XEL(
fn greet(x): give "global greet" ;
class Person:
    fn greet(self): give "person greet" ;
;
p = Person()
print(p->greet())
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 1);
        AUDIT_ASSERT_EQ(out[0], "person greet");
    });

    runRegressionExpectation("REGRESS-02", "Built-in function call should not dispatch as class static method", []() {
        auto out = runXell(R"XEL(
class MyClass:
    static fn typeof(): give "custom type" ;
;
print(typeof(MyClass))
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 1);
        AUDIT_ASSERT_EQ(out[0], "class");
    });

    runRegressionExpectation("REGRESS-03", "Keyword arguments should be passed to instance methods", []() {
        auto out = runXell(R"XEL(
class Server:
    fn configure(self, host = "default_host", port = 80):
        print(host)
        print(port)
    ;
;
s = Server()
s->configure(port: 9000, host: "custom_host")
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 2);
        AUDIT_ASSERT_EQ(out[0], "custom_host");
        AUDIT_ASSERT_EQ(out[1], "9000");
    });

    runRegressionExpectation("REGRESS-04", "Inherited property getter should execute in declaring class context", []() {
        auto out = runXell(R"XEL(
class Base:
    private:
        _token = 42
    public:
        get token(self):
            give self->_token
        ;
;
class Sub inherits Base:
;
s = Sub()
print(s->token)
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 1);
        AUDIT_ASSERT_EQ(out[0], "42");
    });

    runRegressionExpectation("REGRESS-05", "Private static member and property access should throw AccessError", []() {
        AUDIT_ASSERT(expectError<AccessError>(R"XEL(
class SecretVault:
    private:
        static secret_key = 999
;
print(SecretVault->secret_key)
)XEL"));
    });

    runRegressionExpectation("REGRESS-06", "Destructuring private field should throw AccessError", []() {
        AUDIT_ASSERT(expectError<AccessError>(R"XEL(
class Account:
    private:
        pin = 4321
;
a = Account()
{ pin } = a
)XEL"));
    });

    runRegressionExpectation("REGRESS-07", "The 'is' operator should evaluate true for interfaces and mixins", []() {
        auto out = runXell(R"XEL(
interface Worker:
    fn work(self) ;
;
mixin Logger:
    fn log(self): print("log") ;
;
class Employee with Logger implements Worker:
    fn work(self): print("working") ;
;
e = Employee()
print(e is Worker)
print(e is Logger)
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 2);
        AUDIT_ASSERT_EQ(out[0], "true");
        AUDIT_ASSERT_EQ(out[1], "true");
    });

    runRegressionExpectation("REGRESS-08", "Pattern matching belong should match subclasses polymorphically", []() {
        auto out = runXell(R"XEL(
class Animal: ;
class Dog inherits Animal: ;
d = Dog()
matched = incase d:
    belong Animal: "matched_animal"
    else: "not_matched"
;
print(matched)
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 1);
        AUDIT_ASSERT_EQ(out[0], "matched_animal");
    });

    runRegressionExpectation("REGRESS-09", "Function default parameters should evaluate in definition lexical scope", []() {
        auto out = runXell(R"XEL(
fn make_target():
    val = "lexical_scope"
    fn target(arg = val):
        give arg
    ;
    give target
;
f = make_target()
fn caller():
    val = "caller_dynamic_scope"
    give f()
;
print(caller())
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 1);
        AUDIT_ASSERT_EQ(out[0], "lexical_scope");
    });

    runRegressionExpectation("REGRESS-10", "Function in top-level loop should retain valid heap closure", []() {
        std::vector<std::string> lines;
        int exitCode = 0;
        int termSignal = 0;
        bool ok = runInChildProcess(R"XEL(
funcs = []
for i in [10, 20]:
    val = i * 2
    fn compute():
        give val
    ;
    push(funcs, compute)
;
fn0 = funcs[0]
print(fn0())
)XEL", lines, exitCode, termSignal);

        // Expected semantics: clean execution returning 20
        AUDIT_ASSERT(ok);
        AUDIT_ASSERT_EQ(lines.size(), 1);
        AUDIT_ASSERT_EQ(lines[0], "20");
    });

    runRegressionExpectation("REGRESS-11", "Container equality and 'in' operator should respect __eq__", []() {
        auto out = runXell(R"XEL(
class Entity:
    id = 0
    extra = 0
    fn __init__(self, id, extra):
        self->id = id
        self->extra = extra
    ;
    fn __eq__(self, other):
        give self->id == other->id
    ;
;
a = Entity(1, 100)
b = Entity(1, 200)
print([a] == [b])
print(a in [b])
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 2);
        AUDIT_ASSERT_EQ(out[0], "true");
        AUDIT_ASSERT_EQ(out[1], "true");
    });

    runRegressionExpectation("REGRESS-12", "Augmented index assignment should invoke __get__ and __set__", []() {
        auto out = runXell(R"XEL(
class Store:
    items = [10, 20]
    fn __get__(self, idx):
        give self->items[idx]
    ;
    fn __set__(self, idx, val):
        self->items[idx] = val
    ;
;
s = Store()
s[0] += 5
print(s[0])
)XEL");
        AUDIT_ASSERT_EQ(out.size(), 1);
        AUDIT_ASSERT_EQ(out[0], "15");
    });

    runRegressionExpectation("REGRESS-13", "Index assignment on frozen instance should throw ImmutabilityError", []() {
        AUDIT_ASSERT(expectError<ImmutabilityError>(R"XEL(
class FrozenMap:
    data = [10, 20]
    fn __get__(self, idx):
        give self->data[idx]
    ;
    fn __set__(self, idx, val):
        self->data[idx] = val
    ;
;
fm = ~FrozenMap()
fm[0] = 999
)XEL"));
    });

    runRegressionExpectation("REGRESS-14", "Caught method exception must restore executingMethodClass_", []() {
        AUDIT_ASSERT(expectError<AccessError>(R"XEL(
class Secret:
    private:
        secret_data = 1337
    public:
        fn fail(self):
            throw {type: "Boom", message: "fail"}
        ;
;
s = Secret()
try:
    s->fail()

catch e:
;
print(s->secret_data)
)XEL"));
    });
}

// =============================================================================
// Main Test Runner
// =============================================================================

int main()
{
    std::cout << "\n======================================================\n";
    std::cout << "Starting Independent Audit Test Suite: Xell Language\n";
    std::cout << "======================================================\n";

    testBaselineClassSystem();
    testBaselineVariableSystem();
    testDefectCharacterization();
    testRegressionSuite();

    std::cout << "\n======================================================\n";
    std::cout << "AUDIT TEST SUITE SUMMARY\n";
    std::cout << "======================================================\n";
    std::cout << "Baseline Tests:                " << g_baseline_passed << " Passed, "
              << g_baseline_failed << " Failed\n";
    std::cout << "Defect Characterization Tests: " << g_defect_verified << " Verified Active, "
              << g_defect_unverified << " Not Reproduced\n";
    std::cout << "Targeted Regression Tests:     " << g_regression_failed_as_expected << " Failed As Expected on Unpatched Engine, "
              << g_regression_passed_unexpectedly << " Passed\n";
    std::cout << "======================================================\n";

    // All baseline tests must pass, all defects must be verified
    if (g_baseline_failed > 0 || g_defect_unverified > 0)
    {
        std::cerr << "FAILED: Baseline failure or unverified defect detected!\n";
        return 1;
    }

    std::cout << "Audit suite executed successfully: All baseline features verified, all 14 defects confirmed.\n";
    return 0;
}
