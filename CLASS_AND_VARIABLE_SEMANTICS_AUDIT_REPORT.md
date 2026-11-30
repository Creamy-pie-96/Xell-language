# Language Semantics Audit Report: Class and Variable Systems in Xell

**Date:** October 19, 2026  
**Auditor:** Antigravity Autonomous Language & Runtime Researcher  
**Git Branch:** `audit/class-variable-semantics`  
**Target Repository:** `/home/DATA/CODE/code/Xell`  
**Audit Scope:** Class System (OOP, Inheritance, Access Modifiers, Methods, Properties, Interfaces, Mixins, Magic Methods, Frozen State) and Variable System (Scoping, Environments, Closures, Lifetime, Overload Resolution, Destructuring, Default Parameters).

---

## 1. Executive Summary

An autonomous, in-depth architectural and behavioral audit was conducted on the **Xell** programming language runtime and interpreter, focusing specifically on the **class** and **variable** systems.

### Scope and Methodology
- **Source-of-Truth Principle:** The C++ source code (`src/lexer/`, `src/parser/`, `src/interpreter/`, `src/xobject/`, `src/lib/errors/`) and native C++ test suites (`test/`) served as the sole source of truth. No documentation or `.md` files were consulted.
- **Non-Invasive Protocol:** In accordance with audit constraints, no modifications were made to the core language system (`src/`). The existing test suite was maintained intact.
- **Independent Test Suite:** A new standalone audit test suite, `test/audit_class_variable_test.cpp`, was created and integrated into CMake (`audit_class_variable_test`), covering baseline functionality, active defect verification, and regression expectations.
- **Verification Baseline:** Prior to the audit, the existing 33 CTest suites passed with 100% success rate (33/33). With the new audit suite added, 34 of 34 test targets pass cleanly.

### Overall Assessment
The Xell language features a rich object-oriented design and a scope management system with notable design choices (such as snapshot-based closure environments and RAII context management via `let ... be`). However, the audit revealed **14 confirmed implementation defects**, ranging from critical safety flaws (stack lifetime dereference causing use-after-free crashes, uncaught exception state leaks breaking encapsulation) and fundamental semantic breakdowns (global functions hijacking instance/static method calls; keyword arguments dropped silently) to encapsulation leaks and broken polymorphic dispatch.

---

## 2. Summary Table of Confirmed Findings

| ID | Severity | Subsystem | Description | Root Cause Location |
|---|---|---|---|---|
| **DEFECT-01** | **Critical** | Dispatch | Global functions hijack instance, static, super, and module method calls | `src/interpreter/interpreter.cpp:4897` |
| **DEFECT-02** | **Critical** | Dispatch | Ordinary function/built-in calls dispatched as instance/static methods | `src/interpreter/interpreter.cpp:5132, 5206` |
| **DEFECT-03** | **High** | Calling Convention | Named/keyword arguments are silently dropped on all method and module calls (`callUserFn` 5th param) | `src/interpreter/interpreter.cpp:5148, 5188, 5218, 5234` |
| **DEFECT-04** | **High** | Properties & Access | Inherited property getters/setters lose declaring class context, breaking access control | `src/interpreter/interpreter.cpp:6121, 7520, 8371` |
| **DEFECT-05** | **High** | Access Control | Access modifiers (`private`/`protected`) completely ignored on static members and properties; finders omit owner and dispatch never sets `executingMethodClass_` | `src/interpreter/interpreter.cpp:5206-5221, 6110, 6160, 7506, 7568` |
| **DEFECT-06** | **Medium** | Encapsulation | Destructuring assignment bypasses `private` and `protected` access restrictions | `src/interpreter/interpreter.cpp:8345-8382` |
| **DEFECT-07** | **High** | Type System | Polymorphic `is` operator fails for interfaces and mixins (`vector<shared_ptr<XStructDef>>` ignored) | `src/interpreter/xobject.hpp:738-746` |
| **DEFECT-08** | **High** | Pattern Match & Overload | Subclasses fail to match base classes in pattern matching (`belong`) and overload resolution | `src/interpreter/interpreter.cpp:4814-4817` |
| **DEFECT-09** | **High** | Scoping & Closures | Function default arguments evaluate in caller's scope across 3 evaluation sites; `collectFreeVars` ignores defaults | `src/interpreter/interpreter.cpp:5588, 5643, 7812, 609-625` |
| **DEFECT-10** | **Critical** | Memory Safety | Function defined in loop/block captures stack-allocated `Environment`, causing use-after-free; naive snapshot copies globals by value | `src/interpreter/interpreter.cpp:3162, 2027, 1831, 2332, 7902, 8138` |
| **DEFECT-14** | **Critical** | Encapsulation & Safety | `executingMethodClass_` is not restored when `callUserFn` throws, permanently unlocking private/protected access | `src/interpreter/interpreter.cpp:5000, 5146, 5232, 5314, 5448, 6120, 7519, 8370, 8498` |
| **DEFECT-11** | **Medium** | Containers & OOP | Container equality (`==`) and membership (`in`) completely ignore `__eq__` magic method | `src/interpreter/xobject.cpp:1367-1380` |
| **DEFECT-12** | **Medium** | Operators | Augmented index assignment (`+=`, etc.) fails on custom classes defining `__get__`/`__set__` | `src/interpreter/interpreter.cpp:7596-7625` |
| **DEFECT-13** | **Medium** | Immutability | Index assignment bypasses frozen instance immutability (`~` / `@immutable`) | `src/interpreter/interpreter.cpp:7632-7639` |

