# Lambdas

> **Previous:** [Functions](functions.md)  
> **Next:** [Error Handling](error-handling.md)

---

Lambdas are **anonymous functions** – functions without a name that can be defined inline. They are useful for short, single‑use operations like callbacks, predicates, and higher‑order function arguments.

---

## Lambda Syntax

### Single‑expression lambda

The most common form:

```xell
double = (x) => x * 2
```

- Parameters are in parentheses (single parameter can omit parentheses).
- The body is a single expression – its value is automatically returned.
- No explicit `give` needed.

**Single parameter (parentheses optional):**

```xell
square = x => x * x
```

**Multiple parameters:**

```xell
add = (a, b) => a + b
```

**Default values:** parameters in parentheses can have defaults.

```xell
greet = (name = "world") => "hi {name}"
greet()          # "hi world"
greet("Ari")     # "hi Ari"
```

**Zero parameters:**

```xell
greet = () => "Hello!"
```

---

### Multi‑line lambda

For more complex logic, use a block body:

```xell
process = (x) => :
    y = x * 2
    if y > 10 :
        give y
    else :
        give 0
    ;
;
```

- The block is delimited by `:` … `;`.
- Use `give` to return a value (like a normal function).
- The block can contain multiple statements.

---

## Lambda as a Closure

Like normal functions, lambdas capture variables from their enclosing scope:

```xell
factor = 3
triple = x => x * factor
print(triple(10))   # 30
```

The lambda retains access to `factor` even after the outer scope ends.

**Mutable capture:** an assignment is a statement, so it needs a block body.

```xell
count = 0
increment = () => :
    count += 1
    give count
;
print(increment())   # 1
print(increment())   # 2
```

---

## Lambdas in Higher‑Order Functions

Lambdas shine when passed as arguments:

### `map`

```xell
numbers = [1, 2, 3, 4, 5]
doubled = map(numbers, x => x * 2)
print(doubled)   # [2, 4, 6, 8, 10]
```

### `filter`

```xell
evens = filter(numbers, x => x % 2 == 0)
print(evens)   # [2, 4]
```

### `reduce`

```xell
sum = reduce(numbers, (acc, x) => acc + x, 0)
print(sum)   # 15
```

### `any` / `all`

```xell
has_negative = any(numbers, x => x < 0)   # false
all_positive = all(numbers, x => x > 0)   # true
```

---

## Lambda vs. Function

| Feature | `fn` (named) | Lambda |
|---------|--------------|--------|
| Name | Required | Anonymous (can be assigned) |
| Body | Block (`:` … `;`) | Single expr or block (`:` … `;`) |
| Recursion | Yes (by name) | No (unless assigned to a variable) |
| Overloads | Yes | No |
| Use case | Reusable, complex logic | Short, inline callbacks |

---

## Lambda Type

Lambdas are first‑class values with type `function`. They can be stored, passed, and returned:

```xell
operations = [
    x => x + 1,
    x => x * 2,
    x => x ** 2
]

for op in operations:
    print(op(5))   # 6, 10, 25
;
```

---

## Common Lambda Patterns

### Filtering and transforming records

```xell
people = [
    { "name": "Alice", "age": 30 },
    { "name": "Bob", "age": 25 },
    { "name": "Charlie", "age": 35 }
]

seniors = filter(people, p => p["age"] >= 30)
names = map(seniors, p => p["name"])   # ["Alice", "Charlie"]
```

### Event handlers

```xell
button = create_button()
button->on_click(() => print("Button clicked!"))
```

### Lazy evaluation

```xell
maybe_value = (() => compute_expensive()) if condition else (() => "default")
result = maybe_value()
```

---

## Lambda Scope

Lambdas can access variables from their **definition scope** but cannot access the **caller's scope**.

```xell
x = 10

fn outer():
    y = 20
    lambda = () => x + y   # captures x (global) and y (outer)
    give lambda
;

l = outer()
print(l())   # 30
```

---

## Next Steps

Now that you understand lambdas, explore **[Error Handling](error-handling.md)** to learn how to handle exceptions.

---

**Previous:** [Functions](functions.md)  
**Next:** [Error Handling](error-handling.md)