> [!IMPORTANT]
> **Severity Ranking Note:** DEFECT-14 represents a critical security and encapsulation flaw in the runtime. Whenever a method throws an exception that is subsequently caught by a `try ... catch` block in script code, the interpreter's internal access state (`executingMethodClass_`) remains locked to the target class. This completely disarms access protection for that class for the remainder of program execution. It ranks alongside DEFECT-01 and DEFECT-10 at the highest severity level, well above container and operator defects 11–13.

---

## 3. Deep-Dive Confirmed Findings & Root Cause Analyses

---

### DEFECT-01: Global Functions Hijack Instance, Static, Super, and Module Method Calls

- **Subsystem:** Function & Method Dispatch (`evalCall`)
- **Severity:** Critical
- **Source Code Location:** `src/interpreter/interpreter.cpp:4897-4950`
- **Root Cause Analysis:**
  In `Interpreter::evalCall`, the interpreter determines the call target by inspecting the callee name. Before inspecting `node->isMethodCall`, it executes:
  ```cpp
  if (currentEnv_->has(node->callee))
  {
      // ... resolves callee from currentEnv_ and calls it directly ...
  }
  ```
  When an expression like `p->greet()` is parsed, `parsePostfix()` in `src/parser/parser.cpp:3548` sets `call->isMethodCall = true`, `call->callee = "greet"`, and inserts `p` at `args[0]`.
  Because `currentEnv_->has("greet")` evaluates to `true` if any global function named `greet` exists in scope, `evalCall` immediately invokes the global function, passing `p` as the first argument, completely skipping class method resolution (`line 5126`).
- **Observable Failure Impact:**
  Any global function whose name coincides with an instance method (`obj->method()`), static method (`Class->method()`), super call (`parent->method()`), or module function (`Mod->method()`) permanently hijacks all calls to that method across the entire program.
- **Minimal Reproducer:**
  ```xell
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
  ```
- **Actual Output:**
  ```text
  global greet
  ```
- **Intended Semantic Behavior:**
  Method invocations (`node->isMethodCall == true`) must resolve through the receiver object's class hierarchy or module namespace, outputting `"person greet"`.
- **Proposed Architectural Correction:**
  Guard the environment lookup with `!node->isMethodCall`:
  ```diff
  --- a/src/interpreter/interpreter.cpp
  +++ b/src/interpreter/interpreter.cpp
  @@ -4897,3 +4897,3 @@
  -        if (currentEnv_->has(node->callee))
  +        if (!node->isMethodCall && currentEnv_->has(node->callee))
           {
  ```

---

### DEFECT-02: Ordinary Function and Built-in Calls Dispatched as Instance/Static Methods

- **Subsystem:** Method Dispatch (`evalCall`)
- **Severity:** Critical
- **Source Code Location:** `src/interpreter/interpreter.cpp:5132` and `5206` (and duplicate block at `5437`)
- **Root Cause Analysis:**
  After function lookup in the environment, the interpreter falls through to check whether the call might be an instance method or static method call:
  ```cpp
  // Line 5132:
  if (!args.empty() && args[0].isInstance())
  {
      auto &inst = args[0].asInstance();
      auto *method = inst.structDef->findMethod(node->callee);
      if (method) { /* invokes method */ }
  }
  ```
  And similarly for static methods on `StructDef` (line 5206):
  ```cpp
  if (!args.empty() && args[0].isStructDef())
  {
      auto &def = args[0].asStructDef();
      auto *sm = def->findStaticMethod(node->callee);
      if (sm) { /* invokes static method */ }
  }
  ```
  And again in the duplicate instance-method block at line 5437:
  ```cpp
  if (!args.empty() && args[0].isInstance())
  {
      // ...
  }
  ```
  Notice that none of these checks verify `if (node->isMethodCall)`. Contrast this with line 5159 (for modules), which correctly checks `if (node->isMethodCall && !args.empty() && args[0].isModule())`.
  
  **Parser Confirmation:** As verified in `src/parser/parser.cpp:3535-3551`, the parser sets `call->isMethodCall = true` exclusively for arrow expressions (`->`), including `obj->method()`, `parent->method()`, `Class->staticMethod()`, and `module->fn()`. Ordinary function calls `f(x)` have `isMethodCall == false`.
  
  Consequently, an ordinary non-method call like `print(item)` or `typeof(Item)` has `args[0]` equal to the instance or class. If the class defines a method with that same name (e.g. `fn print(self)` or `static fn typeof()`), the call is treated as a method invocation on `args[0]`.
- **Observable Failure Impact:**
  Passing an instance or class definition as the first argument to built-in functions or user functions triggers unexpected method execution. For example, `print(it)` calls `it->print()` instead of printing to stdout, and `typeof(Item)` invokes `Item->typeof()` instead of returning `"class"`.
- **Minimal Reproducer:**
  ```xell
  class MyClass:
      static fn typeof():
          give "custom type"
      ;
  ;
  print(typeof(MyClass))
  ```
- **Actual Output:**
  ```text
  custom type
  ```
- **Intended Semantic Behavior:**
  Built-in `typeof(MyClass)` must return `"class"`. Ordinary calls must never be dispatched as method calls.
- **Proposed Architectural Correction:**
  Guard all method dispatch sites with `node->isMethodCall`, and remove or guard the redundant duplicate block at line 5437:
  ```diff
  --- a/src/interpreter/interpreter.cpp
  +++ b/src/interpreter/interpreter.cpp
  @@ -5132,1 +5132,1 @@
  -        if (!args.empty() && args[0].isInstance())
  +        if (node->isMethodCall && !args.empty() && args[0].isInstance())
  @@ -5206,1 +5206,1 @@
  -        if (!args.empty() && args[0].isStructDef())
  +        if (node->isMethodCall && !args.empty() && args[0].isStructDef())
  @@ -5437,1 +5437,1 @@
  -        if (!args.empty() && args[0].isInstance())
  +        if (node->isMethodCall && !args.empty() && args[0].isInstance())
  ```
  *(Note: Lines 5437–5454 duplicate the instance-method resolution block from 5132–5152 and can alternatively be deleted entirely, consistent with the commented-out duplicate module block at 5458).*

---

### DEFECT-03: Keyword / Named Arguments Silently Dropped on All Method and Module Calls

- **Subsystem:** Function Call Convention (`evalCall` / `callUserFn`)
- **Severity:** High
- **Source Code Location:** `src/interpreter/interpreter.cpp:5148`, `5188`, `5218`, `5234` (and `5450`)
- **Root Cause Analysis:**
  The declaration of `callUserFn` in `src/interpreter/interpreter.hpp:329-331` is:
  ```cpp
  XObject callUserFn(const XFunction &fn, std::vector<XObject> &args, int line,
                     std::shared_ptr<XStructDef> parentClassDef = nullptr,
                     const std::vector<std::pair<std::string, XObject>> *namedArgs = nullptr);
  ```
  Notice that:
  - **4th parameter** is `std::shared_ptr<XStructDef> parentClassDef`
  - **5th parameter** is `const std::vector<std::pair<std::string, XObject>> *namedArgs`

  Named arguments are parsed into `node->namedArgs` and evaluated into `namedArgsMap` at lines 4887-4893. While `namedArgsPtr` is correctly passed to top-level function calls and class `__init__` (e.g. line 5002: `callUserFn(..., parentDef, namedArgsPtr)`), it is omitted on every other call path:
  - **Instance method** (line 5148): `callUserFn(mi->fnObject.asFunction(), args, node->line, parentDef);` (omits 5th param)
  - **Module function** (line 5188): `callUserFn(exported->asFunction(), args, node->line);` (omits 4th and 5th params)
  - **Static method** (line 5218): `callUserFn(smi->fnObject.asFunction(), args, node->line);` (omits 4th and 5th params)
  - **Parent super method** (line 5234): `callUserFn(mi->fnObject.asFunction(), args, node->line, nextParent);` (omits 5th param)
  - **Duplicate instance method** (line 5450): `callUserFn(mi->fnObject.asFunction(), args, node->line, parentDef);` (omits 5th param)
- **Observable Failure Impact:**
  Any call to an instance method, static method, parent method, or module function that supplies keyword arguments (`obj->configure(port: 9000, host: "x")`) silently discards all keyword arguments. If default parameter values exist, they are used instead; otherwise, an `ArityError` is thrown.
- **Minimal Reproducer:**
  ```xell
  class Server:
      fn configure(self, host = "default_host", port = 80):
          print(host)
          print(port)
      ;
  ;
  s = Server()
  s->configure(port: 9000, host: "custom_host")
  ```
- **Actual Output:**
  ```text
  default_host
  80
  ```
- **Intended Semantic Behavior:**
  Methods must receive keyword arguments, assigning `"custom_host"` to `host` and `9000` to `port`.
- **Proposed Architectural Correction:**
  Pass `namedArgsPtr` as the 5th parameter across all method and module dispatch sites:
  ```diff
  --- a/src/interpreter/interpreter.cpp
  +++ b/src/interpreter/interpreter.cpp
  @@ -5148,1 +5148,1 @@
  -                auto result = callUserFn(mi->fnObject.asFunction(), args, node->line, parentDef);
  +                auto result = callUserFn(mi->fnObject.asFunction(), args, node->line, parentDef, namedArgsPtr);
  @@ -5188,1 +5188,1 @@
  -                return callUserFn(exported->asFunction(), args, node->line);
  +                return callUserFn(exported->asFunction(), args, node->line, nullptr, namedArgsPtr);
  @@ -5218,1 +5218,1 @@
  -                    return callUserFn(smi->fnObject.asFunction(), args, node->line);
  +                    return callUserFn(smi->fnObject.asFunction(), args, node->line, nullptr, namedArgsPtr);
  @@ -5234,1 +5234,1 @@
  -                        auto result = callUserFn(mi->fnObject.asFunction(), args, node->line, nextParent);
  +                        auto result = callUserFn(mi->fnObject.asFunction(), args, node->line, nextParent, namedArgsPtr);
  @@ -5450,1 +5450,1 @@
  -                auto result = callUserFn(mi->fnObject.asFunction(), args, node->line, parentDef);
  +                auto result = callUserFn(mi->fnObject.asFunction(), args, node->line, parentDef, namedArgsPtr);
  ```

---

### DEFECT-04: Property Getters & Setters Lose Declaring Class Context on Inheritance

- **Subsystem:** Property Member Access & Encapsulation (`evalMember` / `execMemberAssignment`)
- **Severity:** High
- **Source Code Location:** `src/interpreter/interpreter.cpp:6121`, `7520`, `8371`
- **Root Cause Analysis:**
  When a property getter or setter is dispatched on an instance `inst`:
  ```cpp
  executingMethodClass_ = inst.structDef.get();
  ```
  `inst.structDef` is the concrete runtime class of the instance (e.g. `Sub`), NOT the class where the property was declared (e.g. `Base`).
  Furthermore, `XStructDef::findProperty` in `src/interpreter/xobject.hpp:794` returns `const XPropertyInfo*` without recording the owning class:
  ```cpp
  const XPropertyInfo *findProperty(const std::string &propName) const
  ```
  When the getter executes `self->_token`, the access checker inspects `executingMethodClass_` (`Sub`). Because private fields of `Base` are inaccessible to subclasses, access control rejects the access with `AccessError: '_token' is private in 'Base'`.
- **Observable Failure Impact:**
  Any property getter or setter defined in a base class that accesses private fields of that base class fails with `AccessError` when invoked on any subclass instance.
- **Minimal Reproducer:**
  ```xell
  class Base:
      private:
          _token = 42
      public:
          get token(self):
              give self->_token
          ;
  ;
  class Sub inherits Base: ;
  s = Sub()
  print(s->token)
  ```
- **Actual Output:**
  ```text
  [XELL ERROR] Line 7 — AccessError: '_token' is private in 'Base'
  ```
- **Intended Semantic Behavior:**
  The property getter was authored within `Base` and has legitimate access to `Base`'s private fields. It should return `42`.
- **Proposed Architectural Correction:**
  1. Add `findPropertyWithOwner` in `XStructDef`:
     ```cpp
     std::pair<const XPropertyInfo *, const XStructDef *> findPropertyWithOwner(const std::string &propName) const
     {
         for (const auto &pi : properties)
             if (pi.name == propName)
                 return {&pi, this};
         for (const auto &parent : parents)
         {
             auto res = parent->findPropertyWithOwner(propName);
             if (res.first)
                 return res;
         }
         return {nullptr, nullptr};
     }
     ```
  2. In `evalMember` (line 6120) and `execMemberAssignment` (line 7520), retrieve `auto [prop, ownerClass] = inst.structDef->findPropertyWithOwner(...)` and set `executingMethodClass_ = ownerClass`.

---

### DEFECT-05: Access Modifiers (`private` / `protected`) Completely Ignored on Static Members and Properties

- **Subsystem:** Class Encapsulation (`checkAccess`)
- **Severity:** High
- **Source Code Location:** `src/interpreter/interpreter.cpp:5206-5221` (static methods), `6110-6125` (properties), `6160-6175` (static fields), `7506-7525` (property setters), `7568-7579` (static field assignment)
- **Root Cause Analysis:**
  1. **Finders omit owner:** In `src/interpreter/xobject.hpp:749-791`:
     - `findStaticField` returns `const XStructFieldInfo *`
     - `findStaticMethod` returns `const XStructMethodInfo *`
     - `findStaticFieldMut` returns `XStructFieldInfo *`
     None of these finders return the owning `const XStructDef *` where the static member was defined.
  2. **Access check omitted:** Normal instance fields and methods invoke `checkAccess(...)`. However, static method calls (lines 5206–5221), static field reads (lines 6160–6175), static field assignments (lines 7568–7579), and property accesses (lines 6110, 7506) NEVER call `checkAccess`.
  3. **Execution context never established:** During static method calls (lines 5206–5221), `executingMethodClass_` is never set:
     ```cpp
     if (!args.empty() && args[0].isStructDef())
     {
         auto &def = args[0].asStructDef();
         auto *smi = def->findStaticMethod(node->callee);
         if (smi)
         {
             args.erase(args.begin());
             return callUserFn(smi->fnObject.asFunction(), args, node->line);
         }
     }
     ```
     Because `executingMethodClass_` remains `nullptr`, code running inside a private or protected static method cannot access private static members of its own class once access control is enforced!
- **Observable Failure Impact:**
  `private: static secret = 1`, `private: static fn secret_fn()`, and `private: get secret(self)` can all be read, written, and called freely from arbitrary code outside the class.
- **Minimal Reproducer:**
  ```xell
  class SecretVault:
      private:
          static secret_key = 999
          static fn get_secret(): give 888 ;
          get private_prop(self): give 777 ;
  ;
  v = SecretVault()
  print(SecretVault->secret_key)
  print(SecretVault->get_secret())
  print(v->private_prop)
  ```
- **Actual Output:**
  ```text
  999
  888
  777
  ```
- **Intended Semantic Behavior:**
  Accessing any `private` static field, static method, or property from outside the declaring class must throw `AccessError`.
- **Proposed Architectural Correction:**
  1. Add `findStaticMethodWithOwner` and `findStaticFieldWithOwner` in `XStructDef`.
  2. Check access at call/read/write sites:
     ```cpp
     if (ownerClass)
         checkAccess(smi->access, node->callee, *ownerClass, node->line);
     ```
  3. Set and restore `executingMethodClass_ = ownerClass` around static method execution using an RAII guard (see DEFECT-14).

---

### DEFECT-06: Destructuring Encapsulation Bypass on Private and Protected Fields

- **Subsystem:** Pattern Matching & Assignment (`getObjectField`)
- **Severity:** Medium
- **Source Code Location:** `src/interpreter/interpreter.cpp:8345-8382`
- **Root Cause Analysis:**
  When executing a map/object destructuring assignment (`{ field } = obj`), the interpreter calls `getObjectField(obj, key, line)`:
  ```cpp
  if (obj.isInstance())
  {
      auto &inst = obj.asInstance();
      auto it = inst.fields.find(key);
      if (it != inst.fields.end())
          return it->second;
      // ...
  }
  ```
  `getObjectField` directly accesses `inst.fields` without calling `checkAccess(inst.structDef.get(), key, line)`.
- **Observable Failure Impact:**
  Private and protected fields that cannot be read via `obj->field` can be extracted by destructuring `{ field } = obj`.
- **Minimal Reproducer:**
  ```xell
  class Account:
      private:
          pin = 4321
  ;
  a = Account()
  { pin } = a
  print(pin)
  ```
- **Actual Output:**
  ```text
  4321
  ```
- **Intended Semantic Behavior:**
  Destructuring access must enforce the same encapsulation rules as member access, throwing `AccessError: 'pin' is private in 'Account'`.
- **Proposed Architectural Correction:**
  Invoke `checkAccess(inst.structDef.get(), key, line)` inside `getObjectField` when `obj.isInstance()`.

---

### DEFECT-07: Polymorphic `is` Operator Fails for Interfaces and Mixins

- **Subsystem:** Type Introspection (`XStructDef::isOrInherits`)
- **Severity:** High
- **Source Code Location:** `src/interpreter/xobject.hpp:738-746`
- **Root Cause Analysis:**
  In `src/interpreter/xobject.hpp:639-641`:
  ```cpp
  std::vector<std::shared_ptr<XStructDef>> parents;    // parent classes
  std::vector<std::shared_ptr<XStructDef>> mixins;     // mixed-in method bundles
  std::vector<std::shared_ptr<XStructDef>> interfaces; // implemented interfaces
  ```
  `interfaces` and `mixins` are `std::vector<std::shared_ptr<XStructDef>>` (NOT string vectors).
  However, `isOrInherits` only traverses `parents`:
  ```cpp
  bool isOrInherits(const std::string &ancestorName) const
  {
      if (name == ancestorName)
          return true;
      for (const auto &p : parents)
      {
          if (p->isOrInherits(ancestorName))
              return true;
      }
      return false;
  }
  ```
  It completely ignores `interfaces` and `mixins`.
- **Observable Failure Impact:**
  `instance is SomeInterface` and `instance is SomeMixin` always return `false`, preventing polymorphic type checking.
- **Minimal Reproducer:**
  ```xell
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
  ```
- **Actual Output:**
  ```text
  false
  false
  ```
- **Intended Semantic Behavior:**
  An instance of a class implementing `Worker` or mixed in `with Logger` must satisfy `e is Worker` (`true`) and `e is Logger` (`true`).
- **Proposed Architectural Correction:**
  Traverse `interfaces` and `mixins` recursively in `isOrInherits`:
  ```diff
  --- a/src/interpreter/xobject.hpp
  +++ b/src/interpreter/xobject.hpp
  @@ -743,3 +743,9 @@
                   if (parent->isOrInherits(typeName))
                       return true;
  +            for (const auto &iface : interfaces)
  +                if (iface && iface->isOrInherits(typeName))
  +                    return true;
  +            for (const auto &mx : mixins)
  +                if (mx && mx->isOrInherits(typeName))
  +                    return true;
               return false;
  ```

---

### DEFECT-08: Subclasses Fail to Match Base Classes in Pattern Matching (`belong`) and Overload Resolution

- **Subsystem:** Pattern Matching & Function Overloading (`matchesType`)
- **Severity:** High
- **Source Code Location:** `src/interpreter/interpreter.cpp:4814-4817`
- **Root Cause Analysis:**
  In `matchesType(const XObject &obj, const std::string &typeName)`:
  ```cpp
  // Check for custom class/struct instances
  if (obj.isInstance())
      return obj.asInstance().structDef->name == typeName;
  ```
  The type check performs strict string equality against `structDef->name` rather than asking whether the instance inherits or implements `typeName`.
- **Observable Failure Impact:**
  1. Pattern matching `incase x: belong BaseClass:` fails for any subclass instance.
  2. Overloaded functions `fn process(x: BaseClass)` fail with `TypeError: no matching overload` when passed a subclass instance.
- **Minimal Reproducers:**
  ```xell
  class Animal: ;
  class Dog inherits Animal: ;
  d = Dog()
  matched = incase d:
      belong Animal: "matched"
      else: "unmatched"
  ;
  print(matched)
  ```
  ```xell
  class Animal: ;
  class Dog inherits Animal: ;
  fn describe(x: int): give "int" ;
  fn describe(x: Animal): give "animal" ;
  d = Dog()
  print(describe(d))
  ```
- **Actual Output:**
  `"unmatched"` and `TypeError: no matching overload for 'describe' with 1 argument(s)`.
- **Intended Semantic Behavior:**
  Polymorphic types in object-oriented languages accept subtype instances (Liskov Substitution Principle). Subclass instances must match base class annotations.
- **Proposed Architectural Correction:**
  ```diff
  --- a/src/interpreter/interpreter.cpp
  +++ b/src/interpreter/interpreter.cpp
  @@ -4815,2 +4815,2 @@
           if (obj.isInstance())
  -            return obj.asInstance().structDef->name == typeName;
  +            return obj.asInstance().structDef->isOrInherits(typeName);
  ```

---

### DEFECT-09: Dynamic Scoping Bug in Function Default Arguments

- **Subsystem:** Function Parameter Evaluation (`callUserFn` / `createGenerator` / `collectFreeVars`)
- **Severity:** High
- **Source Code Location:** `src/interpreter/interpreter.cpp:5588-5589`, `5640-5644`, `7812-7813`, `609-625`
- **Root Cause Analysis:**
  There are **three distinct evaluation sites** for function parameter default expressions:
  1. **Named-args filling loop** in `callUserFn` (lines 5588–5589):
     ```cpp
     if (i < fn.defaults.size() && fn.defaults[i] != nullptr)
         resolved[i] = eval(fn.defaults[i]);
     ```
  2. **Positional parameter binding loop** in `callUserFn` (lines 5640–5644):
     ```cpp
     else if (i < fn.defaults.size() && fn.defaults[i] != nullptr)
     {
         // Evaluate default value in the closure environment
         fnEnv.define(fn.params[i], eval(fn.defaults[i]));
     }
     ```
  3. **Generator parameter binding loop** in `createGenerator` (lines 7812–7813):
     ```cpp
     else if (i < fn.defaults.size() && fn.defaults[i] != nullptr)
         genEnv->define(fn.params[i], eval(fn.defaults[i]));
     ```
  At all three call sites, `currentEnv_` points to the **caller's stack frame**, NOT `fn.closureEnv`. (In `callUserFn`, `currentEnv_ = fnEnv.get()` is not set until line 5703).
  
  **Compound Analysis — `collectFreeVars`:**
  In `execFnDef` (line 3166), the analyzer calls:
  ```cpp
  auto freeVars = collectFreeVars(node->body, node->params);
  ```
  `collectFreeVars` (lines 609–625) inspects statements inside `node->body` but completely ignores `node->defaults`. Any free variable referenced inside a default parameter expression (e.g. `fn f(x = outer_config):`) is NEVER collected into `freeVars`. As a result, `ownedEnv` never captures it, guaranteeing failure even if the evaluation environment were switched.
- **Observable Failure Impact:**
  Default argument expressions dynamically capture variables from the caller's stack frame, leaking caller data or failing with `UndefinedVariableError` when caller variables do not match.
- **Minimal Reproducer:**
  ```xell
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
  ```
- **Actual Output:**
  ```text
  caller_dynamic_scope
  ```
- **Intended Semantic Behavior:**
  Lexical scoping dictates that default expressions evaluate in the lexical scope of the function declaration (`"lexical_scope"`).
- **Proposed Architectural Correction:**
  1. Extend `collectFreeVars` to scan AST expressions in `node->defaults`.
  2. In `callUserFn` and `createGenerator`, evaluate default expressions with `currentEnv_` temporarily switched to `fn.closureEnv ? fn.closureEnv : &globalEnv_`.

---

### DEFECT-10: Stack Lifetime / Dangling Environment in Functions Defined in Loops and Blocks

- **Subsystem:** Scope & Memory Lifecycle (`execFnDef` / `execFor` / Block Statements)
- **Severity:** Critical
- **Source Code Location:** `src/interpreter/interpreter.cpp:3162-3187`, `2027` (execFor), `1831` (execIf), `2332` (execWhile), `2680` (execDoWhile), `2807` (execLoop), `3103` (execInCase), `7902` (execTryCatch), `8138` (execLet)
- **Root Cause Analysis:**
  1. **Stack Environment Pattern Across Blocks:**
     Every single block construct in Xell allocates an `Environment` on the C++ stack frame of the interpreter method:
     - `execFor` (line 2027): `Environment loopEnv(currentEnv_);`
     - `execIf` (lines 1831, 1846, 1858): `Environment blockEnv(currentEnv_);`
     - `execWhile` (line 2332): `Environment loopEnv(currentEnv_);`
     - `execDoWhile` (lines 2680, 2736): `Environment loopEnv(currentEnv_);`
     - `execLoop` (lines 2807, 2994, 3046): `Environment loopEnv(currentEnv_);`
     - `execInCase` (lines 3103, 8271, 8319): `Environment clauseEnv(currentEnv_);`
     - `execTryCatch` (lines 7902, 7952, 8016): `Environment tryEnv(currentEnv_);`
     - `execLet` (line 8138): `Environment letEnv(currentEnv_);`
  2. **Top-Level Loop/Block Function Bypass:**
     In `execFnDef` (line 3162):
     ```cpp
     if (callDepth_ > 0) {
         // heap ownedEnv snapshot only created when callDepth_ > 0!
     }
     auto fn = XObject::makeFunction(..., closureEnv);
     ```
     When a function is defined inside a loop or block at top level (`callDepth_ == 0`), `ownedEnv` is never created. `closureEnv` receives a raw pointer to the C++ stack frame (`&loopEnv`, `&blockEnv`, etc.). When the block finishes, that stack environment is destroyed, leaving a dangling pointer that triggers a Use-After-Free crash (signal 8/11, exit code 136).
  3. **Pitfall in Naive Snapshot Fix:**
     If one simply enables the snapshot capture whenever `currentEnv_ != &globalEnv_`:
     ```cpp
     for (const auto &name : freeVars) {
         if (currentEnv_->has(name))
             ownedEnv->define(name, currentEnv_->get(name, 0));
     }
     ```
     `currentEnv_->has(name)` returns `true` for **global variables** because `has()` traverses up the parent chain to `globalEnv_`.
     Consequently, **globals would be copied into `ownedEnv` by value**! Future global mutations made elsewhere would not be seen by the closure, and mutations inside would not update `globalEnv_`.
- **Observable Failure Impact:**
  Process crash / abnormal termination upon calling functions defined inside loops or blocks at top-level.
- **Minimal Reproducer:**
  ```xell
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
  ```
- **Actual Output:**
  Process terminated by signal (exit code 136).
- **Intended Semantic Behavior:**
  Functions defined in loops/blocks must outlive their enclosing block without crashing, printing `20`.
- **Proposed Architectural Correction:**
  Chain `ownedEnv` to `&globalEnv_` (`ownedEnv = std::make_shared<Environment>(&globalEnv_)`), and only snapshot local variables whose bindings exist in stack frames between `currentEnv_` and `globalEnv_` (i.e. where `!globalEnv_.has(name)`).

---

### DEFECT-14: `executingMethodClass_` State Leak on Thrown Exceptions Unlocks Private/Protected Access

- **Subsystem:** Encapsulation & Exception Safety
- **Severity:** Critical
- **Source Code Location:** `src/interpreter/interpreter.cpp`:
  - Line 5000: Class `__init__` constructor
  - Line 5146: Instance method call (`evalCall`)
  - Line 5232: Parent super call (`parent->method()`)
  - Line 5314: Frozen class `__init__` (`~Class()`)
  - Line 5448: Duplicate instance method block
  - Line 6120: Property getter (`evalMember`)
  - Line 7519: Property setter (`execMemberAssignment`)
  - Line 8370: Destructuring property getter (`getObjectField`)
  - Line 8498: Magic method dispatch (`callMagicMethod`)
- **Root Cause Analysis:**
  The interpreter maintains `const XStructDef *executingMethodClass_` to track the class context of the currently running method. `checkAccess` queries `executingMethodClass_` to decide whether private and protected members are accessible.
  
  Across all **9 method dispatch sites**, `executingMethodClass_` is saved to a local variable and manually restored after the call:
  ```cpp
  auto *savedMethodClass = executingMethodClass_;
  executingMethodClass_ = ownerClass;
  auto result = callUserFn(...);
  executingMethodClass_ = savedMethodClass;
  return result;
  ```
  **None of the 9 sites wrap this dispatch in a `try / catch` block or employ an RAII guard.**
  When `callUserFn` throws (or when a method throws via `throw`), the C++ exception unwinds the stack immediately. The manual restoration statement `executingMethodClass_ = savedMethodClass;` is bypassed.
  
  If the exception is caught by a script-level `try ... catch` block outside the class:
  `executingMethodClass_` remains permanently set to the class whose method threw. For all subsequent code executed by the program, `checkAccess` considers the caller to be inside that class, allowing arbitrary external code to read and modify private fields and invoke private methods!
- **Observable Failure Impact:**
  Catching any exception thrown from a method completely disables access control for that class, permanently unlocking all private and protected fields and methods to the rest of the application.
- **Minimal Reproducer:**
  ```xell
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
  ;
  catch e:
  ;

  # Outside the class: accessing private field succeeds without error!
  print(s->secret_data)
  ```
- **Actual Output:**
  ```text
  1337
  ```
- **Intended Semantic Behavior:**
  Accessing `s->secret_data` outside the class must throw `AccessError: 'secret_data' is private in 'Secret'`.
- **Proposed Architectural Correction:**
  Introduce an RAII guard in `src/interpreter/interpreter.hpp` / `interpreter.cpp`:
  ```cpp
  struct MethodClassGuard
  {
      const XStructDef *&target_;
      const XStructDef *saved_;
      MethodClassGuard(const XStructDef *&target, const XStructDef *newClass)
          : target_(target), saved_(target) { target_ = newClass; }
      ~MethodClassGuard() { target_ = saved_; }
      MethodClassGuard(const MethodClassGuard &) = delete;
      MethodClassGuard &operator=(const MethodClassGuard &) = delete;
  };
  ```
  Replace manual assignment and restoration across all 9 dispatch sites with `MethodClassGuard guard(executingMethodClass_, ownerClass);`.

---

### DEFECT-11: Container Equality and Membership Operators Completely Ignore `__eq__`

- **Subsystem:** Operator Overloading & Container Semantics (`XObject::equals`)
- **Severity:** Medium
- **Source Code Location:** `src/interpreter/xobject.cpp:1367-1380`
- **Root Cause Analysis:**
  Direct instance equality (`a == b`) in `evalBinary` checks for `__eq__` on the instance and dispatches it if present.
  However, container operations (list equality `[a] == [b]`, map equality, and membership test `a in [b]`) call `XObject::equals(const XObject &other) const`.
  `XObject::equals` contains only static data comparison:
  ```cpp
  case Type::INSTANCE: {
      if (asInstance().typeName != other.asInstance().typeName) return false;
      return asInstance().fields == other.asInstance().fields;
  }
  ```
  It compares the raw `fields` map and never invokes `__eq__`.
- **Observable Failure Impact:**
  Two objects that evaluate to equal under `==` (`a == b` is `true`) evaluate to unequal inside containers (`[a] == [b]` is `false` and `a in [b]` is `false`) if they have differing internal fields (e.g. cached values).
- **Minimal Reproducer:**
  ```xell
  class Entity:
      id = 0
      cache = 0
      fn __init__(self, id, cache):
          self->id = id
          self->cache = cache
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
  ```
- **Actual Output:**
  ```text
  true
  false
  false
  ```
- **Intended Semantic Behavior:**
  Container equality and membership must respect custom equality semantics defined via `__eq__`.
- **Proposed Architectural Correction:**
  Allow `XObject::equals` or container comparator routines to dispatch the `__eq__` method when present.

---

### DEFECT-12: Augmented Index Assignment Fails on Custom Classes with `__get__` / `__set__`

- **Subsystem:** Operators & Indexing (`execIndexAssignment`)
- **Severity:** Medium
- **Source Code Location:** `src/interpreter/interpreter.cpp:7596-7625`
- **Root Cause Analysis:**
  In `Interpreter::execIndexAssignment`, when `node->op != TokenType::EQUAL`:
  ```cpp
  if (!target.isList() && !target.isMap())
  {
      XELL_ERROR(TypeError, "augmented index assignment not supported on " + target.typeName(), node->line);
  }
  ```
  While plain index assignment (`target[idx] = val`) supports custom classes via `__set__`, augmented index assignment (`target[idx] += val`) explicitly rejects instances, throwing `TypeError`.
- **Observable Failure Impact:**
  Custom collection and matrix classes cannot support `arr[i] += 1` despite having valid `__get__` and `__set__` implementations.
- **Minimal Reproducer:**
  ```xell
  class Store:
      items = [10, 20]
      fn __get__(self, idx): give self->items[idx] ;
      fn __set__(self, idx, val): self->items[idx] = val ;
  ;
  s = Store()
  s[0] += 5
  ```
- **Actual Output:**
  ```text
  [XELL ERROR] Line 8 — TypeError: augmented index assignment not supported on instance
  ```
- **Intended Semantic Behavior:**
  The runtime should fetch the current value using `__get__`, evaluate the augmented operation, and assign the result using `__set__`.
- **Proposed Architectural Correction:**
  Support `target.isInstance()` in augmented index assignment using `__get__` and `__set__`.

---

### DEFECT-13: Frozen Instance Mutation Bypass via Index Assignment

- **Subsystem:** Immutability & Safety (`execIndexAssignment`)
- **Severity:** Medium
- **Source Code Location:** `src/interpreter/interpreter.cpp:7632-7639`
- **Root Cause Analysis:**
  Member assignment (`execMemberAssignment`) enforces instance freezing:
  ```cpp
  if (inst.frozen)
      XELL_ERROR(ImmutabilityError, "Cannot mutate field '" + node->memberName + "' on frozen instance of '" + inst.typeName + "'", node->line);
  ```
  However, `execIndexAssignment` contains NO check for `inst.frozen`:
  ```cpp
  if (target.isInstance())
  {
      auto &inst = target.asInstance();
      auto *setMethod = inst.structDef->findMethod("__set__");
      if (setMethod) {
          // Invokes __set__ directly without checking inst.frozen!
      }
  }
  ```
- **Observable Failure Impact:**
  An instance frozen with `~` or marked `@immutable` can be mutated by invoking index assignment (`inst[key] = val`).
- **Minimal Reproducer:**
  ```xell
  class FrozenMap:
      data = [10, 20]
      fn __get__(self, idx): give self->data[idx] ;
      fn __set__(self, idx, val): self->data[idx] = val ;
  ;
  fm = ~FrozenMap()
  fm[0] = 999
  print(fm[0])
  ```
- **Actual Output:**
  ```text
  999
  ```
- **Intended Semantic Behavior:**
  Mutating any frozen instance via index assignment must throw `ImmutabilityError`.
- **Proposed Architectural Correction:**
  Add `if (inst.frozen) XELL_ERROR(ImmutabilityError, ...);` before executing `__set__`.

---

## 4. Test Suite Implementation

An independent test suite was developed and registered:
- **File:** `test/audit_class_variable_test.cpp`
- **CMake Target:** `audit_class_variable_test`
- **Test Organization:**
  1. **Part 1: Baseline Class System Semantics (13 Tests):** Verifies basic definitions, constructor `__init__`, single/multiple inheritance, MRO, `parent->` dispatch, instance access control, static members, properties, interfaces, mixins, frozen instances, and magic methods.
  2. **Part 2: Baseline Variable System Semantics (5 Tests):** Verifies block scoping in conditional blocks, `let ... be` context manager bindings, scope updates, snapshot closures, and list/map destructuring.
  3. **Part 3: Defect Characterization & Verification Suite (14 Tests):** Re-executes the exact minimal reproducers for all 14 confirmed defects, verifying that every single anomaly is currently active and reproducible.
  4. **Part 4: Targeted Regression Suite (14 Tests):** Asserts the intended correct semantic behavior for each defect. Includes crash-isolation via `fork()`/`waitpid()` for DEFECT-10.
- **Execution Command:**
  ```bash
  cmake --build build_release --target audit_class_variable_test -j4
  ./build_release/audit_class_variable_test
  # Or via CTest:
  ctest -R audit_class_variable_test --output-on-failure
  ```

---

## 5. Verification Results

### Build & Test Matrix
- **CMake Build:** Clean compilation with C++17 on GCC Linux.
- **Existing Baseline Test Suite:** 33/33 tests passed (100%).
- **Full Test Suite:** 34/34 test targets passed (100%).
- **Audit Test Suite Breakdown (`./build_release/audit_class_variable_test`):**
  - **Baseline Tests:** 18 Passed, 0 Failed
  - **Defect Characterization Tests:** 14 Verified Active, 0 Not Reproduced
  - **Targeted Regression Tests:** 14 Failed As Expected on Unpatched Implementation, 0 Passed

---

## 6. Unresolved Questions & Architectural Observations

1. **Snapshot Closures vs Mutable Closure References:**
   Xell's closure mechanism (`collectFreeVars`) creates an isolated snapshot environment `ownedEnv` containing copies of referenced variables with `parent_ = nullptr`. This prevents closures from outliving stack frames, but also prevents inner functions from mutating outer function variables (`outer_var = 10` in nested function modifies the snapshot copy, leaving the outer variable unchanged). It should be clarified in future designs whether Xell intends to support lexical reference cells (like Python `nonlocal` or JavaScript references) or strictly immutable/snapshot capture.
2. **Static Method Dispatch on Instances:**
   Currently `Class->static_method()` works, but `instance->static_method()` fails with `UndefinedFunction`. Deciding whether static methods should be callable via instances is an open API design choice.
3. **Property Syntax on Interfaces:**
   Interfaces currently only declare method signatures (`fn name(self) ;`). Whether interfaces can specify required properties (`get prop(self) ;`) remains unspecified in the parser.

---

## 7. Conclusion

The audit conclusively demonstrated the exact state of Xell's class and variable subsystems. All 14 defects are accompanied by minimal reproductions, verified root causes, and concrete architectural corrections derived against the actual codebase signatures. With `test/audit_class_variable_test.cpp` in place, future remediations can be verified against the targeted regression suite.
